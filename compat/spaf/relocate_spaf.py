#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Relocate the optional South-Bridge single-point AF layer onto a z8-extended build.

This is the compat/nfp-style external adapter: the upstream project
(South-Bridge/z8-single-point-subject-detection, v36-lite, GPL-3.0) is never
copied into this repository.  Pass its unmodified checkout with
``--with-spaf <path>`` and this module reads only its ``data/`` directory,
relocates the 1,552-byte menu/UI core and the 7,600-byte arena into the
registered alias-free ``spaf_core`` bank (0x40948000..0x4094B000, covered by
``scan_physical_aliases_dual``), rewrites every branch/ADR/ADRP that points at
the old units, moves the AF title message id off 3137 to 0xFAD, dynamically
chains the currently-installed menu text handler, and relocates the NFP v0.5.2
opengate Q3 hook when it is present.

The adapter is applied after the normal z8-extended build has produced its
final MAIN and before the final identity/build-id stamp, so the caller must
re-stamp the identity afterwards.
"""
from __future__ import annotations

import hashlib
import json
import struct
from pathlib import Path

from core.pipeline.registry import load_registry

BASE = 0x40160000
MAIN_BYTES = 0x4E0495D


# The allocator, writer and alias audit must all use the same bank.
def _spaf_bank() -> tuple[int, int]:
    bank, = load_registry()['compat_adapters']['spaf']['relocated_banks']
    lo, hi = int(bank['lo'], 16), int(bank['hi'], 16)
    if (bank['name'] != 'spaf_core' or lo % 4096 or hi - lo != 0x3000
            or not BASE <= lo < hi <= BASE + MAIN_BYTES):
        raise ValueError('Expected one aligned 12 KiB spaf_core bank inside MAIN')
    return lo, hi


BANK_LO, BANK_HI = _spaf_bank()
CORE_VA = BANK_LO
CORE_OLD_VA = 0x401A0000
ARENA_VA = BANK_LO + 0x1000
ARENA_OLD_VA = 0x401E4000
ARENA_END = ARENA_VA + 7600

# Tail stubs inside the same bank.
CHAIN_SHIM = BANK_HI - 0x230
GATE_TEXT = BANK_HI - 0x200
GATE_S1 = BANK_HI - 0x190
GATE_S2 = BANK_HI - 0x100

TEXT_HOOK_VA = 0x4032E130
SPAF_TEXT_OFF = 0x40              # text handler entry inside the core
SPAF_TEXT_MISS_OFF = SPAF_TEXT_OFF + 0x28  # miss block -> chain shim
S1_SITE_VA = 0x40DFF688           # bl 0x40E236B0 (producer)
S1_ORIGINAL_VA = 0x40E236B0
S2_SITE_VA = 0x403852C4           # cmp w8,#0x13 -> dual-box dispatch
S2_ORIGINAL_CMP = 0x71004D1F      # cmp w8,#0x13
S2_CONTINUE_VA = 0x403852C8

TITLE_ID_OLD = 0x0C41
TITLE_ID_NEW = 0x0FAD

SAFE_CTRL_VA = 0xA1171B090
SAFE_MAGIC = 0x31464E5A

LANG35_PTR_VA = 0x4327C6B8        # language-35 table pointer (apply on pure, skip on NFP)

SKIP_SPAN_VAS = {
    0x4032E130,  # menu text head: installed with a dynamic chain gate
    0x410129FC,  # public version code
    0x4164AA90,  # runtime identity text
    0x44F64954,  # EG trailer identity text
}
SKIP_PATCH_NAMES = {
    'public_version',
    'identity_runtime',
    'identity_trailer',
}
CARRIER_PATCH_TAGS = {
    'carrier_photo_storage',
    'carrier_photo_aux',
    'carrier_video_storage',
    'carrier_video_aux',
}

# NFP v0.5.2 opengate Q3 hook (same detection contract as the K5 port).
Q3_ORIGIN_SITE = 0xDDE78C
Q3_RELOC_SITE = 0xDDD814
Q3_STORE_WORD = 0xB9037A60

# Hooks of modules/bird-af in stock code that this layer replaces. The two calls have moved to these addresses.
# At the others the layer has its own list of AF areas. Ten hold dynamic-area AF already and take the place of the hook.
# The two gates of recognition hold single-point AF alone: there the hook stays and adds to that list (Z8_SPAF in bird_areas.S).
BIRD_AF_GATES, BIRD_AF_GATE_AREAS = (0x40E3E698, 0x40F18DE8), 0x305A
BIRD_AF_SITES = {
    0x40F39FE8: 0x40F39E80,
    0x40F3EDAC: 0x40F3DC84,
    **{va: va for va in BIRD_AF_GATES},
    **dict.fromkeys((0x4042C044, 0x40DB64B4, 0x40DFC6B8, 0x40E2CC14, 0x40F2CC68, 0x40F2D450, 0x40F2D7CC, 0x40F2ED7C,
                     0x40FDBC7C, 0x4102FEE4)),
}


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _u32(buf: bytes | bytearray, off: int) -> int:
    return struct.unpack_from('<I', buf, off)[0]


def _branch_target(word: int, pc: int) -> int | None:
    if (word >> 26) not in (0x05, 0x25):
        return None
    imm = word & 0x03FFFFFF
    if imm & 0x02000000:
        imm -= 0x04000000
    return pc + imm * 4


def _encode_b(pc: int, target: int, link: bool = False) -> int:
    delta = target - pc
    if delta % 4 or not -(1 << 27) <= delta < (1 << 27):
        raise ValueError(f'branch out of range: {pc:#x} -> {target:#x}')
    return (0x94000000 if link else 0x14000000) | ((delta >> 2) & 0x03FFFFFF)


# v36-lite redirects the mask reads away from its initialized template to two
# saved words. An untouched word reads as zero. Keep the two pages independent
# and only use the existing transaction when the user actually toggles a row.
PHOTO_DEFAULT = 0x5F0
VIDEO_DEFAULT = 0x6F0
EXPLICIT_EMPTY = 1 << 31  # no row uses this bit, even on an older reader
MASK_BASE = 0xA03D49D04
MASK_AF = 0x40F411F8       # tst w8, w9 after photo/video selection
MASK_PHOTO = 0x40F413B8    # photo checkbox load
MASK_VIDEO = 0x40F413D4    # video checkbox load
MASK_TOGGLE = 0x40F414CC   # eor after a validated row selection


def _mask_context() -> dict[int, bytes]:
    """Validate the v36-lite fields, page selection, row bits and store boundary."""
    return {
        0x44ECB668: struct.pack('<3I', 0x3146415A, PHOTO_DEFAULT, VIDEO_DEFAULT),
        0x40F41208: struct.pack('<Q', MASK_BASE),
        0x40F414F8: struct.pack('<5Q', MASK_BASE, 0x4327A528, 0x4327A500, 0x4327A92C, 0x4327A910),
        0x4327A528: struct.pack('<10I', 1, 2, 4, 8, 16, 32, 64, 128, 256, 1024),
        0x4327A92C: struct.pack('<7I', 1, 16, 32, 64, 128, 512, 1024),
        # AF uses photo when w24 is zero, then passes through the original
        # subject type (which may itself be off) or zero.
        MASK_AF - 20: struct.pack('<5I', 0x5800012E, 0xB94005C9, 0xB94009CC, 0x7100031F, 0x1A8C0129),
        MASK_AF + 4: struct.pack('<I', 0x1A9F114B),
        0x40F413AC: struct.pack('<I', 0x58000A69),   # ldr x9, mask base literal
        0x40F41464: struct.pack('<I', 0x580004B5),   # ldr x21, same literal
        0x40F41480: struct.pack('<I', 0x910012B5),   # add x21, x21, #4
        0x40F414A0: struct.pack('<I', 0x910022B5),   # add x21, x21, #8
        MASK_TOGGLE - 8: struct.pack('<2I', 0xB8745ACA, 0xB94002AB),
        MASK_TOGGLE + 4: struct.pack('<I', 0xB90002AB),  # str w11, [x21]
    }


def _mask_code() -> dict[int, tuple[bytes, bytes]]:
    """Map each site and its private in-bank continuation to (expected, final)."""
    def mov(reg: int, value: int) -> int:
        return 0x52800000 | (value << 5) | reg       # movz Wreg, #value

    def resolve(reg: int, *default: int) -> list[int]:
        # Resolve zero lazily. Compare with EXPLICIT_EMPTY using only the
        # destination register, preserving all other registers and NZCV.
        flip = 0x52010000 | (reg << 5) | reg        # eor Wreg, Wreg, #0x80000000
        return [0x35000000 | ((len(default) + 1) << 5) | reg, *default,
                flip, 0x34000040 | reg, flip]       # cbz Wreg, +8

    af = 0x6A09011F        # tst w8, w9
    photo = 0xB9400534     # ldr w20, [x9, #4]
    video = 0xB9400934     # ldr w20, [x9, #8]
    toggle = 0x4A0A016B    # eor w11, w11, w10
    blocks = (
        (MASK_AF, af, [
            *resolve(9, mov(9, VIDEO_DEFAULT), 0x35000058,  # cbnz w24, +8
                     mov(9, PHOTO_DEFAULT)), af]),
        (MASK_PHOTO, photo, [photo, *resolve(20, mov(20, PHOTO_DEFAULT))]),
        (MASK_VIDEO, video, [video, *resolve(20, mov(20, VIDEO_DEFAULT))]),
        (MASK_TOGGLE, toggle, [
            # Bit 2 of the checked word address is clear for photo, set for video.
            *resolve(11, mov(11, PHOTO_DEFAULT), 0x36100055,  # tbz w21, #2, +8
                     mov(11, VIDEO_DEFAULT)),
            toggle, 0x3500004B, 0x52B0000B]),  # cbnz w11, +8 / mov w11, #EXPLICIT_EMPTY
    )
    out = {}
    dest = CORE_VA + 0x700  # after the pinned 1552-byte core, before the arena
    for site, original, words in blocks:
        words.append(_encode_b(dest + 4 * len(words), site + 4))
        blob = struct.pack(f'<{len(words)}I', *words)
        if dest + len(blob) > ARENA_VA:
            raise ValueError('SPAF mask helper overlaps arena')
        out[site] = (struct.pack('<I', original), struct.pack('<I', _encode_b(site, dest)))
        out[dest] = (bytes(len(blob)), blob)
        dest += len(blob)
    return out


def _check_masks(image: bytes | bytearray, *, final: bool) -> None:
    expected = _mask_context()
    expected.update({va: pair[int(final)] for va, pair in _mask_code().items()})
    for va, data in expected.items():
        if image[va - BASE:va - BASE + len(data)] != data:
            raise ValueError(f'Incorrect SPAF mask {"output" if final else "preimage"} at {va:#x}')


def _movz_movk(reg: int, value: int) -> list[int]:
    chunks = [(value >> (16 * i)) & 0xFFFF for i in range(4)]
    out = [0xD2800000 | (chunks[0] << 5) | reg]
    for i in range(1, 4):
        if chunks[i]:
            out.append(0xF2800000 | (i << 21) | (chunks[i] << 5) | reg)
    return out


def _ldp_x(rt1: int, rt2: int, sp_off: int, writeback: bool = False) -> int:
    imm7 = sp_off // 8
    base = 0xA8C00000 if writeback else 0xA9400000
    return base | ((imm7 & 0x7F) << 15) | (rt2 << 10) | (31 << 5) | rt1


def _remap_address(addr: int, mappings: list[tuple[int, int, int]]) -> int:
    for old_lo, old_hi, new_lo in mappings:
        if old_lo <= addr < old_hi:
            return new_lo + (addr - old_lo)
    return addr


def _remap_branches(buf: bytes, va: int, mappings: list[tuple[int, int, int]]) -> bytes:
    """Rewrite B/BL/B.cond targets that point into the relocated units."""
    out = bytearray(buf)
    for off in range(0, len(out) - 3, 4):
        pc = va + off
        pc_new = _remap_address(pc, mappings)
        word = _u32(out, off)
        op = (word >> 26) & 0x3F
        if op in (0x05, 0x25):
            target = _branch_target(word, pc)
            new_target = _remap_address(target, mappings)
            if (new_target - pc_new) != (target - pc):
                struct.pack_into('<I', out, off, _encode_b(pc_new, new_target, op == 0x25))
        elif (word & 0xFF000010) == 0x54000000:  # B.cond
            imm = (word >> 5) & 0x7FFFF
            if imm & 0x40000:
                imm -= 0x80000
            target = pc + imm * 4
            new_target = _remap_address(target, mappings)
            if (new_target - pc_new) != (target - pc):
                delta = (new_target - pc_new) >> 2
                if not -(1 << 18) <= delta < (1 << 18):
                    raise ValueError(f'B.cond out of range at {pc:#x}')
                struct.pack_into('<I', out, off,
                                 (word & ~(0x7FFFF << 5)) | ((delta & 0x7FFFF) << 5))
    return bytes(out)


def _relocate_unit(buf: bytes, old_va: int, new_va: int,
                   mappings: list[tuple[int, int, int]]) -> bytes:
    """Relocate a unit: rewrite every PC-relative branch/ADR/ADRP.

    Every instruction must be re-encoded against the new PC even when its
    target is outside the moved units (a stock function call must keep the
    same absolute target).  Only rewriting targets that lie inside the
    relocated range leaves all external calls biased by the relocation delta.
    """
    out = bytearray(buf)
    for off in range(0, len(out) - 3, 4):
        pc_old = old_va + off
        pc_new = new_va + off
        word = _u32(out, off)
        op = (word >> 26) & 0x3F
        if op in (0x05, 0x25):
            target = _branch_target(word, pc_old)
            new_target = _remap_address(target, mappings)
            struct.pack_into('<I', out, off, _encode_b(pc_new, new_target, op == 0x25))
        elif (word & 0xFF000010) == 0x54000000:  # B.cond
            imm = (word >> 5) & 0x7FFFF
            if imm & 0x40000:
                imm -= 0x80000
            target = pc_old + imm * 4
            new_target = _remap_address(target, mappings)
            delta = (new_target - pc_new) >> 2
            if not -(1 << 18) <= delta < (1 << 18):
                raise ValueError(f'B.cond out of range at {pc_old:#x}')
            struct.pack_into('<I', out, off,
                             (word & ~(0x7FFFF << 5)) | ((delta & 0x7FFFF) << 5))
        elif (word & 0x9F000000) == 0x10000000:  # ADR
            imm = (((word >> 5) & 0x7FFFF) << 2) | ((word >> 29) & 3)
            if imm & 0x100000:
                imm -= 0x200000
            target = pc_old + imm
            new_target = _remap_address(target, mappings)
            delta = new_target - pc_new
            if not -(1 << 20) <= delta < (1 << 20):
                raise ValueError(f'ADR out of range at {pc_old:#x}')
            val = delta & 0x1FFFFF
            struct.pack_into('<I', out, off,
                             (word & ~((0x7FFFF << 5) | (3 << 29))) |
                             ((val >> 2) << 5) | ((val & 3) << 29))
        elif (word & 0x9F000000) == 0x90000000:  # ADRP
            imm = (((word >> 5) & 0x7FFFF) << 2) | ((word >> 29) & 3)
            if imm & 0x100000:
                imm -= 0x200000
            target = (pc_old & ~0xFFF) + (imm << 12)
            new_target = _remap_address(target, mappings)
            delta = new_target - (pc_new & ~0xFFF)
            if delta % 0x1000:
                raise ValueError(f'ADRP target not page aligned at {pc_old:#x}')
            val = delta >> 12
            if not -(1 << 20) <= val < (1 << 20):
                raise ValueError(f'ADRP out of range at {pc_old:#x}')
            val &= 0x1FFFFF
            struct.pack_into('<I', out, off,
                             (word & ~((0x7FFFF << 5) | (3 << 29))) |
                             ((val >> 2) << 5) | ((val & 3) << 29))
    return bytes(out)


def _migrate_title_id(buf: bytes) -> tuple[bytes, int]:
    """Move the AF title message-id 3137 (0x0C41) to 0xFAD in a blob.

    Rewrites only the two encoding shapes used by the upstream data:
    ``cmp wN, #0x0C41`` (SUBS WZR) and literal word32 0x00000C41 tables.
    """
    out = bytearray(buf)
    hits = 0
    for off in range(0, len(out) - 3, 4):
        word = _u32(out, off)
        if (word & 0xFFC0001F) == 0x7100001F and ((word >> 10) & 0xFFF) == TITLE_ID_OLD:
            struct.pack_into('<I', out, off, (word & ~(0xFFF << 10)) | (TITLE_ID_NEW << 10))
            hits += 1
        elif word == TITLE_ID_OLD:
            struct.pack_into('<I', out, off, TITLE_ID_NEW)
            hits += 1
    return bytes(out), hits


def _detect_nfp_q3(image: bytes | bytearray) -> dict | None:
    site = Q3_ORIGIN_SITE
    word = _u32(image, site)
    if (word >> 26) != 0x05:
        return None
    stub = _branch_target(word, site + BASE)
    if stub is None:
        return None
    expected = site + 4 + BASE
    body = bytes(image[stub - BASE: stub - BASE + 0x40])
    for i in range(0, len(body) - 3, 4):
        w = _u32(body, i)
        if (w >> 26) == 0x05 and _branch_target(w, stub + i) == expected:
            return {'site': site, 'stub': stub, 'ret_va': stub + i, 'ret_target': expected}
    return None


def _relocate_q3(image: bytearray, q3: dict) -> None:
    site = Q3_RELOC_SITE
    if _u32(image, site) != Q3_STORE_WORD:
        raise SystemExit(f'Q3 relocation site {site:#x} changed')
    struct.pack_into('<I', image, site, _encode_b(site + BASE, q3['stub']))
    struct.pack_into('<I', image, q3['ret_va'] - BASE,
                     _encode_b(q3['ret_va'], site + 4 + BASE))


def _validate_rows(rows: list, stock: bytes, *, patches: bool) -> None:
    """All offsets belong to the stock MAIN, including entries skipped by this adapter."""
    if not isinstance(rows, list):
        raise ValueError('Expected a SPAF entry list')
    used = set()
    names = set()
    for row in rows:
        try:
            va, off = int(row['va'], 16), int(row['file_offset'], 16)
            data = bytes.fromhex(row['new_hex' if patches else 'bytes'])
            if patches:
                name, width, old = row['name'], row['width'], bytes.fromhex(row['old_hex'])
        except (KeyError, TypeError, ValueError) as exc:
            raise ValueError('Malformed SPAF entry') from exc
        if (va != BASE + off or off < 0 or off % 4 or not data or len(data) % 4
                or off + len(data) > len(stock)):
            raise ValueError(f'Invalid SPAF offset or size at {va:#x}')
        words = range(off, off + len(data), 4)
        if not used.isdisjoint(words):
            raise ValueError(f'Overlapping SPAF entries at {va:#x}')
        used.update(words)
        if patches:
            if not isinstance(name, str) or not name or name in names:
                raise ValueError('Missing or duplicate SPAF patch name')
            names.add(name)
            if (type(width) is not int or width != len(data) or len(old) != width
                    or old != stock[off:off + width]):
                raise ValueError(f'Invalid SPAF patch width or stock preimage at {va:#x}')


def _load_data(repo: Path, stock: bytes) -> tuple[list, list, bytes, bytes, dict]:
    inputs = {}
    for name in ('af0447-spans-lite.json', 'patches-lite.json', 'core_lite.bin', 'arena_v35.bin'):
        raw = (repo / 'data' / name).read_bytes()
        inputs[name] = raw.replace(b'\r\n', b'\n') if name.endswith('.json') else raw
    spans_doc = json.loads(inputs['af0447-spans-lite.json'])
    patches_doc = json.loads(inputs['patches-lite.json'])
    if (not isinstance(spans_doc, dict) or not isinstance(patches_doc, dict)
            or spans_doc.get('schema') != 'z8-af0447-spans-lite/v1'
            or patches_doc.get('schema') != 'z8-af0447-v36lite-patches/v1'
            or patches_doc.get('stock_sha256') != hashlib.sha256(stock).hexdigest()):
        raise ValueError('Wrong SPAF schema or stock MAIN')
    spans, patches = spans_doc.get('spans'), patches_doc.get('patches')
    _validate_rows(spans, stock, patches=False)
    _validate_rows(patches, stock, patches=True)
    core, arena = inputs['core_lite.bin'], inputs['arena_v35.bin']
    if spans_doc.get('count') != len(spans) or len(core) != 1552 or len(arena) != 7600:
        raise ValueError('Invalid SPAF entry count or unit sizes')
    digests = {name: hashlib.sha256(raw).hexdigest() for name, raw in inputs.items()}
    if digests != load_registry()['compat_adapters']['spaf']['input_sha256']:
        raise ValueError('SPAF v36-lite data differs from the reviewed upstream files')
    return spans, patches, core, arena, digests


def _language_shared(image: bytearray, stock: bytes, nfp_enabled: bool) -> bool:
    from core.pipeline.share_tables import pair
    if nfp_enabled:
        from compat.nfp.apply_nfp import STRING_TABLES
        languages = pair(image, 0)
        if languages[0] != STRING_TABLES or not languages[1] or languages != pair(image, 35):
            raise ValueError('Invalid NFP shared language 35 table')
    elif pair(image, 35)[0] != pair(stock, 35)[0]:
        raise ValueError('Unexpected language 35 pointer without NFP')
    return nfp_enabled


def _lift_bird_hooks(image: bytearray, stock: bytes) -> dict[int, int]:
    """Put the stock instructions back under the hooks of modules/bird-af, and return the hooks."""
    hooks = {}
    for va in BIRD_AF_SITES:
        off = va - BASE
        if image[off:off + 4] != stock[off:off + 4]:
            hooks[va] = _u32(image, off)
            image[off:off + 4] = stock[off:off + 4]
    return hooks


def _place_bird_hooks(image: bytearray, stock: bytes, hooks: dict[int, int]) -> None:
    for va, hook in hooks.items():
        off, moved = va - BASE, BIRD_AF_SITES[va]
        if image[off:off + 4] == stock[off:off + 4]:
            struct.pack_into('<I', image, off, hook)
        elif va in BIRD_AF_GATES:
            if _u32(image, off) >> 5 & 0xFFFF != BIRD_AF_GATE_AREAS:
                raise SystemExit(f'the list of AF areas at {va:#x} is not {BIRD_AF_GATE_AREAS:#x}')
            struct.pack_into('<I', image, off, hook)
        elif moved:
            if _branch_target(_u32(image, moved - BASE), moved) != _branch_target(_u32(stock, off), va):
                raise SystemExit(f'the call of {va:#x} is not at {moved:#x}')
            struct.pack_into('<I', image, moved - BASE, _encode_b(moved, _branch_target(hook, va), True))


def _safe_test(va: int) -> tuple[list[int], int, int]:
    """Return (code, idx_cbnz, idx_bne) for the z8x safe-bypass test.

    Uses only IP0/IP1 (x16/x17) so mid-function gates such as GATE_S2 never
    clobber caller-saved x15.
    """
    code = _movz_movk(16, SAFE_CTRL_VA)
    code.append(0xB9400800 | (16 << 5) | 17)                  # ldr w17,[x16,#8] (safe_bypass)
    idx_cbnz = len(code)
    code.append(0x35000000)                                    # cbnz w17,bypass
    code.append(0xB9400000 | (16 << 5) | 17)                  # ldr w17,[x16]    (magic)
    magic = _movz_movk(16, SAFE_MAGIC)
    # _movz_movk emits X-register MOVZ/MOVK; truncating to W is fine for a 32-bit value.
    magic = [(w & ~(1 << 31)) for w in magic]
    code.extend(magic)
    code.append(0x6B00001F | (16 << 16) | (17 << 5))          # cmp w17,w16
    idx_bne = len(code)
    code.append(0x54000000)                                    # b.ne bypass
    return code, idx_cbnz, idx_bne


def _patch_safe_branches(code: list[int], idx_cbnz: int, idx_bne: int, bypass_idx: int) -> None:
    bypass_off = bypass_idx * 4
    code[idx_cbnz] = 0x35000011 | (((bypass_off - idx_cbnz * 4) >> 2) << 5)
    code[idx_bne] = 0x54000001 | (((bypass_off - idx_bne * 4) >> 2) << 5)


def _text_gate(spaf_entry: int, text_target: int, gate_va: int | None = None) -> bytes:
    gate_va = GATE_TEXT if gate_va is None else gate_va
    code, idx_cbnz, idx_bne = _safe_test(gate_va)
    branch_idx = len(code)
    code.append(0x14000000)                 # b spaf_entry
    bypass_idx = len(code)
    code.append(0x14000000)                 # b text_target
    _patch_safe_branches(code, idx_cbnz, idx_bne, bypass_idx)
    code[branch_idx] = _encode_b(gate_va + branch_idx * 4, spaf_entry)
    code[bypass_idx] = _encode_b(gate_va + bypass_idx * 4, text_target)
    return b''.join(struct.pack('<I', w) for w in code)


def _s1_gate(gate_va: int | None = None, arena_va: int | None = None) -> bytes:
    gate_va = GATE_S1 if gate_va is None else gate_va
    arena_va = ARENA_VA if arena_va is None else arena_va
    code, idx_cbnz, idx_bne = _safe_test(gate_va)
    branch_idx = len(code)
    code.append(0x14000000)                 # b arena
    bypass_idx = len(code)
    code.append(0x14000000)                 # b S1_ORIGINAL_VA (tail-call preserves x30)
    _patch_safe_branches(code, idx_cbnz, idx_bne, bypass_idx)
    code[branch_idx] = _encode_b(gate_va + branch_idx * 4, arena_va)
    code[bypass_idx] = _encode_b(gate_va + bypass_idx * 4, S1_ORIGINAL_VA)
    return b''.join(struct.pack('<I', w) for w in code)


def _s2_gate(gate_va: int | None = None, arena_va: int | None = None) -> bytes:
    gate_va = GATE_S2 if gate_va is None else gate_va
    arena_va = ARENA_VA if arena_va is None else arena_va
    code, idx_cbnz, idx_bne = _safe_test(gate_va)
    branch_idx = len(code)
    code.append(0x14000000)                 # b arena + 0x1D50
    bypass_idx = len(code)
    code.append(S2_ORIGINAL_CMP)
    code.append(0x14000000)                 # b S2_CONTINUE_VA
    _patch_safe_branches(code, idx_cbnz, idx_bne, bypass_idx)
    code[branch_idx] = _encode_b(gate_va + branch_idx * 4, arena_va + 0x1D50)
    code[bypass_idx + 1] = _encode_b(gate_va + (bypass_idx + 1) * 4, S2_CONTINUE_VA)
    return b''.join(struct.pack('<I', w) for w in code)


def _chain_shim(text_target: int, shim_va: int | None = None) -> bytes:
    shim_va = CHAIN_SHIM if shim_va is None else shim_va
    code: list[int] = [
        0x2A1503E0 | (21 << 16),            # mov w0, w21
        0x2A1603E1 | (22 << 16),            # mov w1, w22
        0xAA1403E2 | (20 << 16),            # mov x2, x20
        0xAA1303E3 | (19 << 16),            # mov x3, x19
        _ldp_x(20, 19, 0x20),               # ldp x20,x19,[sp,#0x20]
        _ldp_x(22, 21, 0x10),               # ldp x22,x21,[sp,#0x10]
        _ldp_x(29, 30, 0x30, writeback=True),  # ldp x29,x30,[sp],#0x30
    ]
    code.append(_encode_b(shim_va + len(code) * 4, text_target))
    return b''.join(struct.pack('<I', w) for w in code)


def verify_hooks(image: bytes | bytearray, receipt: dict) -> None:
    """Check normal and fallback destinations in the finished image, including the miss path."""
    _check_masks(image, final=True)
    handler = int(receipt['text_chain_target'], 16)
    miss = CORE_VA + SPAF_TEXT_MISS_OFF
    for va, data in (
        (TEXT_HOOK_VA, struct.pack('<I', _encode_b(TEXT_HOOK_VA, GATE_TEXT))),
        (miss, struct.pack('<I', _encode_b(miss, CHAIN_SHIM))),
        (S1_SITE_VA, struct.pack('<I', _encode_b(S1_SITE_VA, GATE_S1, link=True))),
        (S2_SITE_VA, struct.pack('<I', _encode_b(S2_SITE_VA, GATE_S2))),
        (CHAIN_SHIM, _chain_shim(handler)),
        (GATE_TEXT, _text_gate(CORE_VA + SPAF_TEXT_OFF, handler)),
        (GATE_S1, _s1_gate()),
        (GATE_S2, _s2_gate()),
    ):
        if image[va - BASE:va - BASE + len(data)] != data:
            raise ValueError(f'Incorrect SPAF hook or continuation at {va:#x}')
    q3 = receipt['nfp_q3']
    if q3 is not None:
        relocated = Q3_RELOC_SITE + BASE
        if (_u32(image, Q3_RELOC_SITE) != _encode_b(relocated, q3['stub'])
                or _u32(image, q3['ret_va'] - BASE) != _encode_b(q3['ret_va'], relocated + 4)):
            raise ValueError('Incorrect SPAF/NFP Q3 continuation')


def apply_spaf(img: bytearray, stock_main: bytes, repo: Path, *, nfp_enabled: bool = False) -> dict:
    """Apply the single-point AF layer in the registered spaf_core bank."""
    if len(img) < MAIN_BYTES or len(stock_main) != MAIN_BYTES:
        raise SystemExit('unexpected MAIN length')
    spans, patches, core, arena, digests = _load_data(repo, stock_main)
    shared = _language_shared(img, stock_main, nfp_enabled)
    if (_u32(img, S1_SITE_VA - BASE) != _encode_b(S1_SITE_VA, S1_ORIGINAL_VA, link=True)
            or _u32(img, S2_SITE_VA - BASE) != S2_ORIGINAL_CMP):
        raise ValueError('SPAF producer or dual-box site differs from stock')

    if any(img[BANK_LO - BASE:BANK_HI - BASE]):
        raise SystemExit('spaf bank is not zero before applying the overlay')

    mappings = [
        (CORE_OLD_VA, CORE_OLD_VA + len(core), CORE_VA),
        (ARENA_OLD_VA, ARENA_OLD_VA + len(arena), ARENA_VA),
    ]

    # Dynamic menu-text chain target (z8-extended already hooked 0x4032E130).
    text_target = _branch_target(_u32(img, TEXT_HOOK_VA - BASE), TEXT_HOOK_VA)
    if (text_target is None or _u32(img, TEXT_HOOK_VA - BASE) >> 26 != 0x05
            or not BASE <= text_target < BASE + len(img)):
        raise SystemExit('0x4032E130 is not a branch in this build')

    # NFP Q3 hook is detected before the large AF span overwrites its site.
    q3 = _detect_nfp_q3(img)
    if nfp_enabled != (q3 is not None):
        raise ValueError('SPAF Q3 hook does not match NFP selection')

    image = bytearray(img)
    bird_hooks = _lift_bird_hooks(image, stock_main)
    title_hits = 0
    applied_spans = applied_patches = 0

    for s in spans:
        va = int(s['va'], 16)
        if va in SKIP_SPAN_VAS:
            continue
        off = int(s['file_offset'], 16)
        new = bytes.fromhex(s['bytes'])
        new = _remap_branches(new, va, mappings)
        new, hits = _migrate_title_id(new)
        title_hits += hits
        old = stock_main[off:off + len(new)]
        cur = bytes(image[off:off + len(new)])
        if va == LANG35_PTR_VA and shared:
            continue
        if cur == new:
            continue
        ok = cur == old
        if not ok and q3 is not None and va <= q3['site'] + BASE < va + len(new):
            diffs = [i for i in range(len(cur)) if cur[i] != old[i]]
            q3_va = q3['site'] + BASE
            ok = bool(diffs) and all(q3_va <= va + i < q3_va + 4 for i in diffs)
        if not ok:
            raise SystemExit(f'span preimage mismatch at {va:#x}')
        image[off:off + len(new)] = new
        applied_spans += 1

    for p in patches:
        if p['name'] in SKIP_PATCH_NAMES or p['name'] in CARRIER_PATCH_TAGS:
            continue
        off = int(p['file_offset'], 16)
        old = bytes.fromhex(p['old_hex'])
        new = bytes.fromhex(p['new_hex'])
        va = int(p['va'], 16)
        new = _remap_branches(new, va, mappings)
        new, hits = _migrate_title_id(new)
        title_hits += hits
        cur = bytes(image[off:off + len(new)])
        if va == LANG35_PTR_VA and shared:
            continue
        if cur == new:
            continue
        if cur != old:
            raise SystemExit(f'patch preimage mismatch: {p["name"]} at {va:#x}')
        image[off:off + len(new)] = new
        applied_patches += 1

    if q3 is not None:
        _relocate_q3(image, q3)
    _place_bird_hooks(image, stock_main, bird_hooks)

    # Core/arena relocation with dynamic title-id migration.
    core_new = _relocate_unit(core, CORE_OLD_VA, CORE_VA, mappings)
    arena_new = _relocate_unit(arena, ARENA_OLD_VA, ARENA_VA, mappings)
    core_new, hits = _migrate_title_id(core_new)
    title_hits += hits
    arena_new, hits = _migrate_title_id(arena_new)
    title_hits += hits
    if any(image[CORE_VA - BASE:CORE_VA - BASE + len(core_new)]):
        raise SystemExit('core target region is not zero')
    if any(image[ARENA_VA - BASE:ARENA_VA - BASE + len(arena_new)]):
        raise SystemExit('arena target region is not zero')
    image[CORE_VA - BASE:CORE_VA - BASE + len(core_new)] = core_new
    image[ARENA_VA - BASE:ARENA_VA - BASE + len(arena_new)] = arena_new

    text_gate = _text_gate(CORE_VA + SPAF_TEXT_OFF, text_target)
    tail = [
        (CHAIN_SHIM, _chain_shim(text_target, CHAIN_SHIM)),
        (GATE_TEXT, text_gate),
        (GATE_S1, _s1_gate(GATE_S1, ARENA_VA)),
        (GATE_S2, _s2_gate(GATE_S2, ARENA_VA)),
    ]
    for va, blob in tail:
        if va < ARENA_END or va + len(blob) > BANK_HI:
            raise SystemExit(f'tail region {va:#x} overlaps arena or bank end')
        if any(image[va - BASE:va - BASE + len(blob)]):
            raise SystemExit(f'tail region {va:#x} is not zero')
        image[va - BASE:va - BASE + len(blob)] = blob

    # Patch miss block -> shim, text head -> gate, S1/S2 -> gates.
    struct.pack_into('<I', image, CORE_VA - BASE + SPAF_TEXT_MISS_OFF,
                     _encode_b(CORE_VA + SPAF_TEXT_MISS_OFF, CHAIN_SHIM))
    struct.pack_into('<I', image, TEXT_HOOK_VA - BASE,
                     _encode_b(TEXT_HOOK_VA, GATE_TEXT))
    struct.pack_into('<I', image, S1_SITE_VA - BASE,
                     _encode_b(S1_SITE_VA, GATE_S1, link=True))
    struct.pack_into('<I', image, S2_SITE_VA - BASE,
                     _encode_b(S2_SITE_VA, GATE_S2))

    _check_masks(image, final=False)
    for va, (_, data) in _mask_code().items():
        image[va - BASE:va - BASE + len(data)] = data

    receipt = {
        'mask_defaults': {'photo': PHOTO_DEFAULT, 'video': VIDEO_DEFAULT,
                          'explicit_empty': EXPLICIT_EMPTY, 'write_on_read': False},
        'spans_applied': applied_spans,
        'patches_applied': applied_patches,
        'title_id_touchpoints': title_hits,
        'bank_lo': hex(BANK_LO),
        'bank_hi': hex(BANK_HI),
        'core_va': hex(CORE_VA),
        'arena_va': hex(ARENA_VA),
        'chain_shim': hex(CHAIN_SHIM),
        'gate_text': hex(GATE_TEXT),
        'text_gate_resume': hex(GATE_TEXT + len(text_gate) - 4),
        'gate_s1': hex(GATE_S1),
        'gate_s2': hex(GATE_S2),
        'text_chain_target': hex(text_target),
        'input_sha256': digests,
        'language_35_shared': shared,
        'nfp_q3': q3,
        'safe_bypass_gated': ['menu-text', 'producer-S1', 'dualbox-S2'],
    }
    verify_hooks(image, receipt)
    img[:] = image
    return receipt
