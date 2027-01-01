#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build test_bird_af_host.c for the camera's processor and run it."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
FLAGS = ('--target=aarch64-none-elf', '-mcpu=cortex-a53', '-std=gnu17', '-Oz', '-mgeneral-regs-only', '-mabi=aapcs-soft', '-fomit-frame-pointer', '-g', '-ffreestanding', '-fno-builtin', '-fno-pic',
         '-mstrict-align', '-mno-outline-atomics', '-ffp-contract=off', '-fno-math-errno', '-fno-stack-protector', '-Wall', '-Wextra', '-Werror',
         '-Wno-unused-function', '-nostdlib', '-static', '-fuse-ld=lld', '-Wl,-Ttext=0x10000000,-e,starts_here')


def build(clang, elf):
    includes = [f'-I{ROOT/i}' for i in ('core/include', 'modules/bird-af', 'modules/ai-af/include', 'modules/face-priority/include')]
    subprocess.check_call([clang, *FLAGS, *includes, str(ROOT/'tests/test_bird_af_host.c'),
                           str(ROOT/'modules/bird-af/bird_soft.c'), '-o', str(elf)])


def run(elf):
    from unicorn import Uc, UcError, UC_ARCH_ARM64, UC_MODE_ARM
    from unicorn.arm64_const import UC_ARM64_REG_CPACR_EL1, UC_ARM64_REG_PC, UC_ARM64_REG_SP

    data = elf.read_bytes()
    cpu, mapped = Uc(UC_ARCH_ARM64, UC_MODE_ARM), set()
    entry, headers, sections = struct.unpack_from('<QQQ', data, 24)
    size, count = struct.unpack_from('<HH', data, 54)
    for i in range(count):
        kind, _, offset, at, _, there, room = struct.unpack_from('<IIQQQQQ', data, headers + i * size)
        if kind != 1:
            continue
        for page in range(at & ~4095, at + room, 4096):
            if page not in mapped:
                cpu.mem_map(page, 4096)
                mapped.add(page)
        cpu.mem_write(at, data[offset:offset + there])
    size, count, names = struct.unpack_from('<HHH', data, 58)
    table = [struct.unpack_from('<IIQQQQIIQQ', data, sections + i * size) for i in range(count)]
    symbols = next(s for s in table if s[1] == 2)
    strings = table[symbols[6]][4]
    failed = next(at for name, _, _, _, at, _ in struct.iter_unpack('<IBBHQQ', data[symbols[4]:symbols[4] + symbols[5]])
                  if data[strings + name:].startswith(b'failed\0'))
    stack = 0x20000000
    cpu.mem_map(stack, 0x100000)
    cpu.reg_write(UC_ARM64_REG_CPACR_EL1, 0)
    cpu.reg_write(UC_ARM64_REG_SP, stack + 0x100000)
    try:
        cpu.emu_start(entry, 0)
    except UcError as error:
        line, = struct.unpack('<i', cpu.mem_read(failed, 4))
        if line == -1:
            return
        raise SystemExit(f'test_bird_af_host.c:{line} failed' if line else f'{error} at {cpu.reg_read(UC_ARM64_REG_PC):#x}')
    raise SystemExit('test_bird_af_host.c did not end')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', default='clang')
    parser.add_argument('--build', type=Path, help='build this file and do not run it')
    parser.add_argument('--run', type=Path, help='run this file as it was built')
    args = parser.parse_args()
    if args.run:
        run(args.run)
    elif args.build:
        build(args.clang, args.build)
        print(f'bird-af: built {args.build} (tests not run)')
        raise SystemExit(0)
    else:
        with tempfile.TemporaryDirectory() as folder:
            build(args.clang, Path(folder)/'test_bird_af_host.elf')
            run(Path(folder)/'test_bird_af_host.elf')
    print('bird-af: all tests pass')
