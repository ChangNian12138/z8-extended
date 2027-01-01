# SPDX-License-Identifier: GPL-3.0-only
"""AF facilities with consumers in more than one independently selected module."""

# Keep the original source paths and per-unit compiler recipes. The policy,
# gallery, enrollment, bird rules and pose decoder stay with their modules.
SERVICE_UNITS = {
    **dict.fromkeys((
        'z8_ai_async_loader.c', 'z8_ipu_oneshot_snap.c', 'z8_ipu_snap_trampoline.S',
        'z8_ipu_dir_lock.S', 'z8_allinone_probe.c',
        'z8_hook_b1_af_roi.c', 'z8_hook_b1_trampoline.S',
        'z8_xm6_c2_probe.c', 'z8_m1_u384_arm64.c', 'z8_auto_hd_decode.c',
        'z8_c2_hd.c', 'z8_hd_crop.c', 'z8_hd_crop_neon.c',
        'z8_faceprio_hook.c', 'z8_faceprio_trampoline.S', 'z8_live_picture.S',
    ), 'af-runtime'),
    **dict.fromkeys((
        'z8_face_c2_zoom.c', 'z8_people_async_coord.c', 'z8_face_geom_v2.c',
    ), 'af-people'),
}

_RUNTIME_HOOKS = {
    'z8_ipu_snap_trampoline', 'z8_hook_ipu_is_ready', 'z8_hook_l4_copy_trampoline',
    'z8_hook_b1_trampoline', 'z8_live_picture',
}
_VIDEO_HOOKS = {'z8_c2_video_power_trampoline', 'z8_c2_video_pol_flg_trampoline'}


def keep_hook(name: str, plan: dict) -> bool:
    if name in _RUNTIME_HOOKS or name.startswith(('pb_c2t_', 'pb_m1_')):
        return 'af-runtime' in plan['core_services']
    if name == 'z8_route_b_pre_slot29_hook':
        return 'ai-af' in plan['enabled_modules']
    if name in _VIDEO_HOOKS:
        return 'af-people' in plan['core_services']
    if name == 'z8_faceprio_a1_trampoline':
        return any(m in plan['enabled_modules'] for m in ('face-priority', 'ai-af'))
    if name in ('z8_faceprio_a0_trampoline', 'z8_faceprio_a0_post_sync_trampoline'):
        return 'face-priority' in plan['enabled_modules']
    return True
