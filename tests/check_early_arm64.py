#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the generated first-copy handlers in Unicorn. No card or camera access."""
import argparse
import json
from pathlib import Path
import struct

from unicorn import Uc, UC_ARCH_ARM64, UC_HOOK_CODE, UC_MODE_ARM
import unicorn.arm64_const as r


BASE = 0x40160000
DATA, SIZE = 0xA1162B000, 0x100000
MAPPER, BOOT = 0x40172B88, 0x4016E6A8
SCRATCH = 0x50000000
GATE = 0xA116D3480


def start(image):
    """Replace just the ROM mapper. Run the real bulk clear, table copy and branch back."""
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpu.mem_map(BASE, 0x2000000)
    cpu.mem_write(BASE, image[:0x2000000])
    cpu.mem_map(SCRATCH, 0x10000)
    cpu.reg_write(r.UC_ARM64_REG_SP, SCRATCH + 0x8000)
    cpu.mem_map(DATA, SIZE)
    cpu.mem_write(DATA, b'\xde' * SIZE)
    calls = []

    def mapper(u, pc, size, ctx):
        args = [u.reg_read(getattr(r, f'UC_ARM64_REG_X{n}')) for n in range(7)]
        assert args == [0xA04B58D00, DATA, SIZE, DATA, 12, 1, 0xffffffff], args
        calls.append(pc)
        u.reg_write(r.UC_ARM64_REG_X0, 0)
        u.reg_write(r.UC_ARM64_REG_PC, u.reg_read(r.UC_ARM64_REG_LR))

    cpu.hook_add(UC_HOOK_CODE, mapper, begin=MAPPER, end=MAPPER)
    cpu.emu_start(BOOT, BOOT + 4, count=1000000)
    assert calls == [MAPPER] and cpu.reg_read(r.UC_ARM64_REG_PC) == BOOT + 4
    assert cpu.reg_read(r.UC_ARM64_REG_SP) == SCRATCH + 0x8000
    assert cpu.reg_read(r.UC_ARM64_REG_X21) == 0x8E58
    return cpu


def stock_bitmap_chains(cpu):
    """Other bitmap requests return to both original lookup paths without C64."""
    for bmp in (0, 5, 0x200, 0x1335, 0x6100, 0x7F00, 0xB000):
        ptr = SCRATCH + 0x4000
        cpu.mem_write(ptr, struct.pack('<Q', 0xAA111))
        for limit in (bmp, bmp + 1, max(0, bmp - 1)):
            cpu.reg_write(r.UC_ARM64_REG_W8, bmp)
            cpu.reg_write(r.UC_ARM64_REG_W9, limit)
            end = 0x4032DC8C if bmp < limit else 0x4032DC84
            cpu.emu_start(0x4032DC7C, end, count=80)
            assert cpu.reg_read(r.UC_ARM64_REG_PC) == end, (bmp, limit)
            cpu.reg_write(r.UC_ARM64_REG_X9, ptr)
            cpu.reg_write(r.UC_ARM64_REG_W8, limit)
            cpu.reg_write(r.UC_ARM64_REG_W0, bmp)
            cpu.emu_start(0x4032DD58, 0x4032DD68, count=80)
            assert cpu.reg_read(r.UC_ARM64_REG_PC) == 0x4032DD68
            assert cpu.reg_read(r.UC_ARM64_REG_W10) == 24
            assert cpu.reg_read(r.UC_ARM64_REG_X9) == 0xAA111
            assert cpu.reg_read(r.UC_ARM64_REG_W11) == (bmp if limit > bmp else 0)


def selected_bitmaps(cpu, modules, extra=()):
    """Both entry points must return the same PNG for each compiled icon."""
    icons = list(range(0x8100, 0x810D)) if 'sq-video' in modules else []
    if 'face-priority' in modules:
        icons.append(0x810D)
    icons.extend(extra)
    end = SCRATCH + 0x1000
    for bmp in icons:
        cpu.mem_write(SCRATCH, bytes(24))
        cpu.reg_write(r.UC_ARM64_REG_W8, bmp)
        cpu.reg_write(r.UC_ARM64_REG_X1, SCRATCH)
        cpu.reg_write(r.UC_ARM64_REG_LR, end)
        cpu.emu_start(0x4032DC80, end, count=150)
        assert cpu.reg_read(r.UC_ARM64_REG_PC) == end, hex(bmp)
        kind, size, addr = struct.unpack('<H2xI8xQ', cpu.mem_read(SCRATCH, 24))
        assert kind == 0x100 and size > 8
        assert cpu.mem_read(addr, 8) == b'\x89PNG\r\n\x1a\n'
        cpu.mem_write(SCRATCH, bytes(16))
        cpu.reg_write(r.UC_ARM64_REG_W0, bmp)
        cpu.reg_write(r.UC_ARM64_REG_X1, SCRATCH)
        cpu.reg_write(r.UC_ARM64_REG_X2, SCRATCH + 8)
        cpu.emu_start(0x4032DD60, end, count=150)
        assert cpu.reg_read(r.UC_ARM64_REG_PC) == end
        assert struct.unpack('<I4xQ', cpu.mem_read(SCRATCH, 16)) == (size, addr)


