# SPDX-License-Identifier: GPL-3.0-only
"""Measure C64 before assembling its final native branches and initial data."""
import struct

import patch_c64_imenu_ui as ui
import z8_slots_image as slots
from z8_c10_memory import PATCH_ADDRESS
from z8_slots_layout import Layout


def _code(plan):
    return {r['address']: bytes(r['data']).rstrip(b'\0') for r in plan['regions']}


def build(pool, stock):
    # Only the lengths are taken from this sizing pass. The old main menu
    # generator leaves a 4 KiB hole between its static code and row adapters.
    probe = slots.compose(stock, Layout(64))
    rx = _code(probe)
    main = rx[Layout.main_code]
    if any(main[0x3000:0x4000]):
        raise ValueError('C64 menu split contains code')

    class Placed(Layout):
        boot_init = pool.alloc('core', 'runtime_init', probe['init']['blob_bytes'], 8)
        core_code = pool.alloc('c64-slots', 'slots', len(rx[Layout.core_code]), 16)
        main_code = pool.alloc('c64-slots', 'menu', len(main[:0x3000].rstrip(b'\0')), 16,
                               tail=(0x4000, len(main) - 0x4000))
        label_code = pool.alloc('c64-slots', 'labels', len(rx[Layout.label_code]), 16)
        imenu_code = pool.alloc('c64-slots', 'imenu', len(rx[Layout.imenu_code]), 16)
        code_base = min(core_code, main_code, label_code, imenu_code)
        code_bytes = boot_init - code_base

    ui_base = pool.alloc('c64-slots', 'ui', ui.CODE_VA - ui.EXT_TILE_TABLE_VA + len(ui.CODE_PAYLOAD), 4096)
    expected = {getattr(Placed, key): len(rx[getattr(Layout, key)]) for key in
                ('core_code', 'main_code', 'label_code', 'imenu_code')}
    expected[Placed.main_code + 0x4000] = len(main) - 0x4000
    expected[Placed.main_code] = len(main[:0x3000].rstrip(b'\0'))
    del probe
    layout = Placed(64)
    plan = slots.compose(stock, layout, pack_rx=True)
    actual = _code(plan)
    if {at: len(data) for at, data in actual.items()} != expected:
        raise ValueError('Size of C64 code changed after placement')

    sections = {p['address']: p for p in plan['patches']}
    blob = bytearray(sections[layout.boot_init]['replacement'])
    # The sparse initialization stream may contain backreferences. Only
    # literal copies have a corresponding location in the stored image.
    table = 0x200
    spans = []
    literal = 0
    while True:
        dest, n = struct.unpack_from('<II', blob, table)
        table += 8
        if not n:
            break
        if not n & 0x80000000:
            spans.append((dest, dest + n, literal))
            literal += n

    def replace(section, delta, fmt, old, new):
        off = layout.address(section) - layout.data_base + delta
        for lo, hi, start in spans:
            if lo <= off and off + struct.calcsize(fmt) <= hi:
                pos = table + start + off - lo
                if struct.unpack_from(fmt, blob, pos)[0] != old:
                    raise ValueError('Unexpected C64 initialization value')
                struct.pack_into(fmt, blob, pos, new)
                return
        raise ValueError('Missing literal in C64 initialization stream')

    for i in range(275):
        replace('labels', 0x1200 + 12 + 32 * i, '<H', 0x21F, 0x229)
    replace('status', 0x400, '<I', 64, 9)
    patches = [p for p in plan['patches'] if p['address'] not in (layout.boot_init, slots.HOOK, PATCH_ADDRESS)]
    return layout, patches, blob, dict(layout=layout, ui_base=ui_base,
                                       cache_invalidate=plan['plans']['core']['entries']['cache_invalidate'])
