# SPDX-License-Identifier: GPL-3.0-only
"""Static checks for the DX-lens image-area trampolines and their table in core/pipeline/builder.py.

The stock image checks read the path in the environment variable Z8_STOCK_MAIN and skip when it is unset.
"""
from __future__ import annotations

import os
import re
import struct
import unittest
from pathlib import Path

from core.pipeline.builder import BASE, DX_FX_GATE_VA, DX_FX_HOOKS, DX_FX_PRED38_SLOT, DX_FX_PRED38_STOCK

ROOT = Path(__file__).resolve().parents[1]
ASM = ROOT / 'modules/dx-fx/src/dx_fx_hooks.S'

# (site, stock instruction word, trampoline symbol, stock target when the branch is taken, next instruction)
EXPECTED_HOOKS = (
    (0x40ED91C0, '69000035', 'dx_fx_area_skip_entry',    0x40ED91CC, 0x40ED91C4),
    (0x40ED9174, '69feff35', 'dx_fx_area_skip_hi_entry', 0x40ED9140, 0x40ED9178),
    (0x40ED8F9C, '2801080a', 'dx_fx_frame_fx_entry',     0x40ED8FA0, 0x40ED8FA0),
    (0x405E0560, 'a0000035', 'dx_fx_route_ok_entry',     0x405E0574, 0x405E0564),
    (0x4067C478, 'c0000034', 'dx_fx_route_skip_entry',   0x4067C490, 0x4067C47C),
    (0x4081C728, '00020034', 'dx_fx_ptp_a_entry',        0x4081C768, 0x4081C72C),
    (0x4081CDE4, '60010034', 'dx_fx_ptp_b_entry',        0x4081CE10, 0x4081CDE8),
    (0x4083FFD4, '20010034', 'dx_fx_ptp_c_entry',        0x4083FFF8, 0x4083FFD8),
)
PRED38_ENTRY = 'dx_fx_pred38_entry'
FRAME_FX_ENTRY = 'dx_fx_frame_fx_entry'

SITE_LINE = re.compile(r'(?m)^\s*#\s*DXFX_SITE\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s*$')
SECTION_DIRECTIVE = '.section .text.dx_fx_hooks, "ax", %progbits'
# The formal trampolines read the gate word, test one value, move one result and branch.
ALLOWED_MNEMONICS = frozenset({'ldr', 'cbz', 'cbnz', 'b', 'mov', 'and', 'ret'})
# x16 holds the gate word address, w17 the gate word. w8 is the result of the frame-size site.
# w0 is the result of the predicate function.
GATE_ONLY_WRITES = frozenset({'x16', 'w17'})
LABEL = re.compile(r'^([A-Za-z_.$][\w.$]*|\d+):\s*(.*)$')


def _read_asm() -> str:
    if not ASM.is_file():
        raise AssertionError(f'missing trampoline source: {ASM}')
    return ASM.read_text(encoding='utf-8')


def _strip_comments(text: str) -> str:
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    text = re.sub(r'(?m)//.*$', '', text)
    return re.sub(r'(?m)^\s*#.*$', '', text)


def _parse_sites(text: str) -> list[tuple[int, str, str, int, int]]:
    return [(int(m[1], 16), m[2], m[3], int(m[4], 16), int(m[5], 16)) for m in SITE_LINE.finditer(text)]


def _expected_entries() -> set[str]:
    return {sym for _, _, sym, _, _ in DX_FX_HOOKS} | {PRED38_ENTRY}


def _statements(text: str) -> list[str]:
    return [re.sub(r'\s+', ' ', line).strip() for line in text.splitlines() if line.strip()]


def _labeled_lines(text: str) -> list[tuple[str | None, str]]:
    """Return (label, instruction text) for every non-directive line of the stripped text."""
    out: list[tuple[str | None, str]] = []
    for stmt in _statements(text):
        if stmt.startswith('.'):
            continue
        m = LABEL.match(stmt)
        if m:
            out.append((m.group(1), m.group(2)))
        elif stmt:
            out.append((None, stmt))
    return out


def _instructions(text: str) -> list[tuple[str, str]]:
    """Return (enclosing entry label, instruction text) for every instruction in the stripped text."""
    out: list[tuple[str, str]] = []
    owner = ''
    for label, body in _labeled_lines(text):
        if label and not label.isdigit():
            owner = label
        if body:
            out.append((owner, body))
    return out


class DxFxHooksTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = _read_asm()
        cls.text = _strip_comments(cls.raw)

    def test_site_table_matches_asm(self):
        rows = _parse_sites(self.raw)
        self.assertEqual(len(rows), len(EXPECTED_HOOKS), 'one DXFX_SITE line per code site')
        self.assertEqual(set(rows), set(DX_FX_HOOKS))
        self.assertEqual(DX_FX_HOOKS, EXPECTED_HOOKS)
        for site, exp, sym, target, nxt in DX_FX_HOOKS:
            with self.subTest(site=hex(site)):
                self.assertRegex(exp, r'^[0-9a-f]{8}$')
                self.assertEqual(site % 4, 0)
                self.assertEqual(nxt, site + 4)
                self.assertNotIn(site, (target, nxt), 'a stock target equal to the site would loop through the trampoline')

    def test_pred38_constants(self):
        self.assertEqual(DX_FX_PRED38_SLOT, 0x42DEC560)
        self.assertEqual(DX_FX_PRED38_STOCK, 0x403A3AC4)
        self.assertEqual(DX_FX_GATE_VA, 0xA116D3488)

    def test_only_one_section(self):
        stmts = _statements(self.text)
        sections = [s for s in stmts if s.startswith(('.section', '.pushsection'))]
        self.assertEqual(sections, [SECTION_DIRECTIVE])
        self.assertEqual(stmts[-1], '.ltorg', 'the literal pool goes at the end of the section')

    def test_entry_symbols_unique_and_global(self):
        declared: list[str] = []
        for stmt in _statements(self.text):
            if stmt.startswith(('.global', '.globl')):
                declared += [name.strip() for name in stmt.split(None, 1)[1].split(',')]
        expected = _expected_entries()
        self.assertEqual(len(declared), len(set(declared)), 'duplicate .global declaration')
        self.assertEqual(set(declared), expected)
        self.assertEqual(len(declared), len(EXPECTED_HOOKS) + 1)
        labels = {label for label, _ in _labeled_lines(self.text) if label and not label.isdigit()}
        self.assertTrue(expected <= labels, f'entry symbols without a label: {sorted(expected - labels)}')

    def test_text_rules(self):
        self.assertIsNone(re.search(r'(?<![\w])w?sp(?![\w])', self.text), 'stack pointer used')
        insns = _instructions(self.text)
        self.assertEqual({owner for owner, _ in insns}, _expected_entries(), 'every entry has a body, no code outside the entries')
        mnemonics = [body.split()[0] for _, body in insns]
        for bad in ('bl', 'blr', 'cmp', 'cmn', 'adds', 'subs', 'ands', 'tst'):
            self.assertNotIn(bad, mnemonics)
        self.assertEqual(set(mnemonics) - ALLOWED_MNEMONICS, set())
        for owner, body in insns:
            with self.subTest(insn=body):
                parts = body.replace(',', ' ').split()
                mnemonic, operands = parts[0], parts[1:]
                if mnemonic == 'ldr':
                    self.assertTrue(operands == ['x16', '=dx_fx_gate_va'] or operands == ['w17', '[x16]'], body)
                elif mnemonic in ('mov', 'and'):
                    dest = operands[0]
                    allowed = set(GATE_ONLY_WRITES)
                    if owner == FRAME_FX_ENTRY:
                        allowed.add('w8')
                    if owner == PRED38_ENTRY:
                        allowed.add('w0')
                    self.assertIn(dest, allowed, 'write outside x16, x17')

    def test_gate_va_unused_by_stock(self):
        path = os.environ.get('Z8_STOCK_MAIN')
        if not path:
            self.skipTest('Z8_STOCK_MAIN is not set')
        data = Path(path).read_bytes()
        self.assertEqual(data.find(struct.pack('<Q', DX_FX_GATE_VA)), -1, 'stock image holds the 8-byte gate address')
        self.assertEqual(data.find(struct.pack('<I', DX_FX_GATE_VA & 0xFFFFFFFF)), -1, 'stock image holds the 4-byte gate address')

    def test_stock_sites_when_available(self):
        path = os.environ.get('Z8_STOCK_MAIN')
        if not path:
            self.skipTest('Z8_STOCK_MAIN is not set')
        data = Path(path).read_bytes()
        for site, exp, _sym, target, nxt in DX_FX_HOOKS:
            with self.subTest(site=hex(site)):
                word = struct.unpack_from('<I', data, site - BASE)[0]
                self.assertEqual(struct.pack('<I', word).hex(), exp)
                self.assertEqual(nxt, site + 4)
                if word >> 24 in (0x34, 0x35):  # cbz / cbnz
                    imm = (word >> 5) & 0x7FFFF
                    if imm & 0x40000:
                        imm -= 0x80000
                    self.assertEqual(site + imm * 4, target)
        self.assertEqual(struct.unpack_from('<Q', data, DX_FX_PRED38_SLOT - BASE)[0], DX_FX_PRED38_STOCK)


if __name__ == '__main__':
    unittest.main()
