# SPDX-License-Identifier: GPL-3.0-only
"""Placement and exclusions for the first-copy helpers. No firmware needed."""
import importlib.util
from pathlib import Path
import struct
from types import SimpleNamespace
import unittest

from core.pipeline.ownership import Area, BASE, WriteLedger
from core.pipeline.registry import build_plan
from core.pipeline.resources import areas_for_plan
from core.pipeline.slot_placement import EarlyPool


def load_ui():
    path = Path(__file__).resolve().parents[1] / 'modules/c64-slots/tools/patch_c64_imenu_ui.py'
    spec = importlib.util.spec_from_file_location('ui', path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class FirstCopyTests(unittest.TestCase):
    def pool(self, spans):
        banks = [dict(owner='core', name=f'early_rx_{i}', lo=hex(lo), hi=hex(hi))
                 for i, (lo, hi) in enumerate(spans)]
        banks += [dict(owner='core', name='cjk_ext_2', lo=hex(BASE + 0x10000))]
        ledger = WriteLedger(bytes(32), [Area(lo, hi, 'core', bank=True) for lo, hi in spans])
        return EarlyPool({'banks': banks}, ledger)

    def test_split_respects_the_hole_and_alignment(self):
        pool = self.pool([(BASE, BASE + 28), (BASE + 64, BASE + 80)])
        self.assertEqual(pool.alloc('c64-slots', 'menu', 9, 8, tail=(64, 15)), BASE)
        self.assertEqual(pool.alloc('portrait-video', 'gate', 12, 8), BASE + 16)
        first, second = pool.report()['c64-slots']
        self.assertEqual(int(first['hi'], 16), BASE + 12)
        self.assertEqual(int(second['lo'], 16), BASE + 64)
        self.assertFalse(pool.ledger.areas.overlapping(BASE + 28, BASE + 64))
        with self.assertRaisesRegex(ValueError, 'full'):
            pool.alloc('core', 'more', 8)

    def test_tail_can_force_alignment_inside_first_span(self):
        pool = self.pool([(BASE, BASE + 32), (BASE + 72, BASE + 80)])
        self.assertEqual(pool.alloc('c64-slots', 'menu', 16, 8, tail=(64, 8)), BASE + 8)
        with self.assertRaisesRegex(ValueError, 'Invalid first-copy'):
            banks = [dict(owner='core', name=name, lo=hex(lo), hi=hex(hi)) for name, lo, hi in (
                ('early_rx_0', BASE, BASE + 32), ('early_rx_1', BASE + 28, BASE + 72),
                ('cjk_ext_2', BASE + 72, BASE + 76))]
            EarlyPool({'banks': banks}, pool.ledger)

    def test_rejects_existing_writes_and_bad_alignment(self):
        pool = self.pool([(BASE, BASE + 32)])
        with self.assertRaisesRegex(ValueError, 'alignment'):
            pool.alloc('core', 'bad_align', 4, 6)
        with self.assertRaisesRegex(ValueError, 'split'):
            pool.alloc('core', 'overlap', 8, tail=(4, 4))
        pool.ledger.written.put(BASE + 4, BASE + 8, 'core')
        with self.assertRaisesRegex(ValueError, 'in use'):
            pool.alloc('core', 'occupied', 12)

    def test_other_features_keep_their_own_hooks_and_mapping(self):
        for mask in range(4):
            off = [m for i, m in enumerate(('c64-slots', 'portrait-video')) if mask & (1 << i)]
            plan = build_plan(disable=off)
            self.assertIn('sq-video', plan['enabled_modules'])
            self.assertIn('live-photo', plan['enabled_modules'])
            areas = areas_for_plan(plan)
            self.assertEqual(next(a.owner for a in areas if a.lo == 0x4016E6A8), 'core')
            self.assertEqual(next(a.owner for a in areas if a.lo == 0x40CF7D08), 'module:live-photo')
            for site in (0x4032DC80, 0x4032DD60):
                icon = next(a for a in areas if a.lo == site)
                self.assertTrue(icon.allows('core'))
                self.assertTrue(icon.allows('module:c64-slots'))
                self.assertEqual(icon.owner, 'module:lut-dial')
            for module in off:
                self.assertFalse(any(a.bank and a.owner == 'module:' + module for a in areas))

    def test_inputs_follow_the_selected_features(self):
        from core.pipeline.builder import required_paths_for_plan
        for mask in range(8):
            ids = ('c64-slots', 'portrait-video', 'live-photo')
            plan = build_plan(disable=[m for i, m in enumerate(ids) if mask & (1 << i)])
            files = {p.name for p in required_paths_for_plan(plan)}
            self.assertIn('slotcard_cfg.h', files)
            self.assertIn('z8_slots_image.py', files)
            for i, names in enumerate((('slotcard.c', 'place_slots.py', 'z8_slots_core.py'),
                                       ('patch_portrait_pb.py', 'portrait_gate_patch.py'),
                                       ('crop_fix.S', 'aspect_fix_stock.S'))):
                for name in names:
                    self.assertEqual(name in files, ids[i] in plan['enabled_modules'], name)

    def test_relocated_ui_preserves_call_destinations(self):
        ui = load_ui()
        layout = SimpleNamespace(core_code=0x40B50040, main_code=0x40B58030, label_code=0x40B5A750)
        moved = ui.relocated_code(layout, 0x1000)
        self.assertEqual(moved[ui.EXEC_BYTES:], ui.CODE_PAYLOAD[ui.EXEC_BYTES:])
        with self.assertRaises(ValueError):
            ui.relocated_code(layout, 32)

        def target(code, base, off):
            w = struct.unpack_from('<I', code, off)[0]
            return base + off + (((w & 0x3FFFFFF) ^ 0x2000000) - 0x2000000) * 4

        external = {0x40B5A0A4: layout.main_code + 0x20A4, 0x40B54400: layout.core_code + 0x4400}
        seen = set()
        for off in range(0, ui.EXEC_BYTES, 4):
            word = struct.unpack_from('<I', ui.CODE_PAYLOAD, off)[0]
            if word & 0x7C000000 != 0x14000000:
                self.assertEqual(moved[off:off+4], ui.CODE_PAYLOAD[off:off+4])
                continue
            old = target(ui.CODE_PAYLOAD, ui.CODE_VA, off)
            new = target(moved, ui.CODE_VA + 0x1000, off)
            if old in external:
                seen.add(old)
            expected = old + 0x1000 if ui.CODE_VA <= old < ui.CODE_VA + ui.EXEC_BYTES else external.get(old, old)
            self.assertEqual(new, expected)
        self.assertEqual(seen, set(external))
