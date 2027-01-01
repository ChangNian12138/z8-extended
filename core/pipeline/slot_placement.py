# SPDX-License-Identifier: GPL-3.0-only
"""First-copy code pool for startup, Picture Control and portrait video.

The allocator can only subdivide registered, unused, core-owned banks. In
particular it must never draw space from any later code or state mapping.
"""
from __future__ import annotations

import struct

from core.pipeline.ownership import Area, BASE, WriteLedger


class EarlyPool:
    def __init__(self, plan: dict, ledger: WriteLedger) -> None:
        self.ledger = ledger
        self.free = sorted((int(b['lo'], 16), int(b['hi'], 16)) for b in plan['banks']
                           if b['owner'] == 'core' and b['name'].startswith('early_rx_'))
        self.used = []
        self.limit = next(int(b['lo'], 16) for b in plan['banks'] if b['name'] == 'cjk_ext_2')
        if (not self.free or any(lo < BASE or hi > self.limit or lo >= hi for lo, hi in self.free)
                or any(a[1] > b[0] for a, b in zip(self.free, self.free[1:]))):
            raise ValueError('Invalid first-copy code pool')

    def alloc(self, module: str, name: str, size: int, align: int = 4, *, tail: tuple[int, int] | None = None) -> int:
        """Fit an aligned helper, optionally with a second span at a fixed relative offset."""
        if size <= 0 or align < 4 or align & (align - 1):
            raise ValueError(f'Invalid alignment or size for {name}')
        parts = [(0, (size + 3) & ~3)]
        if tail:
            if tail[0] < parts[0][1] or tail[0] % 4 or tail[1] <= 0:
                raise ValueError(f'Invalid split in {name}')
            parts.append((tail[0], (tail[1] + 3) & ~3))
        # Either part can determine the first legal start. Consider the
        # beginning of each free interval shifted back by its part's offset.
        candidates = {(lo - delta + align - 1) & -align for lo, _ in self.free for delta, _ in parts}
        for base in sorted(candidates):
            if all(any(a <= base + delta and base + delta + count <= b for a, b in self.free)
                   for delta, count in parts):
                break
        else:
            raise ValueError(f'First-copy pool is full for {module}/{name} ({size} bytes)')
        for delta, count in parts:
            start = base + delta
            end = start + count
            parent = self.ledger.areas.overlapping(start, end)
            if (len(parent) != 1 or parent[0][0] > start or parent[0][1] < end or
                    not parent[0][2].bank or parent[0][2].owner != 'core'
                    or self.ledger.written.overlapping(start, end)):
                raise ValueError(f'First-copy area in use at {start:#x}')
            owner = 'core' if module == 'core' else f'module:{module}'
            self.ledger.areas.put(start, end, Area(start, end, owner, bank=True))
            self.used.append((module, name if not delta else name + '_tail', start, end))
            a, b = next((a, b) for a, b in self.free if a <= start and end <= b)
            self.free.remove((a, b))
            self.free.extend((x, y) for x, y in ((a, start), (end, b)) if x < y)
            self.free.sort()
        return base

    def report(self) -> dict:
        out = {}
        for module, name, lo, hi in self.used:
            out.setdefault(module, []).append(dict(name=name, lo=f'0x{lo:08X}', hi=f'0x{hi:08X}'))
        return out


def install_storage(pool: EarlyPool, stock: bytes, img: bytearray, enabled: bool) -> dict:
    """Map the shared runtime page range even in a build without extended Picture Controls."""
    from z8_slots_image import HOOK, HOOK_INSN, COPY_END_SITE, copy_end_bytes, decode_copy_end, build_boot_init
    from z8_slots_layout import Layout
    from z8_c10_memory import reservation_patch
    from z8_picture_control import _assemble

    symbols = {}
    if enabled:
        from place_slots import build
        layout, patches, blob, symbols = build(pool, stock)
        for p in patches:
            at, old, new = p['source_offset'], p['expected'], p['replacement']
            if img[at:at + len(old)] != old:
                raise ValueError(f'C64 occupied at {p["address"]:#x}')
            img[at:at + len(new)] = new
        pool.ledger.step('module:c64-slots', img)
    else:
        # Every other module also uses the zeroed common state, but no
        # Picture Control tables, settings hooks or callbacks are needed.
        empty = bytes(Layout.reserved_bytes)
        size = len(build_boot_init(Layout(), empty)[0])

        class Runtime(Layout):
            boot_init = pool.alloc('core', 'runtime_init', size, 8)

        layout = Runtime()
        blob = build_boot_init(layout, empty)[0]
        if len(blob) != size:
            raise ValueError('Variable size runtime initializer')

    reservation = reservation_patch(stock)['patch']
    heap = reservation['source_offset']
    hook = HOOK - BASE
    init = layout.boot_init - BASE
    if (img[heap:heap + 4] != reservation['expected'] or img[hook:hook + 4] != HOOK_INSN
            or any(img[init:init + len(blob)])):
        raise ValueError('Unexpected boot mapping preimage')
    img[heap:heap + 4] = struct.pack('<I', layout.general_bytes)
    img[hook:hook + 4] = _assemble(f'b #{layout.boot_init}', HOOK)
    img[init:init + len(blob)] = blob
    at = COPY_END_SITE - BASE
    end = max(pool.limit, decode_copy_end(img[at:at + 8]))
    img[at:at + 8] = copy_end_bytes(end)
    pool.ledger.step('core', img)
    return symbols
