#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check the linked DX-lens FX trampolines and their stock sites in a built MAIN.

Usage: check_dx_fx_arm64.py <main.main> <payload.elf> [--stage1 <stage1.main>]

<elf> is the Stage 1 link that defines the dx_fx_*_entry symbols (build/<name>/stage1/payload.elf).
<main.main> is the final image of the same build, <stage1.main> the image after Stage 1 (default:
stage1.main next to the ELF). llvm-nm and llvm-readelf must be on PATH.
Exit status 0 means that every check passed.

The linker merges .text.dx_fx_hooks into the .reserve_font_a output section, so the trampoline
section has no name in the ELF. The script takes its extent from the symbols: the nine entries
are contiguous, and the 8-byte gate literal that follows the last entry ends the section.
"""
import argparse
from pathlib import Path
import re
import struct
import subprocess

from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
from capstone.arm64 import ARM64_OP_IMM

BASE = 0x40160000                       # VA of the first byte of main.main
SLOT = (0x4094B000, 0x40951000)         # reserve_font_a, the ROM bank that holds the dx-fx code
SLOT_D = (0x40B63000, 0x40B64000)       # reserve_slot_d: dx-fx must leave it as it was after Stage 1
PRED38_SLOT = 0x42DEC560                # predicate table entry (8 bytes) that points to the ninth trampoline
PROP_GET_ENTRY = 0x4101553C             # stock property lookup entry (mov w8, w0), stock in release builds
PROP_GET_STOCK = bytes.fromhex('e803002a')
GATE_VA = 0xA116D3488                   # the only literal of the trampoline section
PRED38 = 'dx_fx_pred38_entry'
# (stock code site, trampoline entry). The site must hold a b to the entry.
SITES = (
    (0x40ED91C0, 'dx_fx_area_skip_entry'),
    (0x40ED9174, 'dx_fx_area_skip_hi_entry'),
    (0x40ED8F9C, 'dx_fx_frame_fx_entry'),
    (0x405E0560, 'dx_fx_route_ok_entry'),
    (0x4067C478, 'dx_fx_route_skip_entry'),
    (0x4081C728, 'dx_fx_ptp_a_entry'),
    (0x4081CDE4, 'dx_fx_ptp_b_entry'),
    (0x4083FFD4, 'dx_fx_ptp_c_entry'),
)
# Registers a trampoline may write. A write to wN is a write to xN.
COMMON_WRITES = {'x16', 'x17'}
EXTRA_WRITES = {'dx_fx_frame_fx_entry': {'x8'}, PRED38: {'x0'}}
FLAG_MNEMONICS = {'adds', 'subs', 'ands', 'bics', 'cmp', 'cmn', 'tst', 'ccmp', 'ccmn'}
CALL_MNEMONICS = {'bl', 'blr', 'br'}
SP_OPERAND = re.compile(r'\bw?sp\b')
SECTION_ROW = re.compile(r'\[\s*\d+\]\s+(\S+)\s+([A-Z]+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)')


def llvm(*args):
    return subprocess.check_output(args, text=True)


def read_symbols(elf):
    """Return every defined symbol of the ELF as name -> [(address, kind)]."""
    symbols = {}
    for line in llvm('llvm-nm', '--defined-only', str(elf)).splitlines():
        fields = line.split()
        if len(fields) == 3:
            symbols.setdefault(fields[2], []).append((int(fields[0], 16), fields[1]))
    return symbols


def read_sections(elf):
    """Return (name, type, address, file offset, size) of each section of the ELF."""
    rows = []
    for line in llvm('llvm-readelf', '-S', '-W', str(elf)).splitlines():
        m = SECTION_ROW.match(line.strip())
        if m:
            rows.append((m[1], m[2], int(m[3], 16), int(m[4], 16), int(m[5], 16)))
    return rows


def violations(md, address, code, allowed):
    """Disassemble one trampoline and return one reason per instruction that breaks a rule."""
    found = []
    count = 0
    for insn in md.disasm(code, address):
        count += 1
        text = f'{insn.mnemonic} {insn.op_str}'
        written = {md.reg_name(reg) for reg in insn.regs_access()[1]}
        if insn.mnemonic in FLAG_MNEMONICS or 'nzcv' in written:
            found.append(f'sets the flags ({text})')
        elif insn.mnemonic in CALL_MNEMONICS:
            found.append(f'is a call or an indirect jump ({text})')
        elif SP_OPERAND.search(insn.op_str):
            found.append(f'uses sp ({text})')
        elif {'x' + reg[1:] if reg[0] == 'w' else reg for reg in written} - allowed - {'nzcv'}:
            found.append(f'writes a register outside {sorted(allowed)} ({text})')
    if count * 4 != len(code):
        found.append(f'{len(code) - count * 4} bytes do not decode as instructions')
    return found


def where(address):
    return f'{address:#x}' if address is not None else 'no entry'


def check(main_path, elf_path, stage1_path):
    main = main_path.read_bytes()
    elf = elf_path.read_bytes()
    md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
    md.detail = True
    symbols = read_symbols(elf_path)
    sections = read_sections(elf_path)
    failures = checks = 0

    def report(ok, text):
        nonlocal failures, checks
        checks += 1
        failures += not ok
        print(('OK   ' if ok else 'FAIL ') + text)

    # Every entry: one definition, code in .reserve_font_a, no two entries at one address.
    entries = {}
    for name in [n for _, n in SITES] + [PRED38]:
        found = symbols.get(name, [])
        if len(found) != 1:
            report(False, f'{name}: {len(found)} definitions in the ELF, expected one')
            continue
        address, kind = found[0]
        section = next((s[0] for s in sections if s[1] == 'PROGBITS' and s[2] <= address < s[2] + s[4]), None)
        other = next((n for n, a in entries.items() if a == address), None)
        if kind not in 'Tt':
            report(False, f'{name}: {address:#x} is a {kind} symbol in {section}, not code')
        elif section != '.reserve_font_a':
            report(False, f'{name}: {address:#x} lies in {section or "no section"}, not in .reserve_font_a')
        elif not SLOT[0] <= address < SLOT[1]:
            report(False, f'{name}: {address:#x} is in .reserve_font_a but outside '
                           f'{SLOT[0]:#x}..{SLOT[1]:#x}')
        elif other:
            report(False, f'{name}: {address:#x} collides with {other}')
        else:
            entries[name] = address

    bank = next((s for s in sections if s[0] == '.reserve_font_a'), None)
    if bank is None or not entries:
        report(False, 'no .reserve_font_a section or no trampoline entry to disassemble')
    else:
        _, _, bank_addr, bank_off, bank_size = bank
        end_of_bank = bank_addr + bank_size

        def linked(address, count):
            return elf[bank_off + address - bank_addr:bank_off + address - bank_addr + count]

        # A trampoline ends at the next symbol of the bank. The 8-byte gate literal ends the last one.
        marks = sorted({a for hits in symbols.values() for a, kind in hits
                        if kind != 'A' and bank_addr <= a < end_of_bank})
        order = sorted(entries, key=entries.get)
        literal = None
        for index, name in enumerate(order):
            address = entries[name]
            following = order[index + 1] if index + 1 < len(order) else None
            code = linked(address, next((m for m in marks if m > address), end_of_bank) - address)
            offset = code.find(struct.pack('<Q', GATE_VA))
            while offset > 0 and offset % 4:
                offset = code.find(struct.pack('<Q', GATE_VA), offset + 1)
            if offset > 0:
                code, literal = code[:offset], address + offset
            problems = violations(md, address, code, COMMON_WRITES | EXTRA_WRITES.get(name, set()))
            # No gap and no other symbol between two trampolines: every byte of the section is checked.
            wanted = entries[following] if following else literal
            if address + len(code) != wanted:
                problems.append(f'ends at {address + len(code):#x}, not at {following or "the gate literal"}')
            report(not problems,
                   f'{name} {address:#x} {len(code)} bytes' + (': ' + '; '.join(problems) if problems else ''))

        if literal is None:
            report(False, f'the {GATE_VA:#x} gate literal is not in the trampolines')
        else:
            start, stop = min(entries.values()), literal + 8
            report(linked(start, stop - start) == main[start - BASE:stop - BASE],
                   f'trampoline section {start:#x}..{stop:#x} ({stop - start} bytes) equal in the ELF and main.main')

    # The eight stock sites must be a b to their entry.
    for site, name in SITES:
        target, text = None, main[site - BASE:site - BASE + 4].hex()
        for insn in md.disasm(main[site - BASE:site - BASE + 4], site):
            text = f'{insn.mnemonic} {insn.op_str}'
            if insn.mnemonic == 'b' and insn.operands[0].type == ARM64_OP_IMM:
                target = insn.operands[0].imm
        report(target is not None and target == entries.get(name),
               f'site {site:#x}: {text}, expected b to {name} ({where(entries.get(name))})')

    pointer = struct.unpack_from('<Q', main, PRED38_SLOT - BASE)[0]
    report(pointer == entries.get(PRED38), f'predicate slot {PRED38_SLOT:#x} = {pointer:#x},'
                                            f' expected {PRED38} ({where(entries.get(PRED38))})')
    word = main[PROP_GET_ENTRY - BASE:PROP_GET_ENTRY - BASE + 4]
    report(word == PROP_GET_STOCK, f'property lookup entry {PROP_GET_ENTRY:#x} = {word.hex()},'
                                   f' expected {PROP_GET_STOCK.hex()}')

    # dx-fx used to sit in reserve_slot_d. The slot must still hold what Stage 1 put there.
    if not stage1_path.is_file():
        report(False, f'Stage 1 image not found: {stage1_path}')
    else:
        stage1 = stage1_path.read_bytes()
        lo, hi = SLOT_D[0] - BASE, SLOT_D[1] - BASE
        report(main[lo:hi] == stage1[lo:hi],
               f'reserve_slot_d {SLOT_D[0]:#x}..{SLOT_D[1]:#x} in main.main equals the Stage 1 image')

    print(f'{"PASS" if not failures else "FAIL"}: {checks - failures} of {checks} checks passed'
          f' ({len(SITES)} stock sites, {len(SITES) + 1} trampolines, predicate slot,'
          ' property lookup entry, trampoline section, reserve_slot_d)')
    return 1 if failures else 0


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('main', type=Path, help='built main.main')
    parser.add_argument('elf', type=Path, help='Stage 1 link that defines the dx_fx_*_entry symbols')
    parser.add_argument('--stage1', type=Path, help='image after Stage 1 (default: stage1.main next to the ELF)')
    args = parser.parse_args()
    raise SystemExit(check(args.main, args.elf, args.stage1 or args.elf.parent / 'stage1.main'))
