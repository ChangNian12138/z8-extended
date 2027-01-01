#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the shared input and sound paths of one or more final MAIN images.

Pass one build directory per variant. Unicorn runs the linked instructions
against the actual ROM tables and simulated boot and LUT settings.
"""
import argparse
import json
from pathlib import Path
import struct

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
import unicorn.arm64_const as r

from arm64_asm import elf_symbols
from check_early_arm64 import BASE, DATA, SCRATCH, SIZE, selected_bitmaps, stock_bitmap_chains

RETURN = SCRATCH + 0x1000
SP = SCRATCH + 0xC000
INIT = 0xA02808000
PAGES = 0xA028F4CC0
CTRL, ANCHOR = 0xA1171B090, 0xA11640000


class Hooks:
    def __init__(self, build):
        zone = json.loads((build / 'zone.json').read_text())
        self.enabled = set(zone['modules'])
        self.sym = elf_symbols(build / 'stage1/payload.elf')
        main = (build / 'main.main').read_bytes()
        self.cpu = u = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
        u.mem_map(BASE, (len(main) + 4095) & ~4095)
        u.mem_write(BASE, main)
        u.mem_map(INIT, 0x2AD000)
        u.mem_write(INIT, main[0x4B13000:0x4B13000 + 0x2AD000])
        u.mem_map(0xA032B5000, 0x46000)
        u.mem_write(0xA032B50C8 + 2 * 8, struct.pack('<Q', PAGES))
        u.mem_map(SCRATCH, 0x10000)
        u.mem_map(0xA03BD0000, 4096)
        u.mem_map(DATA, SIZE)
        state = int(zone['state_lo'], 16)
        u.mem_map(state, (int(zone['state_hi'], 16) - state + 4095) & ~4095)

    def master_switch(self, on, *, safe=False):
        # z8_nf_shared.h boot state and the frozen V71r7DramAnchor settings.
        mask = 4 if 'lut-3d' in self.enabled else 0
        self.cpu.mem_write(CTRL, struct.pack('<5I', 0x31464E5A, 2, safe, 0, mask))
        self.cpu.mem_write(ANCHOR, struct.pack('<I44x4B', 0x56373137, on, 7, 0, 1))
        assert self.run(self.sym['photo_service_enabled']) == int(on and not safe)

    def run(self, pc, end=RETURN, *, sp=SP, **registers):
        u = self.cpu
        u.reg_write(r.UC_ARM64_REG_SP, SP)
        u.reg_write(r.UC_ARM64_REG_LR, RETURN)
        for name, value in registers.items():
            u.reg_write(getattr(r, 'UC_ARM64_REG_' + name.upper()), value)
        u.emu_start(pc, end, count=100000)
        assert u.reg_read(r.UC_ARM64_REG_PC) == end, (hex(pc), hex(end))
        assert u.reg_read(r.UC_ARM64_REG_SP) == sp
        return u.reg_read(r.UC_ARM64_REG_X0)

    def read(self, addr, fmt='I'):
        return struct.unpack('<' + fmt, self.cpu.mem_read(addr, struct.calcsize('<' + fmt)))[0]

    def keys(self):
        self.cpu.mem_write(SCRATCH, bytes(44))
        self.run(0x41020F80, 0x41020F84, x21=SCRATCH, w11=0x8123, w8=0x4521)
        assert self.read(SCRATCH, 'Q') == 0x452100008123
        assert self.cpu.reg_read(r.UC_ARM64_REG_W11) == 0x8123
        assert self.cpu.reg_read(r.UC_ARM64_REG_W8) == 0x4521
        assert self.cpu.reg_read(r.UC_ARM64_REG_LR) == RETURN

    def shutter(self):
        for pc, end, value in ((0x40F6CFF0, 0x40F9CCCC, SCRATCH),
                               (0x40F6E174, 0x40F9CD54, 0), (0x40F6E174, 0x40F9CD54, 1)):
            assert self.run(pc, end, x0=value) == value
            assert self.cpu.reg_read(r.UC_ARM64_REG_LR) == pc + 4

    def menu(self):
        # Both the original 119-row picker and Face Priority's extended one.
        f2 = PAGES + 0x221 * 96
        descriptor = self.read(f2 + 80, 'Q')
        rows = self.read(descriptor + 16, 'Q')
        count = self.read(descriptor + 32, 'H')
        assert count == 119 + int('face-priority' in self.enabled)
        original = self.cpu.mem_read(rows, count * 44)
        start = 100 * 44
        assert struct.unpack_from('<II12xII', original, start) == (0x33F, 0xF2, 0x1159, 0x329A)
        self.run(self.sym['lut_dial_start'])
        for on, safe in ((True, False), (True, True), (True, False), (False, False)):
            self.master_switch(on, safe=safe)
            active = on and not safe
            assert self.run(0x403DB694, w0=2, w1=0x221) == f2
            current = self.read(f2 + 80, 'Q')
            assert (current != descriptor) == active
            assert self.read(current + 32, 'H') == count
            selected = self.read(current + 16, 'Q')
            expected = bytearray(original)
            if active:
                for index, name in ((0, 'text_name'), (1, 'text_help'), (5, 'icon_both')):
                    struct.pack_into('<I', expected, start + 4 * index, self.read(self.sym['lut_dial_' + name]))
            assert self.cpu.mem_read(selected, len(expected)) == expected
            if 'face-priority' not in self.enabled:
                self.run(0x405352FC, 0x40535300, w22=0x33F)
                assert self.cpu.reg_read(r.UC_ARM64_REG_W1) == struct.unpack_from('<I', expected, start)[0]
        print(f'  f2 preserved {count} rows on enable, safe bypass, restore and disable')

    def tiles(self):
        # Leave the LUT switch off and verify each displaced instruction.
        self.master_switch(False)
        self.cpu.mem_write(SCRATCH, struct.pack('<III', 0, 3, 42))
        self.run(0x404D8CD4, 0x404D8CD8, x8=SCRATCH, w9=7, x22=SCRATCH)
        assert self.read(SCRATCH + 521, 'B') == 7
        self.run(0x4048B2BC, 0x4048B2C0, sp=SP - 0x30)
        self.cpu.mem_write(SP, struct.pack('<I', 123))
        self.run(0x4048BCE0, 0x4048BCE4)
        assert self.cpu.reg_read(r.UC_ARM64_REG_W9) == 123
        self.run(0x40523ED8, 0x40523EDC, x19=SCRATCH)
        assert self.cpu.reg_read(r.UC_ARM64_REG_X1) == SCRATCH + 24
        # Stop on entry to an external NFP adapter, if present.
        tile = self.sym['sq_imenu_tile0_chain']
        stock = tile == self.sym['sq_imenu_tile0_default']
        self.run(0x404CC4C8, 0x404CC4CC if stock else tile, x10=SCRATCH)
        if stock:
            assert self.cpu.reg_read(r.UC_ARM64_REG_W21) == 3
            assert self.cpu.reg_read(r.UC_ARM64_REG_W22) == 42
        self.run(0x404D3128, self.sym['sq_imenu_banner_chain'], x8=SCRATCH)
        assert self.cpu.reg_read(r.UC_ARM64_REG_W21) == 42

    def check(self):
        if 'burst-precapture' in self.enabled and 'live-photo' not in self.enabled:
            self.shutter()
        if self.enabled & {'lut-dial'} and not self.enabled & {'sq-video', 'face-priority', 'filmsim-hdf'}:
            self.keys()
        if 'lut-dial' in self.enabled:
            self.menu()
            if 'sq-video' not in self.enabled:
                self.tiles()
            icons = [self.read(self.sym['lut_dial_icon_' + name]) for name in ('lut', 'both')]
            selected_bitmaps(self.cpu, self.enabled, icons)
            if 'c64-slots' not in self.enabled:
                stock_bitmap_chains(self.cpu)
            else:
                self.run(0x4032DC80, self.sym['sq_c64_bmp_desc_chain'], w8=0x7E00, x1=SCRATCH)
                assert self.cpu.reg_read(r.UC_ARM64_REG_W8) == 0x7E00
                assert self.run(0x4032DD60, self.sym['sq_c64_bmp_ptr_chain'], w0=0x7E00) == 0x7E00


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path, nargs='+')
    for path in parser.parse_args().build:
        hooks = Hooks(path)
        hooks.check()
        print(f'{path.name}: shared hooks OK, {sorted(hooks.enabled)}')
