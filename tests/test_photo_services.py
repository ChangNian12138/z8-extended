# SPDX-License-Identifier: GPL-3.0-only
"""Check independent photo services and the linked core bank boundary."""
import unittest

from core.pipeline.builder import required_paths_for_plan
from core.pipeline.media_selection import keep_hook, keep_object, stub_sources
from core.pipeline.registry import REPO_ROOT, build_plan
from core.runtime.photo import patch_photo_v69 as photo


class PhotoServiceTests(unittest.TestCase):
    def test_standalone_consumers(self):
        for module in ('filmsim-hdf', 'lut-3d', 'lut-dial'):
            with self.subTest(module=module):
                plan = build_plan(profile='core', enable=[module])
                self.assertEqual(plan['enabled_modules'], [module])
                inputs = {p.name for p in required_paths_for_plan(plan)}
                self.assertTrue({'build_photo_objs.sh', 'z8_xm6_bridge.c', 'pool_hooks.c',
                                 'photo_hooks.S', 'z8_hdf_async.c', 'coexist_manifest.json'} <= inputs)
                self.assertTrue(keep_hook('live_closed_entry', plan))
                self.assertTrue(keep_hook('live_w5_bringup_entry', plan))
                self.assertFalse(keep_hook('live_shutter_entry', plan))
                self.assertTrue(keep_object('photo_14-filmsim_runtime.c.o', plan))
                self.assertEqual(keep_object('filmsim_01-z8_hdf.c.o', plan), module == 'filmsim-hdf')
                stubs = {p.name for p in stub_sources(REPO_ROOT, plan)}
                self.assertIn('no_live.c', stubs)
                self.assertNotIn('no_filmsim.c', stubs)

    def test_live_without_effects(self):
        plan = build_plan(profile='core', enable=['live-photo'])
        inputs = {p.name for p in required_paths_for_plan(plan)}
        self.assertTrue({'pool_hooks.c', 'native_files.c', 'no_filmsim.c'} <= inputs)
        self.assertFalse({'build_photo_objs.sh', 'z8_xm6_bridge.c', 'photo_hooks.S'} & inputs)
        self.assertFalse(keep_object('photo_14-filmsim_runtime.c.o', plan))
        self.assertTrue(keep_hook('live_shutter_entry', plan))

    def test_skip_grain_makernote_and_check_boundaries(self):
        # Fill only the stock prologues read by compute_patches.
        stock = bytearray(81807709)
        lo, hi = 0x41360000, 0x41360004
        symbols = {}
        for at, original, symbol, _, _ in photo.SITES:
            off = at - photo.BASE
            stock[off:off + 4] = bytes.fromhex(original)
            if symbol != 'z8_np_mn_inject_stub':
                symbols[symbol] = lo
        patches = photo.compute_patches(stock, symbols, bank=(lo, hi), film_grain=False)
        self.assertEqual(len(patches), len(photo.SITES) - 1)
        linked = dict(symbols, z8_auto_core_lo=lo, z8_auto_core_hi=hi)
        self.assertEqual(photo.compute_patches(stock, linked, film_grain=False), patches)
        with self.assertRaises(KeyError):
            photo.compute_patches(stock, symbols, film_grain=False)
        self.assertFalse(any(p['symbol'] == 'z8_np_mn_inject_stub' for p in patches))
        with self.assertRaises(KeyError):
            photo.compute_patches(stock, symbols, bank=(lo, hi))
        symbols['z8_np_mn_inject_stub'] = hi
        with self.assertRaises(ValueError):
            photo.compute_patches(stock, symbols, bank=(lo, hi))
        symbols['z8_np_mn_inject_stub'] = lo
        self.assertEqual(len(photo.compute_patches(stock, symbols, bank=(lo, hi))), len(photo.SITES))


if __name__ == '__main__':
    unittest.main()