def portrait(cpu):
    """Check the relocated TKHD gate, rotation metadata and playback policy."""
    for enabled in (0, 1):
        for pose in range(4):
            cpu.mem_write(GATE, struct.pack('<II', enabled, 0xDEADBEEF))
            cpu.mem_write(SCRATCH, struct.pack('<I', pose))
            cpu.reg_write(r.UC_ARM64_REG_X8, SCRATCH)
            cpu.emu_start(0x40CF3BEC, 0x40CF3BF0, count=80)
            assert cpu.reg_read(r.UC_ARM64_REG_PC) == 0x40CF3BF0
            assert cpu.reg_read(r.UC_ARM64_REG_W9) == (pose if enabled else 0)
            assert cpu.mem_read(GATE + 4, 4) == struct.pack('<I', 0x100 | pose if enabled else 0)
            cpu.reg_write(r.UC_ARM64_REG_X1, SCRATCH)
            cpu.reg_write(r.UC_ARM64_REG_LR, SCRATCH + 0x1000)
            cpu.emu_start(0x406D2A60, SCRATCH + 0x1000, count=80)
            assert cpu.reg_read(r.UC_ARM64_REG_PC) == SCRATCH + 0x1000
            assert cpu.reg_read(r.UC_ARM64_REG_W0) == 1
            assert cpu.mem_read(GATE + 4, 4) == bytes(4)
            orientation = (1, 8, 6, 1)[pose] if enabled else 1
            assert cpu.mem_read(SCRATCH + 148, 4) == struct.pack('<I', orientation)
            cpu.reg_write(r.UC_ARM64_REG_W9, 0x37)
            cpu.reg_write(r.UC_ARM64_REG_X10, 0x1234567890)
            cpu.emu_start(0x4038E404, 0x4038E408, count=80)
            assert cpu.reg_read(r.UC_ARM64_REG_PC) == 0x4038E408
            assert cpu.reg_read(r.UC_ARM64_REG_X10) == 0x1234567890
            assert cpu.reg_read(r.UC_ARM64_REG_W9) == (0x36 if enabled else 0x37)
            for movie in (0, 1):
                cpu.reg_write(r.UC_ARM64_REG_W0, movie)
                cpu.reg_write(r.UC_ARM64_REG_W19, pose)
                cpu.emu_start(0x4079F734, 0x4079F73C, count=80)
                assert cpu.reg_read(r.UC_ARM64_REG_PC) == 0x4079F73C
                assert cpu.reg_read(r.UC_ARM64_REG_W19) == (0 if movie and not enabled else pose)
                cpu.reg_write(r.UC_ARM64_REG_W1, movie)
                end = 0x4079F7C8 if movie and not enabled else 0x4079F79C
                cpu.emu_start(0x4079F798, end, count=80)
                assert cpu.reg_read(r.UC_ARM64_REG_PC) == end


def check(image, modules, baseline):
    cpu = start(image)
    ram = bytes(cpu.mem_read(DATA, SIZE))
    if 'c64-slots' in modules:
        assert ram == baseline, 'C64 initial data differs from reference build'
    else:
        assert not any(ram), 'Unexpected data after the common runtime clear'
        if 'sq-video' in modules or 'face-priority' in modules:
            stock_bitmap_chains(cpu)
    if 'portrait-video' in modules:
        portrait(cpu)
    selected_bitmaps(cpu, modules)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path, help='Previously validated MAIN with 64 slots')
    parser.add_argument('build', type=Path, nargs='+', help='Directory with main.main and zone.json')
    args = parser.parse_args()
    reference = bytes(start(args.baseline.read_bytes()).mem_read(DATA, SIZE))
    assert any(reference), 'The reference build must include C64'
    for directory in args.build:
        modules = json.loads((directory / 'zone.json').read_text())['modules']
        check((directory / 'main.main').read_bytes(), modules, reference)
        print(f'{directory.name}: startup OK, C64={"c64-slots" in modules}, '
              f'portrait={"portrait-video" in modules}, S&Q={"sq-video" in modules}')


if __name__ == '__main__':
    main()
