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
from core.pipeline.builder import _verify_dx_fx_layout, required_paths_for_plan
from core.pipeline.registry import REPO_ROOT, build_plan, load_registry

ROOT = Path(__file__).resolve().parents[1]
ASM = ROOT / 'modules/dx-fx/src/dx_fx_hooks.S'
HEADER = ROOT / 'core/include/z8_nf_shared.h'
# The stock property lookup entry (mov w8, w0) stays stock unless the DX lens simulation is linked.
PROP_GET_ENTRY = 0x4101553C
PROP_GET_STOCK = bytes.fromhex('e803002a')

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
# The USB sites skip the stock USB block when the switch is on, so their on path goes to the next instruction.
# Every other branch site goes to the taken target.
ON_NEXT_PREFIX = 'dx_fx_ptp_'

SITE_LINE = re.compile(r'(?m)^\s*#\s*DXFX_SITE\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s*$')
SECTION_DIRECTIVE = '.section .text.dx_fx_hooks, "ax", %progbits'
# The formal trampolines read the gate word, test one value, move one result and branch.
ALLOWED_MNEMONICS = frozenset({'ldr', 'cbz', 'cbnz', 'b', 'mov', 'and', 'ret'})
# x16 holds the gate word address, w17 the gate word. w8 is the result of the frame-size site.
# w0 is the result of the predicate function.
GATE_ONLY_WRITES = frozenset({'x16', 'w17'})
GATE_LOAD = [['ldr', 'x16', '=dx_fx_gate_va'], ['ldr', 'w17', '[x16]']]
PRED38_BODY = GATE_LOAD + [['cbz', 'w17', '@5'], ['mov', 'w0', 'wzr'], ['ret'], ['b', 'dx_fx_pred38_stock']]
LABEL = re.compile(r'^([A-Za-z_.$][\w.$]*|\d+):\s*(.*)$')
LOCAL_REF = re.compile(r'^(\d+)([fb])$')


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


def _word(exp: str) -> int:
    """Return the instruction word from its eight hex digits, in image byte order (little-endian)."""
    return int.from_bytes(bytes.fromhex(exp), 'little')


def _statements(text: str) -> list[str]:
    return [re.sub(r'\s+', ' ', line).strip() for line in text.splitlines() if line.strip()]


def _global_symbols(text: str) -> list[str]:
    declared: list[str] = []
    for stmt in _statements(text):
        if stmt.startswith(('.global', '.globl')):
            declared += [name.strip() for name in stmt.split(None, 1)[1].split(',')]
    return declared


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
    globals_ = set(_global_symbols(text))
    out: list[tuple[str, str]] = []
    owner = ''
    for label, body in _labeled_lines(text):
        if label and label in globals_:
            owner = label
        if body:
            out.append((owner, body))
    return out


def _expected_entries() -> set[str]:
    return {sym for _, _, sym, _, _ in DX_FX_HOOKS} | {PRED38_ENTRY}


def _parse_entries(text: str) -> dict[str, list[list[str]]]:
    """Return the token list of each instruction for every .global entry.

    A reference to a local label (1f, 2b or a name) becomes '@n'. n is the index of the instruction
    that follows the label definition. A local label is any label that is not declared .global.
    """
    globals_ = set(_global_symbols(text))
    entries: dict[str, list[list[str]]] = {}
    defs: dict[str, dict[str, list[int]]] = {}
    pending: list[str] = []
    owner = ''
    for label, body in _labeled_lines(text):
        if label is not None:
            if label in globals_:
                owner = label
                pending = []
            else:
                pending.append(label)
        if body:
            insns = entries.setdefault(owner, [])
            for name in pending:
                defs.setdefault(owner, {}).setdefault(name, []).append(len(insns))
            pending = []
            insns.append(body.replace(',', ' ').split())
    for owner, insns in entries.items():
        labels = defs.get(owner, {})
        for index, tokens in enumerate(insns):
            for k, tok in enumerate(tokens[1:], 1):
                m = LOCAL_REF.match(tok)
                target: int | None
                if m:
                    positions = labels.get(m.group(1), [])
                    if m.group(2) == 'f':
                        target = next((p for p in positions if p > index), None)
                    else:
                        target = next((p for p in reversed(positions) if p < index), None)
                elif tok in labels and len(labels[tok]) == 1:
                    target = labels[tok][0]
                else:
                    continue
                if target is None:
                    raise AssertionError(f'{owner or "<top level>"}: unresolved local label {tok!r}')
                tokens[k] = f'@{target}'
    return entries


