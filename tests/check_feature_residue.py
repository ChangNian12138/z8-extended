#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check in finished builds that a module left out of them leaves nothing behind.

    python3 -B tests/check_feature_residue.py --stock STOCK_MAIN [--nfp BUNDLE] BUILD_DIR...

Each BUILD_DIR is the --output-dir of a build. For every module with a manifest that is not in a build:
its hook sites hold the instructions they have without it, the link contains none of its objects, no write
belongs to it, the state area has no room for it, and its texts, file name and file identity are not in
the image. Builds that differ by one module may differ only in the feature zone, at the sites of that
module, in verified core service changes, and in references to code that moved.
"""
from __future__ import annotations

import argparse
import functools
import importlib.util
import json
import re
import struct
import subprocess
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from core.pipeline import af_services, features, media_selection, native, zone  # noqa: E402
from core.pipeline.ownership import changed_words  # noqa: E402
from core.pipeline.resources import load_resources  # noqa: E402

BASE = 0x40160000
MANIFESTS = zone.load_manifests(ROOT)
RESOURCES = load_resources()['hooks']
SITES = {r['handler']: r for r in RESOURCES}
# Texts that code outside the manifests also uses, for example "Status".
COMMON = {t for top in ('core', 'modules') for p in (ROOT / top).rglob('*') if p.suffix in ('.c', '.h', '.inc')
          for t in re.findall(r'"([^"\n]*)"', p.read_text(encoding='utf-8'))}
# Accept only plain LABEL4 declarations. Unrecognized expressions provide no evidence.
CORE_LABELS = {
    name: tuple((s + '\0').encode('utf-16-le') for s in strings)
    for name, *strings in re.findall(
        r'^\s*static const ExtLabel4\s+(\w+)\s*=\s*LABEL4\(\s*'
        + r'\s*,\s*'.join([r'"([^"\\\n]*)"'] * 4) + r'\s*\);',
        (ROOT / 'core/runtime/ext_menu/ext_menu_ui.c').read_text(encoding='utf-8'), re.MULTILINE)
}


def at(image: bytes, va: int, size: int) -> bytes:
    return image[va - BASE:va - BASE + size]


def linked_core_labels(image: bytes, link_map: str) -> set[tuple[int, int]]:
    """Bound each menu string by its live ExtLabel4 pointer, source text and linker section."""
    pools = [(int(a, 16), int(a, 16) + int(n, 16)) for a, n in re.findall(
        r'^\s*([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\d+\s+<internal>:\(\.rodata\.str2\.2\)$',
        link_map, re.MULTILINE)]
    labels = set()
    for va, name in re.findall(
            r'^\s*([0-9a-f]+)\s+[0-9a-f]+\s+20\s+8\s+[^\n]*/v71nf_ext_ext_menu_ui\.c\.o:\(\.rodata\.(\w+)\)$',
            link_map, re.MULTILINE):
        addr = int(va, 16)
        if name not in CORE_LABELS or addr % 8 or not zone.ZONE[0] <= addr <= zone.ZONE[1] - 32:
            continue
        fields = []
        for ptr, text in zip(struct.unpack('<4Q', at(image, addr, 32)), CORE_LABELS[name]):
            end = ptr + len(text)
            if (ptr % 2 or not any(zone.ZONE[0] <= lo <= ptr < end <= hi <= zone.ZONE[1] for lo, hi in pools)
                    or at(image, ptr, len(text)) != text):
                break
            fields.append((ptr, end))
        else:
            labels.update(fields)
    return labels


def has_residue(image: bytes, base: bytes, code: bytes, needle: bytes, labels: set[tuple[int, int]]) -> bool:
    """Only discount a strict suffix of a proven label, never a separately addressed option."""
    covered = 0
    if needle in code:
        # "Preview" also ends two longer core menu labels. Check every occurrence:
        # an extra copy or even a pointer into one of those labels is still residue.
        for hit in re.finditer(re.escape(needle), code):
            start, end = zone.ZONE[0] + hit.start(), zone.ZONE[0] + hit.end()
            if (start % 2 or not any(lo < start and end == hi for lo, hi in labels)
                    or struct.pack('<Q', start) in image):
                return True
            covered += 1
    # Four letters can also occur by chance in 82 MB of stock data, but not in the zone.
    return len(needle) > 8 and needle in image and image.count(needle) > base.count(needle) + covered


class Build:
    def __init__(self, directory: Path, bases: dict[bool, bytes]):
        self.directory = directory
        self.playback = {}
        self.name = directory.name
        self.image = (directory / 'main.main').read_bytes()
        self.nfp = json.loads((directory / 'manifest.json').read_text())['compat_nfp_applied']
        self.base = bases[self.nfp]
        self.report = json.loads((directory / 'zone.json').read_text())
        self.owned = json.loads((directory / 'ownership.json').read_text())
        self.map = text = (directory / 'stage1/payload.map').read_text()
        self.core_labels = linked_core_labels(self.image, text)
        self.plan = json.loads((directory / 'manifest.json').read_text())['plan']
        self.hooks = {int(h['va'], 16): h for h in self.owned['hooks']}
        self.modules = frozenset(self.report['modules']).intersection(MANIFESTS)
        # Stock code that gets the address of a handler
        self.addresses = [(int(h['va'], 16), len(h['stock']) // 2) for m in self.modules for h in MANIFESTS[m]['hooks'] if h['kind'] == 'ADDR']
        # The start-up code holds the size of the zone and its check sum. 0x401FE060 is the build ID.
        self.start = [(int(a, 16), int(n, 16)) for a, n in
                      [('401fe060', '4'), *re.findall(r'^\s*([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\d+\s+\S*/bootzone_\S+$', text, re.MULTILINE)]]


def branch_target(word: int, va: int) -> int | None:
    if word & 0x7C000000 != 0x14000000:
        return None
    offset = word & 0x3FFFFFF
    return va + 4 * (offset - (1 << 26) if offset >> 25 else offset)


def is_zone_adrp(word: int, va: int, register: int) -> bool:
    if word & 0x9F00001F != 0x90000000 | register:
        return False
    pages = (word >> 5 & 0x7FFFF) << 2 | word >> 29 & 3
    page = (va & ~0xFFF) + ((pages - ((pages >> 20) << 21)) << 12)
    # Code, or the writable view of the state behind it
    return any(lo <= page < hi for lo, hi in (zone.ZONE, tuple(a + zone.RW_VIEW for a in zone.ZONE)))


def zone_page(image: bytes, va: int, register: int) -> bool:
    """An adrp shortly before va puts a page of the zone into the register."""
    return any(is_zone_adrp(struct.unpack_from('<I', image, va - back - BASE)[0], va - back, register) for back in range(4, 68, 4))


def absent(b: Build, mid: str) -> list[str]:
    m, out = MANIFESTS[mid], []
    hooks = b.hooks
    for h in m['hooks']:
        va, size = int(h['va'], 16), len(h['stock']) // 2
        found = at(b.image, va, size)
        if 'before' in h:
            left = hooks.get(va)
            provider = SITES.get(h['before'])
            if left is None and provider and int(provider['va'], 16) == va:
                # Core installs a shared provider only if a consumer needs it.
                enabled = set(b.plan['enabled_modules'])
                if (provider['owner'].removeprefix('module:') in b.plan['disabled_modules']
                        or not media_selection.keep_hook(h['before'], b.plan)):
                    if found == at(b.base, va, size):
                        continue
                    if ('c64-slots' in enabled and 'module:c64-slots' in provider.get('shared_with', ())
                            and any(w['owner'] == 'module:c64-slots'
                                    and int(w['lo'], 16) <= va < int(w['hi'], 16) for w in b.owned['written'])):
                        continue
            if left is None or left['handler'] not in {h['before'], *(x['handler'] for o in b.modules for x in MANIFESTS[o]['hooks'] if x['va'] == h['va'])}:
                out.append(f'{va:#x}: the shared site does not lead to {h["before"]}')
        elif found != at(b.base, va, size):
            out.append(f'{va:#x}: {found.hex()} is not what the site has without the module')
        elif va in hooks:
            out.append(f'{va:#x}: still listed as a hook')
    out += [f'{w["lo"]}..{w["hi"]} was written for it' for w in b.owned['written'] if w['owner'] == f'module:{mid}']
    if f'/zone_{mid}_' in b.map:
        out.append('one of its objects was linked')
    own = [t.encode('utf-16-le') + bytes(2) for x in features.texts(m) for t in x.values() if len(t) > 5 and t not in COMMON]
    others = {t.encode('utf-16-le') + bytes(2) for o in b.modules for x in features.texts(MANIFESTS[o]) for t in x.values()}
    needles = [(t, b.core_labels) for t in own if not any(t in x for x in others)]
    if 'config' in m:
        needles += [(features.file_stem(mid).encode() + b'\0', set()), (m['config']['magic'].encode(), set())]
    code = at(b.image, zone.ZONE[0], zone.ZONE[1] - zone.ZONE[0])
    for n, labels in needles:
        if has_residue(b.image, b.base, code, n, labels):
            out.append(f'the image contains {n!r}')
    return out


def service_delta(small: Build, large: Build) -> list[tuple[int, int]]:
    """Accept only new consumer hooks and the exact DSP and playback link bytes."""
    from core.pipeline.builder import CORE2, load_mod

    sites = []
    for h in RESOURCES:
        name, va = h['handler'], int(h['va'], 16)
        hook = large.hooks.get(va)
        if not hook or hook['handler'] != name or va in small.hooks:
            continue
        if af_services.keep_hook(name, small.plan) and media_selection.keep_hook(name, small.plan):
            continue
        if hook['owner'] != 'core' or h['owner'] != 'core':
            continue
        if af_services.keep_hook(name, large.plan) and media_selection.keep_hook(name, large.plan):
            sites.append((va, h.get('bytes', 4)))

    added = set(large.plan['core_services']) - set(small.plan['core_services'])
    pose_changes = 'pose18' in large.modules - small.modules
    if 'af-runtime' in added:
        # The playback task also submits work to Core 2. Compare each build
        # with its own .pb section, including the zero tail of the fixed bank.
        bank = next(b for b in large.plan['banks'] if b['name'] == 'pb_fix37')
        start, end = int(bank['lo'], 16), int(bank['hi'], 16)
        aux = next(b for b in large.plan['banks'] if b['name'] == 'menu_aux')
        top = int(aux['hi'], 16)
        relocations = []
        for b in (small, large):
            elf = b.directory / 'stage1/pb_payload.elf'
            for section, lo, hi in (('.pb', start, end), ('.pb_icons', top - 4096, top)):
                payload = subprocess.check_output(['llvm-objcopy', '-O', 'binary',
                                                   f'--only-section={section}', str(elf), '-'])
                if not payload or at(b.image, lo, hi - lo) != payload.ljust(hi - lo, b'\0'):
                    raise ValueError(f'{b.name}: invalid {section} bank')
                sites.append((lo, hi - lo))
            nm = subprocess.check_output(['llvm-nm', '--defined-only', str(elf)], text=True)
            relocations.append({int(a, 16): name for a, name in
                                re.findall(r'^([0-9a-f]+) T (pb_\w+)$', nm, re.MULTILINE)
                                if start <= int(a, 16) < end})
        small.playback, large.playback = relocations

    if large.plan['xm6_dsp_enabled'] and ('photo-pipeline' in added or pose_changes):
        old = bytearray(small.base)
        new = bytearray(large.base)
        if 'photo-pipeline' in added:
            photo = ROOT / 'core/runtime/photo'
            patch = load_mod('residue_photo', photo / 'patch_xm6_elf0_stage0.py')
            patch.verify(new, patch.apply(new, payload_dir=photo / 'xm6_coexist'))
        if pose_changes:
            patch = load_mod('residue_af', CORE2)
            if 'af-runtime' not in added:
                patch.apply(old, pose=False)
            patch.apply(new, pose=True)
        for lo, hi in changed_words(old, new):
            if small.image[lo:hi] != old[lo:hi] or large.image[lo:hi] != new[lo:hi]:
                raise ValueError(f'{large.name}: unexpected DSP bytes at {BASE+lo:#x}')
            sites.append((BASE + lo, hi - lo))
    return sites


def pair(small: Build, large: Build, mid: str) -> tuple[list[str], int]:
    """Differences outside the zone between two builds that differ by one module."""
    sites = [(int(h['va'], 16), len(h['stock']) // 2) for h in MANIFESTS[mid]['hooks']]
    small.playback, large.playback = {}, {}
    sites.extend(service_delta(small, large))
    out, moved = [], 0
    for lo, hi in changed_words(small.image, large.image):
        for off in range(lo & ~3, hi, 4):
            va = off + BASE
            if zone.ZONE[0] <= va < zone.ZONE[1] or any(a <= va < a + n for a, n in sites):
                continue
            old, new = (struct.unpack_from('<I', x.image, off)[0] for x in (small, large))
            targets = [branch_target(w, va) for w in (old, new)]
            if all(t is not None and zone.ZONE[0] <= t < zone.ZONE[1] for t in targets) and (old ^ new) >> 26 == 0:
                moved += 1
            elif (old in small.playback and small.playback[old] == large.playback.get(new)):
                moved += 1
            elif (targets[0] in small.playback and (old ^ new) >> 26 == 0 and
                  small.playback[targets[0]] == large.playback.get(targets[1])):
                moved += 1
            elif not (old ^ new) & ~(0xFFF << 10) and (old >> 24 == 0x91 or old >> 24 & 0x3F == 0x39) \
                    and all(zone_page(x.image, va, old >> 5 & 31) for x in (small, large)):   # low half of an adrp pair
                moved += 1
            elif any(a <= va < a + n for a, n in small.start):
                moved += 1
            elif old & 31 == new & 31 and all(is_zone_adrp(w, va, w & 31) for w in (old, new)):
                moved += 1
            elif any(x <= va < x + n for x, n in small.addresses):
                moved += 1
            elif zone.ZONE[0] <= old < zone.ZONE[1] and zone.ZONE[0] <= new < zone.ZONE[1]:
                moved += 1
            else:
                out.append(f'{va:#x}: {old:08x} {new:08x}')
    return out, moved


def reference(stock: Path, nfp: Path | None) -> dict[bool, bytes]:
    """The image before any module: stock, and stock with NFP."""
    out = {False: stock.read_bytes()}
    if nfp:
        spec = importlib.util.spec_from_file_location('apply_nfp', ROOT / 'compat/nfp/apply_nfp.py')
        apply_nfp = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(apply_nfp)
        image = bytearray(out[False])
        apply_nfp.apply(image, bundle_dir=nfp)
        apply_nfp.compact_language_blocks(image)
        out[True] = bytes(image)
    return out


def start(stock: Path, nfp: Path | None) -> None:
    global load
    bases = reference(stock, nfp)
    load = functools.lru_cache(maxsize=4)(lambda directory: Build(directory, bases))


def check_build(directory: Path) -> tuple[str, list[str]]:
    b = load(directory)
    left_out = sorted(set(MANIFESTS) - b.modules)
    disabled = set(b.plan['disabled_modules'])
    issues = [f'{r["owner"]} still owns {r.get("va", r.get("lo"))}' for key in ('hooks', 'written')
              for r in b.owned[key] if r['owner'].removeprefix('module:') in disabled]
    if set(b.report['modules']) != set(b.plan['enabled_modules']):
        issues.append('Allocated modules do not match selection')
    if disabled.intersection(b.report.get('early', {})):
        issues.append('Disabled module in early allocation')
    for mid in disabled - MANIFESTS.keys():
        if native.label(mid) + '_lo' in b.map:
            issues.append(f'{mid}: disabled module has a linked range')
    chains = zone.shared_hooks(b.plan['zone_modules'], MANIFESTS)
    for h in RESOURCES:
        name = h['handler']
        va, size = int(h['va'], 16), h.get('bytes', 4)
        if va in chains:
            mid, first = chains[va][0]
            active = b.hooks.get(va, {})
            if (active.get('handler') != first['handler'] or active.get('owner') != f'module:{mid}'
                    or first['before'] != name or at(b.image, va, size) == at(b.base, va, size)):
                issues.append(f'{va:#x}: incorrect shared handler for {mid}')
            continue
        if (h['owner'].removeprefix('module:') not in disabled and
                af_services.keep_hook(name, b.plan) and media_selection.keep_hook(name, b.plan)):
            continue
        if ('module:c64-slots' in h.get('shared_with', ()) and 'c64-slots' not in disabled
                and any(w['owner'] == 'module:c64-slots' and int(w['lo'], 16) <= va < int(w['hi'], 16)
                        for w in b.owned['written'])):
            continue
        if at(b.image, va, size) != at(b.base, va, size):
            issues.append(f'{h["handler"]}: disabled module changed {va:#x}')
    if any(at(b.image, 0x40976000, 0x9000)):
        issues.append('Retired .ai_ext contains data')
    issues.extend(f'{mid}: {p}' for mid in left_out for p in absent(b, mid))
    return f'{b.name}: {len(b.report["modules"])} selected, {len(disabled)} absent', issues


def check_pair(dirs: tuple[Path, Path, str]) -> tuple[str, list[str]]:
    small, large = map(load, dirs[:2])
    problems, moved = pair(small, large, dirs[2])
    return f'{small.name} -> {large.name} (+{dirs[2]}): {moved} moved references', problems


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--stock', type=Path, required=True)
    ap.add_argument('--nfp', type=Path, help='relocated bundle, for builds with NFP')
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('builds', type=Path, nargs='+')
    args = ap.parse_args()
    kind = {d: (json.loads((d / 'manifest.json').read_text())['compat_nfp_applied'], frozenset(json.loads((d / 'zone.json').read_text())['modules']))
            for d in args.builds}
    if any(nfp for nfp, _ in kind.values()) and not args.nfp:
        ap.error('a build has NFP: --nfp is needed')
    pairs = [(a, b, *(kind[b][1] - kind[a][1])) for a in args.builds for b in args.builds
             if kind[a][0] == kind[b][0] and kind[a][1] < kind[b][1] and len(kind[b][1] - kind[a][1]) == 1
             and (kind[b][1] - kind[a][1]) <= MANIFESTS.keys()]
    bad = 0
    with ProcessPoolExecutor(args.jobs, initializer=start, initargs=(args.stock, args.nfp)) as pool:
        for title, problems in (*pool.map(check_build, args.builds), *pool.map(check_pair, pairs)):
            bad += len(problems)
            print(f'{title}; {len(problems)} problems')
            for p in problems[:20]:
                print('   ', p)
    print('passed' if not bad else f'{bad} problems')
    return bool(bad)


if __name__ == '__main__':
    raise SystemExit(main())
