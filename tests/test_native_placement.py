# SPDX-License-Identifier: GPL-3.0-only
"""Build selection, ownership and placement invariants for original modules."""
from __future__ import annotations

import itertools
import unittest

from core.pipeline import native, zone
from core.pipeline.ownership import SpanMap
from core.pipeline.registry import build_plan, load_registry, resolve_selection


class NativeTests(unittest.TestCase):
    def test_selection_closure(self):
        reg = load_registry()
        specs = reg['modules']
        candidates = [m for m, spec in specs.items() if 'placement' in spec]
        self.assertEqual(len(candidates), 10)
        self.assertTrue(all(s['optional'] and not s.get('banks') for s in specs.values()))
        for states in itertools.product((False, True), repeat=len(candidates)):
            off = {m for m, on in zip(candidates, states) if not on}
            on = set(resolve_selection(reg, enable=[] if 'usb-diag' in off else ['usb-diag'], disable=list(off)))
            self.assertFalse(off & on)
            for m in candidates:
                expected = m not in off and set(specs[m]['depends']) <= {'core', *on}
                self.assertEqual(m in on, expected, (m, off))
            for m in on:
                self.assertLessEqual(set(specs[m]['depends']), {'core', *on})

    def test_disabled_implementations_are_not_required(self):
        from core.pipeline.builder import required_paths_for_plan
        plan = build_plan(profile='core')
        names = {p.name for p in required_paths_for_plan(plan)}
        self.assertTrue({'no_live.c', 'no_sq.c', 'no_filmsim.c', 'af_absent.c'} <= names)
        self.assertFalse(names & {'movie_hook.c', 'build_photo_objs.sh', 'sq_engine.c',
                                  'z8_allinone_probe.c', 'z8_xm6_c2_probe.c', 'fp_f2_ui.c',
                                  'face_outlines.py', 'text_z8c2reid_0x42124500.bin'})
        names = {p.name for p in required_paths_for_plan(build_plan(disable=['face-priority']))}
        self.assertIn('z8_xm6_c2_probe.c', names)
        self.assertNotIn('fp_f2_ui.c', names)

    def test_internal_fwext_is_opt_in(self):
        for profile in ('core', 'core-no-lut', 'bird-only', 'full'):
            default = build_plan(profile=profile)
            self.assertNotIn('fwext-internal', default['enabled_modules'])
            self.assertNotIn('-DZ8_INTERNAL_FWEXT=1', native.compile_flags(default))
        enabled = build_plan(enable=['fwext-internal'])
        self.assertIn('fwext-internal', enabled['zone_modules'])
        self.assertIn('-DZ8_INTERNAL_FWEXT=1', native.compile_flags(enabled))

    def test_all_enabled(self):
        reg = load_registry()
        plan = build_plan(with_nfp=True, enable=list(reg['modules']))
        self.assertEqual(set(plan['placement']), set(reg['modules']))
        self.assertEqual(set(plan['native_modules']), set(plan['enabled_modules']) - set(plan['zone_modules']))
        self.assertEqual(set(native.compile_flags(plan)), {
            '-DZ8_COMPILED_MODULES=0x1ffu', '-DZ8_AF_RUNTIME=1', '-DZ8_AF_PEOPLE=1',
            '-DZ8_PHOTO_PIPELINE=1', '-DZ8_LUT_ENGINE=1', '-DZ8_WITH_BIRD_AF=1',
            '-DZ8_HAS_LUT_DIAL=1', '-DZ8_INTERNAL_FWEXT=1'})
        with self.assertRaisesRegex(ValueError, 'both enable and disable'):
            build_plan(enable=['usb-diag'], disable=['usb-diag'])

    def test_owner_and_bounds(self):
        lo, hi = zone.ZONE
        plan = dict(zone_start=lo, native_modules=['ai-af', 'portrait-video'], zone_modules=[],
                    placement={'ai-af': 'linked', 'portrait-video': 'early'})
        placed = SpanMap()
        placed.put(lo, lo + 64, 'module:ai-af')
        placed.put(lo + 64, lo + 128, 'core')
        state = lo + zone.PAGE + zone.RW_VIEW
        syms = dict(z8_auto_ai_af_lo=lo, z8_auto_ai_af_hi=lo + 64,
                    z8_auto_core_lo=lo + 64, z8_auto_core_hi=lo + 128,
                    z8_zone_code_lo=lo, z8_zone_code_hi=lo + zone.PAGE,
                    z8_zone_state_lo=state, z8_zone_state_hi=state + 128)
        early = {'portrait-video': [{'name': 'orientation'}]}

        def report(records):
            original = zone.zone_report([], syms, placed, {})
            return native.complete_report(original, plan, syms, placed, records)

        self.assertEqual(report(early)['free_bytes'], hi - lo - zone.PAGE - 128)
        with self.assertRaisesRegex(ValueError, 'early placement'):
            report({})
        with self.assertRaisesRegex(ValueError, 'disabled module'):
            report({**early, 'live-photo': []})
        syms['z8_auto_ai_af_hi'] += 4
        with self.assertRaisesRegex(ValueError, 'unexpected code owner'):
            report(early)
        syms['z8_auto_ai_af_hi'] = hi + 4
        with self.assertRaisesRegex(ValueError, 'invalid linked range'):
            report(early)