def _expected_body(word: int, stem: str) -> list[list[str]]:
    """Derive the instruction sequence of a code-site trampoline from its stock instruction word.

    The first three instructions read the gate word and go to the off path at index 4 when the gate
    word is 0. The off path replays the stock instruction. cbz and cbnz reach only +/-1 MB, so the
    replayed branch goes to a local label at index 6 and a b follows to the stock target.
    """
    opcode = word >> 24
    if opcode in (0x34, 0x35):  # cbz / cbnz wt, label
        mnemonic = 'cbnz' if opcode == 0x35 else 'cbz'
        reg = f'w{word & 31}'
        on = 'next' if stem.startswith(ON_NEXT_PREFIX) else 'target'
        return GATE_LOAD + [
            ['cbz', 'w17', '@4'],
            ['b', f'{stem}_{on}'],
            [mnemonic, reg, '@6'],
            ['b', f'{stem}_next'],
            ['b', f'{stem}_target'],
        ]
    if word & 0xFFE0FC00 == 0x0A000000:  # and wd, wn, wm with imm6 = 0 and LSL
        rd, rn, rm = (f'w{(word >> shift) & 31}' for shift in (0, 5, 16))
        return GATE_LOAD + [
            ['cbz', 'w17', '@5'],
            ['mov', rd, 'wzr'],
            ['b', f'{stem}_next'],
            ['and', rd, rn, rm],
            ['b', f'{stem}_next'],
        ]
    raise AssertionError(f'unexpected stock instruction word {word:#010x}')


class DxFxHooksTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = _read_asm()
        cls.text = _strip_comments(cls.raw)
        stock = os.environ.get('Z8_STOCK_MAIN')
        cls.stock = Path(stock).read_bytes() if stock else None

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
        declared = _global_symbols(self.text)
        expected = _expected_entries()
        self.assertEqual(len(declared), len(set(declared)), 'duplicate .global declaration')
        self.assertEqual(set(declared), expected)
        self.assertEqual(len(declared), len(EXPECTED_HOOKS) + 1)
        labels = {label for label, _ in _labeled_lines(self.text) if label}
        self.assertTrue(expected <= labels, f'entry symbols without a label: {sorted(expected - labels)}')

    def test_text_rules(self):
        self.assertIsNone(re.search(r'(?<![\w])w?sp(?![\w])', self.text), 'stack pointer used')
        insns = _instructions(self.text)
        self.assertEqual({owner for owner, _ in insns}, _expected_entries(), 'every entry has a body, no code outside the entries')
        mnemonics = [body.split()[0] for _, body in insns]
        for bad in ('bl', 'blr', 'cmp', 'cmn', 'adds', 'subs', 'ands', 'tst'):
            self.assertNotIn(bad, mnemonics)
        self.assertEqual(set(mnemonics) - ALLOWED_MNEMONICS, set())
        self.assertEqual({owner for owner, body in insns if body.split()[0] == 'and'}, {FRAME_FX_ENTRY}, 'and outside the frame-size trampoline')
        self.assertEqual({owner for owner, body in insns if body.split()[0] == 'ret'}, {PRED38_ENTRY}, 'ret outside the predicate trampoline')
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

    def test_stub_control_flow(self):
        entries = _parse_entries(self.text)
        self.assertEqual(set(entries), _expected_entries(), 'one code body per entry, no code outside the entries')
        for site, exp, sym, _target, _next in _parse_sites(self.raw):
            with self.subTest(site=hex(site)):
                self.assertEqual(entries[sym], _expected_body(_word(exp), sym.removesuffix('_entry')))
        self.assertEqual(entries[PRED38_ENTRY], PRED38_BODY)

    def test_gate_va_unused_by_stock(self):
        if self.stock is None:
            self.skipTest('Z8_STOCK_MAIN is not set')
        self.assertEqual(self.stock.find(struct.pack('<Q', DX_FX_GATE_VA)), -1, 'stock image holds the 8-byte gate address')
        self.assertEqual(self.stock.find(struct.pack('<I', DX_FX_GATE_VA & 0xFFFFFFFF)), -1, 'stock image holds the 4-byte gate address')

    def test_stock_sites_when_available(self):
        if self.stock is None:
            self.skipTest('Z8_STOCK_MAIN is not set')
        for site, exp, _sym, target, nxt in DX_FX_HOOKS:
            with self.subTest(site=hex(site)):
                word = struct.unpack_from('<I', self.stock, site - BASE)[0]
                self.assertEqual(struct.pack('<I', word).hex(), exp)
                self.assertEqual(nxt, site + 4)
                if word >> 24 in (0x34, 0x35):  # cbz / cbnz
                    imm = (word >> 5) & 0x7FFFF
                    if imm & 0x40000:
                        imm -= 0x80000
                    self.assertEqual(site + imm * 4, target)
        self.assertEqual(struct.unpack_from('<Q', self.stock, DX_FX_PRED38_SLOT - BASE)[0], DX_FX_PRED38_STOCK)

    def test_dx_fx_in_all_profiles(self):
        for profile in load_registry()['profiles']:
            with self.subTest(profile=profile):
                self.assertIn('dx-fx', build_plan(profile=profile)['enabled_modules'])

    def test_required_paths_include_asm(self):
        self.assertIn(REPO_ROOT / 'modules/dx-fx/src/dx_fx_hooks.S', required_paths_for_plan(build_plan(profile='full')))

    def test_gate_va_matches_header(self):
        header = HEADER.read_text(encoding='utf-8')
        m = re.search(r'#define\s+Z8_NF_DXFX_GATE_VA\s+UINT64_C\(0x([0-9A-Fa-f]+)\)', header)
        self.assertIsNotNone(m, 'Z8_NF_DXFX_GATE_VA is not defined in z8_nf_shared.h')
        self.assertEqual(int(m[1], 16), DX_FX_GATE_VA)

    def test_verify_rejects_tampering(self):
        # Synthetic image pair from BASE to the end of the predicate slot, with the stock content at every
        # checked site.
        s1 = bytearray(DX_FX_PRED38_SLOT + 8 - BASE)
        for site, exp, _sym, _target, _nxt in DX_FX_HOOKS:
            s1[site - BASE:site - BASE + 4] = bytes.fromhex(exp)
        slot = DX_FX_PRED38_SLOT - BASE
        s1[slot:slot + 8] = struct.pack('<Q', DX_FX_PRED38_STOCK)
        s1[PROP_GET_ENTRY - BASE:PROP_GET_ENTRY - BASE + 4] = PROP_GET_STOCK
        _verify_dx_fx_layout(s1, s1)
        final = bytearray(s1)
        final[0x100] ^= 0xFF  # a byte outside the checked sites is free to change
        _verify_dx_fx_layout(s1, final)
        for site, _exp, sym, _target, _nxt in DX_FX_HOOKS:
            for i in range(4):
                with self.subTest(site=hex(site), byte=i):
                    final[site - BASE + i] ^= 1
                    with self.assertRaisesRegex(ValueError, sym):
                        _verify_dx_fx_layout(s1, final)
                    final[site - BASE + i] ^= 1
        for i in range(8):
            with self.subTest(slot=hex(DX_FX_PRED38_SLOT), byte=i):
                final[slot + i] ^= 1
                with self.assertRaisesRegex(ValueError, 'dx_fx_pred38'):
                    _verify_dx_fx_layout(s1, final)
                final[slot + i] ^= 1
        for i in range(4):
            with self.subTest(site=hex(PROP_GET_ENTRY), byte=i):
                final[PROP_GET_ENTRY - BASE + i] ^= 1
                with self.assertRaisesRegex(ValueError, 'property lookup entry 0x4101553c'):
                    _verify_dx_fx_layout(s1, final)
                final[PROP_GET_ENTRY - BASE + i] ^= 1
        _verify_dx_fx_layout(s1, bytes(final))


if __name__ == '__main__':
    unittest.main()
