#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Static checks for the optional compat/spaf external adapter."""
from __future__ import annotations

import hashlib
import json
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from compat.spaf import relocate_spaf as spaf_mod
from core.pipeline.registry import build_plan, collect_banks, load_registry

ROOT = Path(__file__).resolve().parents[1]
SPAF = ROOT / 'compat' / 'spaf'


class SpafAdapterTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.reg = load_registry()

    def test_adapter_files_present(self):
        self.assertTrue((SPAF / 'relocate_spaf.py').is_file())
        self.assertTrue((SPAF / 'README.md').is_file())
        self.assertTrue((SPAF / 'NOTICE.md').is_file())
        for forbidden in ('overlay.json', 'apply_spaf.py', 'core_lite.bin', 'arena_v35.bin'):
            self.assertFalse((SPAF / forbidden).exists(), f'unexpected checked-in artifact: {forbidden}')

    def test_registry_bank_and_plan(self):
        spaf = self.reg['compat_adapters']['spaf']
        self.assertEqual(spaf['upstream_tag'], 'v36-lite')
        self.assertEqual(spaf['upstream_license'], 'GPL-3.0-only')
        self.assertFalse(spaf['default_enabled'])
        banks = spaf['relocated_banks']
        self.assertEqual(len(banks), 1)
        self.assertEqual((banks[0]['lo'], banks[0]['hi']), ('0x40948000', '0x4094B000'))

        # Coexists cleanly with full profile (including explicit usb-diag + bird-af + lut-3d + NFP)!
        plan = build_plan(profile='full', enable=['usb-diag'], with_nfp=True, with_spaf=True)
        self.assertTrue(plan['compat_spaf_enabled'])
        self.assertTrue(plan['usb_diag_enabled'])
        names = {b['name'] for b in plan['banks']}
        self.assertIn('spaf_core', names)
        self.assertIn('bird-af', plan['enabled_modules'])
        self.assertIn('lut-3d', plan['enabled_modules'])

        plain = build_plan(profile='full')
        self.assertFalse(plain['compat_spaf_enabled'])
        self.assertNotIn('spaf_core', {b['name'] for b in plain['banks']})

    def test_bank_disjoint_from_all_banks(self):
        mods = list(self.reg['modules'])
        spans = collect_banks(self.reg, mods, include_nfp=True, include_spaf=True)
        spaf = [s for s in spans if s.owner == 'compat:spaf']
        self.assertEqual(len(spaf), 1)
        s = spaf[0]
        self.assertEqual((s.lo, s.hi), (0x40948000, 0x4094B000))
        for other in spans:
            if other is s:
                continue
            self.assertFalse(other.lo < s.hi and s.lo < other.hi,
                             f'spaf bank overlaps {other.owner}/{other.name}')

    def test_retired_window_not_reused(self):
        src = (SPAF / 'relocate_spaf.py').read_text(encoding='utf-8')
        self.assertNotIn('0x40A06000', src)
        self.assertNotIn('0x40A10000', src)
        self.assertIn('0x40948000', src)
        self.assertIn('0x4094B000', src)

    def test_adapters_use_only_the_registered_bank(self):
        for diag in (False, True):
            for nfp in (False, True):
                plan = build_plan(enable=['usb-diag'] if diag else [], with_nfp=nfp,
                                  with_spaf=True, with_wav=True)
                bank, = [b for b in plan['banks'] if b['owner'] == 'compat:spaf']
                self.assertEqual(bank['name'], 'spaf_core')
                self.assertEqual((int(bank['lo'], 16), int(bank['hi'], 16)),
                                 (spaf_mod.BANK_LO, spaf_mod.BANK_HI))
                self.assertEqual(plan['usb_diag_enabled'], diag)
                self.assertTrue(plan['compat_wav_enabled'])

    def test_relocate_negative_adr_and_adrp(self):
        old = spaf_mod.ARENA_OLD_VA
        # ADR x0, #-4; ADRP x1, #-4096. Both targets lie before the unit.
        raw = struct.pack('<2I', 0x10FFFFE0, 0xF0FFFFE1)
        result = spaf_mod._relocate_unit(raw, old, old + 0x1000, [(old, old + 8, old + 0x1000)])
        self.assertEqual(struct.unpack('<2I', result), (0x10FF7FE0, 0xD0FFFFE1))

    def test_dynamic_hooks(self):
        src = (SPAF / 'relocate_spaf.py').read_text(encoding='utf-8')
        self.assertIn('text_chain_target', src)
        self.assertIn('_detect_nfp_q3', src)
        self.assertIn('SAFE_CTRL_VA', src)
        self.assertIn('0x0FAD', src)

    def test_s1_gate_tail_call_and_ip0_ip1_only(self):
        blob = spaf_mod._s1_gate()
        words = list(struct.unpack(f'<{len(blob) // 4}I', blob))
        # Must never emit broken mov x16/x30, xzr or ret
        self.assertNotIn(0xAA1F03F0, words)
        self.assertNotIn(0xAA1F03FE, words)
        self.assertNotIn(0xD65F03C0, words)
        # Must not clobber w15/x15 in _safe_test (IP0/IP1 x16/x17 only)
        for w in words:
            if (w & 0x7F800000) in (0x52800000, 0x72800000):  # MOVZ / MOVK
                self.assertIn(w & 0x1F, (16, 17))
        # Active branch -> ARENA_VA; bypass tail-call -> S1_ORIGINAL_VA
        active_idx = len(words) - 2
        bypass_idx = len(words) - 1
        self.assertEqual(
            spaf_mod._branch_target(words[active_idx], spaf_mod.GATE_S1 + active_idx * 4),
            spaf_mod.ARENA_VA,
        )
        self.assertEqual(words[bypass_idx] >> 26, 0x05)  # unconditional B (not BL)
        self.assertEqual(
            spaf_mod._branch_target(words[bypass_idx], spaf_mod.GATE_S1 + bypass_idx * 4),
            spaf_mod.S1_ORIGINAL_VA,
        )
        # Verify cbnz and b.ne both target bypass_idx
        cbnz_idxs = [i for i, w in enumerate(words) if (w & 0xFF00001F) == 0x35000011]
        bne_idxs = [i for i, w in enumerate(words) if (w & 0xFF00001F) == 0x54000001]
        self.assertEqual(len(cbnz_idxs), 1)
        self.assertEqual(len(bne_idxs), 1)
        for idx in (cbnz_idxs[0], bne_idxs[0]):
            imm19 = (words[idx] >> 5) & 0x7FFFF
            self.assertEqual(idx + imm19, bypass_idx)

    def test_relocate_unit_preserves_external_branch_target(self):
        # Regression: an arena branch back to stock code (S2 -> 0x403852C8)
        # must keep its absolute target after the unit moves to the new bank.
        old_va, new_va = 0x401E4000, spaf_mod.ARENA_VA
        arena = bytearray(7600)
        struct.pack_into('<I', arena, 0,
                         spaf_mod._encode_b(old_va, 0x403852C8))
        struct.pack_into('<I', arena, 0x100,
                         spaf_mod._encode_b(old_va + 0x100, old_va + 0x40))
        mappings = [
            (0x401A0000, 0x401A0610, spaf_mod.CORE_VA),
            (old_va, old_va + 7600, new_va),
        ]
        out = spaf_mod._relocate_unit(bytes(arena), old_va, new_va, mappings)
        self.assertEqual(
            spaf_mod._branch_target(struct.unpack_from('<I', out, 0)[0], new_va),
            0x403852C8,
        )
        self.assertEqual(
            spaf_mod._branch_target(struct.unpack_from('<I', out, 0x100)[0], new_va + 0x100),
            new_va + 0x40,
        )

    def test_lang35_ptr_conditional_apply(self):
        off = spaf_mod.LANG35_PTR_VA - spaf_mod.BASE
        stock_ptr = struct.pack('<Q', 0x43279498)
        lang0_ptr = struct.pack('<Q', 0x4320E10C)

        registry = load_registry()
        with tempfile.TemporaryDirectory() as td, patch.object(spaf_mod, 'load_registry', return_value=registry):
            data_dir = Path(td) / 'data'
            data_dir.mkdir()
            (data_dir / 'af0447-spans-lite.json').write_text(json.dumps({
                'schema': 'z8-af0447-spans-lite/v1', 'count': 1, 'spans': [{
                    'va': hex(spaf_mod.LANG35_PTR_VA),
                    'file_offset': hex(off),
                    'bytes': lang0_ptr.hex(),
                }]
            }), encoding='utf-8')
            (data_dir / 'core_lite.bin').write_bytes(b'\x00' * 1552)
            (data_dir / 'arena_v35.bin').write_bytes(b'\x00' * 7600)

            stock = bytearray(spaf_mod.MAIN_BYTES)
            stock[off:off + 8] = stock_ptr
            # This fixture omits the real v36-lite spans. Supply the mask
            # preimages explicitly so the adapter checks them on both paths.
            for va, data in spaf_mod._mask_context().items():
                stock[va - spaf_mod.BASE:va - spaf_mod.BASE + len(data)] = data
            for va, (data, _) in spaf_mod._mask_code().items():
                stock[va - spaf_mod.BASE:va - spaf_mod.BASE + len(data)] = data
            struct.pack_into('<I', stock, spaf_mod.S1_SITE_VA - spaf_mod.BASE,
                             spaf_mod._encode_b(spaf_mod.S1_SITE_VA, spaf_mod.S1_ORIGINAL_VA, link=True))
            struct.pack_into('<I', stock, spaf_mod.S2_SITE_VA - spaf_mod.BASE, spaf_mod.S2_ORIGINAL_CMP)
            (data_dir / 'patches-lite.json').write_text(json.dumps({
                'schema': 'z8-af0447-v36lite-patches/v1', 'stock_sha256': hashlib.sha256(stock).hexdigest(),
                'patches': []}), encoding='utf-8')
            registry['compat_adapters']['spaf']['input_sha256'] = {
                p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in data_dir.iterdir()}

            # Pure build (cur == old): span MUST be applied (redirect lang 35 -> lang 0)
            pure_img = bytearray(stock)
            struct.pack_into('<I', pure_img, spaf_mod.TEXT_HOOK_VA - spaf_mod.BASE,
                             spaf_mod._encode_b(spaf_mod.TEXT_HOOK_VA, 0x401EE060))
            rec_pure = spaf_mod.apply_spaf(pure_img, bytes(stock), Path(td))
            self.assertEqual(rec_pure['mask_defaults'], {
                'photo': 0x5F0, 'video': 0x6F0, 'explicit_empty': 0x80000000, 'write_on_read': False})
            for va in (*spaf_mod._mask_code(), *spaf_mod._mask_context()):
                pos = va - spaf_mod.BASE
                pure_img[pos] ^= 4
                with self.subTest(va=hex(va)), self.assertRaisesRegex(ValueError, 'SPAF mask output'):
                    spaf_mod.verify_hooks(pure_img, rec_pure)
                pure_img[pos] ^= 4
            self.assertEqual(rec_pure['spans_applied'], 1)
            def target(at):
                word, = struct.unpack_from('<I', pure_img, at - spaf_mod.BASE)
                return spaf_mod._branch_target(word, at)
            self.assertEqual(target(spaf_mod.TEXT_HOOK_VA), spaf_mod.GATE_TEXT)
            self.assertEqual(target(spaf_mod.S1_SITE_VA), spaf_mod.GATE_S1)
            self.assertEqual(target(spaf_mod.S2_SITE_VA), spaf_mod.GATE_S2)
            self.assertEqual(target(spaf_mod.CORE_VA + spaf_mod.SPAF_TEXT_MISS_OFF),
                             spaf_mod.CHAIN_SHIM)
            continuation = int(rec_pure['text_chain_target'], 16)
            self.assertEqual(continuation, 0x401EE060)
            shim = spaf_mod._chain_shim(continuation)
            self.assertEqual(target(spaf_mod.CHAIN_SHIM + len(shim) - 4), continuation)
            text = spaf_mod._text_gate(spaf_mod.CORE_VA + spaf_mod.SPAF_TEXT_OFF, continuation)
            self.assertEqual(target(spaf_mod.GATE_TEXT + len(text) - 4), continuation)
            self.assertEqual(target(spaf_mod.GATE_S2 + len(spaf_mod._s2_gate()) - 12),
                             spaf_mod.ARENA_VA + 0x1D50)
            self.assertEqual(bytes(pure_img[off:off + 8]), lang0_ptr)

            for va in (spaf_mod.TEXT_HOOK_VA, spaf_mod.S1_SITE_VA, spaf_mod.S2_SITE_VA,
                       spaf_mod.CORE_VA + spaf_mod.SPAF_TEXT_MISS_OFF,
                       spaf_mod.CHAIN_SHIM + len(shim) - 4, spaf_mod.GATE_TEXT + len(text) - 8,
                       spaf_mod.GATE_TEXT + len(text) - 4, spaf_mod.GATE_S1,
                       spaf_mod.GATE_S2 + len(spaf_mod._s2_gate()) - 4):
                pos = va - spaf_mod.BASE
                pure_img[pos] ^= 4
                with self.subTest(va=hex(va)), self.assertRaisesRegex(ValueError, 'SPAF hook'):
                    spaf_mod.verify_hooks(pure_img, rec_pure)
                pure_img[pos] ^= 4

            # Only the actual shared NFP language pair may replace the stock pointer.
            from compat.nfp.apply_nfp import STRING_TABLES
            from core.pipeline.share_tables import TABLE, DATA
            nfp_img = bytearray(stock)
            nfp_img[off:off + 8] = struct.pack('<Q', 0x40AE8000)
            for enabled in (False, True):
                with self.assertRaisesRegex(ValueError, 'language 35'):
                    spaf_mod._language_shared(nfp_img, stock, enabled)
            for i in (0, 35):
                struct.pack_into('<Q', nfp_img, TABLE + i * 8, STRING_TABLES)
                struct.pack_into('<Q', nfp_img, DATA + i * 8, 0x4327C6C0)
            origin = spaf_mod.Q3_ORIGIN_SITE + spaf_mod.BASE
            stub = 0x40951510
            struct.pack_into('<I', nfp_img, spaf_mod.Q3_ORIGIN_SITE, spaf_mod._encode_b(origin, stub))
            struct.pack_into('<I', nfp_img, stub + 36 - spaf_mod.BASE, spaf_mod._encode_b(stub + 36, origin + 4))
            struct.pack_into('<I', nfp_img, spaf_mod.Q3_RELOC_SITE, spaf_mod.Q3_STORE_WORD)
            struct.pack_into('<I', nfp_img, spaf_mod.TEXT_HOOK_VA - spaf_mod.BASE,
                             spaf_mod._encode_b(spaf_mod.TEXT_HOOK_VA, 0x401EE060))
            rec_nfp = spaf_mod.apply_spaf(nfp_img, bytes(stock), Path(td), nfp_enabled=True)
            self.assertEqual(rec_nfp['spans_applied'], 0)
            self.assertTrue(rec_nfp['language_35_shared'])
            self.assertEqual(struct.unpack_from('<Q', nfp_img, off), (STRING_TABLES,))
            for pos in (spaf_mod.Q3_RELOC_SITE, stub + 36 - spaf_mod.BASE):
                nfp_img[pos] ^= 4
                with self.assertRaisesRegex(ValueError, 'Q3 continuation'):
                    spaf_mod.verify_hooks(nfp_img, rec_nfp)
                nfp_img[pos] ^= 4
            (data_dir / 'arena_v35.bin').write_bytes(bytes([1]) * 7600)
            with self.assertRaisesRegex(ValueError, 'data differs'):
                spaf_mod._load_data(Path(td), bytes(stock))

    def test_validate_spaf_patch_framing(self):
        patch = dict(va=hex(spaf_mod.BASE), file_offset='0', name='test', old_hex='00000000',
                     new_hex='11223344', width=4)
        stock = bytes(12)
        spaf_mod._validate_rows([patch], stock, patches=True)
        for edits in (dict(file_offset='4'), dict(va=hex(spaf_mod.BASE + 12), file_offset='c'),
                      dict(new_hex='1122'), dict(va=hex(spaf_mod.BASE + 1), file_offset='1'),
                      dict(width=0), dict(old_hex='ff' * 4), dict(name=''), dict(new_hex='')):
            with self.subTest(edits=edits), self.assertRaises(ValueError):
                spaf_mod._validate_rows([{**patch, **edits}], stock, patches=True)
        with self.assertRaisesRegex(ValueError, 'Overlapping'):
            spaf_mod._validate_rows([patch, patch], stock, patches=True)
        with self.assertRaisesRegex(ValueError, 'SPAF patch name'):
            spaf_mod._validate_rows([patch, dict(patch, file_offset='4', va=hex(spaf_mod.BASE + 4))],
                                    stock, patches=True)

    def test_relocate_unit_rewrites_external_branches_and_adrp(self):
        # Regression guard: external B/BL/ADRP targeting stock ROM (target unchanged, pc moved)
        # MUST be re-encoded relative to pc_new so they still reach the exact stock ROM target.
        old_va = spaf_mod.ARENA_OLD_VA
        new_va = spaf_mod.ARENA_VA
        stock_b_target = 0x40E236B0
        stock_bl_target = 0x4050A5F8
        stock_adrp_page = 0x41000000
        imm_pg = (stock_adrp_page - (old_va & ~0xFFF)) >> 12
        val = imm_pg & 0x1FFFFF
        adrp_word = 0x90000000 | ((val >> 2) << 5) | ((val & 3) << 29)  # adrp x0, stock_adrp_page
        raw = struct.pack(
            '<3I',
            spaf_mod._encode_b(old_va + 0, stock_b_target, link=False),
            spaf_mod._encode_b(old_va + 4, stock_bl_target, link=True),
            adrp_word,
        )
        mappings = [(old_va, old_va + len(raw), new_va)]
        reloc = spaf_mod._relocate_unit(raw, old_va, new_va, mappings)
        w0, w1, w2 = struct.unpack('<3I', reloc)
        self.assertEqual(spaf_mod._branch_target(w0, new_va + 0), stock_b_target)
        self.assertEqual(spaf_mod._branch_target(w1, new_va + 4), stock_bl_target)
        imm2 = (((w2 >> 5) & 0x7FFFF) << 2) | ((w2 >> 29) & 3)
        if imm2 & 0x100000:
            imm2 -= 0x200000
        self.assertEqual(((new_va + 8) & ~0xFFF) + (imm2 << 12), stock_adrp_page)

    def test_bird_spaf_gates_plan_and_cli(self):
        import json
        import subprocess
        import sys
        from core.pipeline.registry import REPO_ROOT, build_plan

        p_def = build_plan(profile='full')
        self.assertIn('bird_spaf_gates', p_def)
        self.assertFalse(p_def['bird_spaf_gates'])

        p_gates = build_plan(profile='full', bird_spaf_gates=True)
        self.assertTrue(p_gates['bird_spaf_gates'])
        self.assertFalse(p_gates['compat_spaf_enabled'])

        r = subprocess.run(
            [sys.executable, '-B', str(REPO_ROOT / 'build.py'), '--plan', '--bird-spaf-gates'],
            capture_output=True, text=True, check=True,
        )
        cli_plan = json.loads(r.stdout)
        self.assertTrue(cli_plan['bird_spaf_gates'])
        self.assertFalse(cli_plan['compat_spaf_enabled'])


if __name__ == '__main__':
    unittest.main()
