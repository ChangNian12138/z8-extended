# SPDX-License-Identifier: GPL-3.0-only
"""Shared stock call sites have a valid first handler and a final continuation."""
import itertools
import unittest

from core.pipeline.media_selection import hook_targets, keep_hook
from core.pipeline.registry import REPO_ROOT, build_plan
from core.pipeline.resources import areas_for_plan
from core.pipeline.zone import load_manifests, next_symbols, shared_hooks


MANIFESTS = load_manifests(REPO_ROOT)


class IndependentHooks(unittest.TestCase):
    def test_bird_only_keeps_button_handler(self):
        plan = build_plan(profile='core', enable=['bird-af'])
        self.assertTrue(keep_hook('sq_key_hook_entry', plan))

    def test_only_active_input_and_sound_consumers_claim_a_site(self):
        ids = ('lut-dial', 'burst-precapture', 'live-photo',
               'sq-video', 'face-priority', 'filmsim-hdf')
        for bits in itertools.product((False, True), repeat=len(ids)):
            chosen = list(itertools.compress(ids, bits))
            dial, burst, live, sq, face, film = bits
            with self.subTest(chosen=chosen):
                plan = build_plan(profile='core', enable=chosen)
                self.assertEqual(set(plan['enabled_modules']), set(chosen))
                self.assertEqual(keep_hook('sq_key_hook_entry', plan), dial or sq or face or film)
                self.assertEqual(keep_hook('sq_bmp_desc_entry', plan), dial or sq or face)
                self.assertEqual(keep_hook('sq_bmp_ptr_entry', plan), dial or sq or face)
                self.assertEqual(keep_hook('sq_imenu_enable_entry', plan), dial or sq)
                self.assertEqual(keep_hook('fp_f2_focus_text_entry', plan), dial or face)
                self.assertEqual(keep_hook('live_shutter_prepare_entry', plan), burst or live)
                self.assertEqual(keep_hook('live_shutter_fire_entry', plan), burst or live)
                self.assertEqual(keep_hook('live_shutter_entry', plan), live)
                self.assertEqual(keep_hook('sq_muxer_fps_entry', plan), sq)
                active = plan['zone_modules']
                tails = hook_targets(plan, next_symbols(active, MANIFESTS))
                sites = {x.lo: x for x in areas_for_plan(plan) if x.symbol}
                for at, chain in shared_hooks(active, MANIFESTS).items():
                    mid, first = chain[0]
                    self.assertEqual(sites[at].owner, 'module:' + mid)
                    self.assertEqual(sites[at].symbol, first['handler'])
                    self.assertTrue(keep_hook(first['before'], plan))
                    for (_, x), (_, y) in zip(chain, chain[1:]):
                        self.assertEqual(tails[x['handler'] + '_next'], y['handler'])
                if dial:
                    last = 'lut_dial'
                    self.assertEqual(tails[last + '_key_entry_next'],
                                     'sq_key_hook_entry' if sq or face or film else 'sq_key_hook_resume')
                if burst:
                    for start, tail in [('shot', 'prepare'), ('end', 'fire')]:
                        self.assertEqual(tails['bp_' + start + '_entry_next'],
                                         f'live_shutter_{tail}_entry' if live else f'live_stock_shutter_{tail}')
                if dial:
                    self.assertEqual(tails['lut_dial_key_title_entry_next'],
                                     'fp_f2_focus_text_entry' if face else 'z8_input_button_stock')
                    self.assertEqual(tails['lut_dial_icon_entry_next'],
                                     'sq_imenu_tile0_entry' if sq else 'sq_imenu_tile0_chain')
                    self.assertEqual(tails['lut_dial_banner_entry_next'],
                                     'sq_imenu_banner_entry' if sq else 'z8_input_banner_stock')

    def test_shared_photo_pipeline_without_live(self):
        for enabled in ([], ['lut-dial'], ['lut-3d'], ['filmsim-hdf']):
            plan = build_plan(profile='core', enable=enabled)
            for hook in ('live_w5_bringup_entry', 'live_closed_entry', 'z8_dcf_open',
                         'z8_dcf_finalize', 'z8_dcf_event'):
                self.assertEqual(keep_hook(hook, plan), 'photo-pipeline' in plan['core_services'])
            self.assertFalse(keep_hook('live_writer_wrap', plan))
