# SPDX-License-Identifier: GPL-3.0-only
"""Offline checks for media services and automatic call-target validation."""
import hashlib
import importlib.util
import unittest

from core.pipeline.media_selection import keep_hook, keep_object, stub_sources
from core.pipeline.registry import REPO_ROOT, build_plan


def load_review():
    path = REPO_ROOT / 'modules/live-photo/hooks/patch_review_call.py'
    spec = importlib.util.spec_from_file_location('patch_review_call', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class MediaSelectionTests(unittest.TestCase):
    def test_clock_and_file_observers_follow_consumers(self):
        for enabled, irq, dcf in [
            ([], False, False),
            (['ai-af'], False, True),
            (['ai-af', 'face-priority'], True, True),
            (['live-photo'], True, True),
            (['bird-af'], False, True),
            (['pose18'], False, True),
            (['lut-dial'], False, True),
        ]:
            plan = build_plan(profile='core', enable=enabled)
            self.assertEqual(keep_hook('live_irq_entry', plan), irq)
            for handler in ('z8_dcf_open', 'z8_dcf_event', 'z8_dcf_finalize', 'live_closed_entry'):
                self.assertEqual(keep_hook(handler, plan), dcf)
            self.assertTrue(keep_hook('live_ui_menu_text', plan))
            self.assertEqual(keep_hook('live_press_entry', plan), 'live-photo' in enabled)

    def test_live_absent_preserves_face_and_sq(self):
        plan = build_plan(disable=['live-photo'])
        self.assertIn('face-priority', plan['enabled_modules'])
        self.assertIn('sq-video', plan['enabled_modules'])
        self.assertEqual({p.name for p in stub_sources(REPO_ROOT, plan)}, {'no_live.c'})
        for obj in ('live_movie_hook.c.o', 'live_liveplan.S.o', 'live_livefbh.S.o',
                    'v71nf_ext_pair_journal.c.o', 'filmsim_19-live_scale_neon.c.o'):
            self.assertFalse(keep_object(obj, plan))
        for name in ('live_entry', 'live_meta_entry', 'live_fbh_entry', 'live_batch_entry'):
            self.assertFalse(keep_hook(name, plan))

    def test_exposure_confirmation_and_grain_metadata(self):
        for module in (None, 'live-photo', 'filmsim-hdf', 'lut-dial', 'lut-3d'):
            plan = build_plan(profile='core', enable=[module] if module else [])
            self.assertEqual(keep_hook('z8_np_hook_resize', plan), module is not None)
            self.assertEqual(keep_hook('z8_np_hook_thumbnail', plan), 'photo-pipeline' in plan['core_services'])
            self.assertEqual(keep_hook('z8_np_mn_inject_stub', plan), module == 'filmsim-hdf')

    def test_scaler_follows_live(self):
        plan = build_plan(disable=['filmsim-hdf'])
        self.assertTrue(keep_object('filmsim_19-live_scale_neon.c.o', plan))
        self.assertFalse(keep_object('filmsim_14-filmsim_runtime.c.o', plan))
        self.assertTrue(keep_hook('live_plan_entry', plan))

    def test_shared_input_without_sq(self):
        plan = build_plan(disable=['sq-video'])
        self.assertTrue(keep_hook('sq_key_hook_entry', plan))
        self.assertTrue(keep_hook('sq_bmp_desc_entry', plan))
        self.assertFalse(keep_hook('sq_muxer_fps_entry', plan))
        self.assertFalse(keep_object('v71nf_ext_sq_engine.c.o', plan))

    def test_live_review_rejects_neighbor_bank(self):
        review = load_review()
        lo = 0x40410000
        image = bytearray(lo - review.BASE + 64)
        for address, data in ((review.WINDOW, review.GUARD), (review.POP, review.POP_BYTES),
                              (lo, b'\x01' * 64)):
            image[address - review.BASE:address - review.BASE + len(data)] = data
        digest = hashlib.sha256(image).hexdigest()
        _, detail = review.patch(image, digest, lo, bank=(lo, lo + 32))
        self.assertEqual(detail['target'], hex(lo))
        for target in (lo + 1, lo + 32):
            with self.assertRaises(AssertionError):
                review.patch(image, digest, target, bank=(lo, lo + 32))


if __name__ == '__main__':
    unittest.main()
