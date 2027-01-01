# SPDX-License-Identifier: GPL-3.0-only
"""Auto-place the original C/assembly units with their own compile recipes."""
from __future__ import annotations

import re
from pathlib import Path

from core.pipeline import af_services
from core.pipeline.ownership import source_owner
from core.pipeline.zone import object_sections, RW_VIEW, zone_limits

MASK_ORDER = ('live-photo', 'filmsim-hdf', 'lut-3d', 'c64-slots', 'portrait-video',
              'sq-video', 'face-priority', 'ai-af', 'ai-af')


def compile_flags(plan: dict) -> list[str]:
    mask = sum(1 << i for i, mid in enumerate(MASK_ORDER) if mid in plan['enabled_modules'])
    services = ['-DZ8_' + name.upper().replace('-', '_') + '=1' for name in plan['core_services']]
    if 'fwext-internal' in plan['enabled_modules']:
        services.append('-DZ8_INTERNAL_FWEXT=1')
    if 'lut-dial' in plan['enabled_modules']:
        services.append('-DZ8_HAS_LUT_DIAL=1')
    if 'bird-af' in plan['enabled_modules']:
        services.append('-DZ8_WITH_BIRD_AF=1')
    return [f'-DZ8_COMPILED_MODULES={mask:#x}u', *services, *(
        '-DZ8_NO_' + mid.upper().replace('-', '_') + '=1' for mid in plan['disabled_modules']
        if mid in MASK_ORDER)]


def owner(src: Path, root: Path) -> str:
    if src.name in ('z8_facenp_runtime.c', 'z8_facenp_neon.c'):
        return 'module:face-priority'
    if src.name in af_services.SERVICE_UNITS:
        return 'core'
    if 'stub' in src.relative_to(root).parts:
        return 'core'
    return source_owner(src, root)


def label(mid: str) -> str:
    return 'z8_auto_' + mid.replace('-', '_')


def sections(objects: dict[Path, str]) -> tuple[str, str]:
    """One aligned range per owner. Never match a writable or metadata section."""
    rows, state = [], []
    # Adjacent to zonecore so the core envelope never includes module code.
    for who in sorted(set(objects.values()), key=lambda name: (name == 'core', name)):
        name = label(who.removeprefix('module:'))
        buffers = []
        rows += ['    . = ALIGN(64);', f'    {name}_lo = .;']
        for o, module in objects.items():
            if module != who:
                continue
            if not re.fullmatch(r'[\w.\-]+', o.name):
                raise ValueError(f'Invalid object name: {o.name}')
            for s in object_sections(o.read_bytes()):
                if not s.flags & 2 or not s.size:
                    continue
                if s.type == 8 and s.flags == 3 and (s.name == '.bss' or s.name.startswith('.bss.')):
                    if o not in buffers:
                        buffers.append(o)
                elif s.type != 1 or s.flags & 1:
                    raise ValueError(f'{o.name}: unexpected writable or non-PROGBITS section {s.name}')
            rows.append(f'    INPUT_SECTION_FLAGS(SHF_ALLOC & !SHF_WRITE) */{o.name}(*)')
        rows.append(f'    {name}_hi = .;')
        if buffers:
            state.extend(['    . = ALIGN(64);', f'    {name}_state_lo = .;'])
            state.extend(f'    */{o.name}(.bss .bss.*)' for o in buffers)
            state.extend([f'    {name}_state_hi = .;', '    . += 64;'])
    return '\n'.join(rows) + '\n', '\n'.join(state) + '\n'


def complete_report(report, plan, symbols, placed, early):
    """Verify the linked ranges independently of the generated script."""
    start, limit = zone_limits(plan['zone_start'])
    report['early'] = early
    report['free_bytes'] = limit - (symbols['z8_zone_state_hi'] - RW_VIEW)
    report['ai_ext'] = {'used_bytes': 0, 'limit': '0x4097F000'}
    if set(early) - {'core', *plan['native_modules']}:
        raise ValueError('Found early code of a disabled module')
    ranges = []
    for mid in ['core', *plan['native_modules']]:
        key = label(mid)
        entry = report['core'] if mid == 'core' else {'code': [], 'state': [], 'symbols': {}}
        recipe = plan['placement'].get(mid, 'linked')
        if ('early' in recipe) != (mid in early) and mid != 'core':
            raise ValueError(f'{mid}: early placement does not match the build plan')
        if ('linked' in recipe) != (key + '_lo' in symbols):
            raise ValueError(f'{mid}: linker placement does not match the build plan')
        if key + '_lo' in symbols:
            lo, hi = symbols[key + '_lo'], symbols[key + '_hi']
            if not start <= lo < hi <= symbols['z8_zone_code_hi']:
                raise ValueError(f'{mid}: invalid linked range {lo:#x}..{hi:#x}')
            expected = 'core' if mid == 'core' else 'module:' + mid
            if {who for a, b, who in placed.overlapping(lo, hi)} != {expected}:
                raise ValueError(f'{mid}: unexpected code owner in linked range')
            ranges.append((lo, hi, mid))
            if mid != 'core':
                entry['code'] = [f'0x{lo:X}', f'0x{hi:X}']
        elif mid not in early:
            raise ValueError(f'{mid}: no placed code')
        if key + '_state_lo' in symbols:
            a, b = symbols[key + '_state_lo'], symbols[key + '_state_hi']
            if not symbols['z8_zone_state_lo'] <= a <= b <= symbols['z8_zone_state_hi']:
                raise ValueError(f'{mid}: state outside boot zeroing range')
            if mid != 'core' and a < b:
                entry['state'] = [f'0x{a:X}', f'0x{b:X}']
        if mid != 'core':
            entry['early'] = early.get(mid, [])
            report['modules'][mid] = entry
    for mid in plan['zone_modules']:
        code = report['modules'][mid]['code']
        if code:
            ranges.append((int(code[0], 16), int(code[1], 16), mid))
    ranges.sort()
    for a, b in zip(ranges, ranges[1:]):
        if a[1] > b[0]:
            raise ValueError(f'{a[2]} overlaps {b[2]}')
    return report
