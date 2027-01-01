# SPDX-License-Identifier: GPL-3.0-only
"""AF runtime, people service and hook selection for every independent subset."""
from itertools import combinations
import unittest

from core.pipeline import af_services, native
from core.pipeline.registry import REPO_ROOT, build_plan


class AfServiceTests(unittest.TestCase):
    def test_all_subsets(self):
        features = ('ai-af', 'face-priority', 'bird-af', 'pose18')
        for count in range(5):
            for subset in combinations(features, count):
                with self.subTest(enabled=subset):
                    plan = build_plan(profile='core', enable=list(subset))
                    self.assertCountEqual(plan['enabled_modules'], subset)
                    ai = 'ai-af' in subset
                    face = 'face-priority' in subset
                    bird = 'bird-af' in subset
                    people = ai or face or 'pose18' in subset
                    services = {'af-runtime'} if subset else set()
                    if people:
                        services.add('af-people')
                    self.assertEqual(set(plan['core_services']), services)
                    flags = native.compile_flags(plan)
                    for flag, expected in (
                        ('Z8_AF_RUNTIME', bool(subset)), ('Z8_AF_PEOPLE', people),
                        ('Z8_WITH_BIRD_AF', bird), ('Z8_NO_FACE_PRIORITY', not face),
                        ('Z8_NO_AI_AF', not ai),
                    ):
                        self.assertEqual(f'-D{flag}=1' in flags, expected, flag)
                    hooks = {
                        'z8_hook_b1_trampoline': bool(subset),
                        'z8_live_picture': bool(subset),
                        'z8_hook_l4_copy_trampoline': bool(subset),
                        'z8_hook_ipu_is_ready': bool(subset),
                        'z8_ipu_snap_trampoline': bool(subset),
                        'pb_m1_on_complete': bool(subset),
                        'pb_c2t_submit': bool(subset),
                        'z8_route_b_pre_slot29_hook': ai,
                        'z8_faceprio_a0_trampoline': face,
                        'z8_faceprio_a0_post_sync_trampoline': face,
                        'z8_faceprio_a1_trampoline': face or ai,
                        'z8_c2_video_power_trampoline': people,
                        'z8_c2_video_pol_flg_trampoline': people,
                    }
                    for hook, enabled in hooks.items():
                        self.assertEqual(af_services.keep_hook(hook, plan), enabled, hook)

    def test_service_ownership(self):
        roots = [REPO_ROOT / 'modules' / m for m in ('ai-af', 'face-priority')]
        for name in af_services.SERVICE_UNITS:
            with self.subTest(source=name):
                sources = [p for root in roots for p in root.rglob(name)]
                self.assertEqual(len(sources), 1)
                self.assertEqual(native.owner(sources[0], REPO_ROOT), 'core')
        for path, owner in (
            ('core/runtime/af/worker.c', 'core'),
            ('modules/ai-af/z8_subject_policy_v2.c', 'module:ai-af'),
            ('modules/ai-af/z8_route_b_loader.c', 'module:ai-af'),
            ('modules/face-priority/integration/z8_faceprio_worker.c', 'module:face-priority'),
            ('modules/bird-af/bird_packet.c', 'module:bird-af'),
            ('modules/pose18/src/z8_pose18_anchor.c', 'module:pose18'),
        ):
            self.assertEqual(native.owner(REPO_ROOT / path, REPO_ROOT), owner, path)
