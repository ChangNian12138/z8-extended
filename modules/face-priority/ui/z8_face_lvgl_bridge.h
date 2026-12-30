/* SPDX-License-Identifier: GPL-3.0-only
 * Shared Z8UI LVGL host singleton & LiveView Face Overlay bridge.
 */
#ifndef Z8_FACE_LVGL_BRIDGE_H
#define Z8_FACE_LVGL_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns the shared heap-allocated z8ui_overlay_host_t * (syncing 3-tier z8_font
 * to lang), or NULL if Z8UI ROM bank is absent or allocation fails. */
void *z8_z8ui_shared_host_get(uint32_t lang);

/* Populate host->face_model on the heap for active LiveView face overlays:
 *   - 2x4 Avatar Grid (p0_face_grid)
 *   - 600x380 Sample Inspector Wall (z8_face_inspector)
 *   - Full-screen Direct / Album Confirmation (z8_p0_direct_confirm)
 *   - Transparent Photo-Capture Framing Guide (z8_p0_guide)
 *   - 384x96 Multi-Angle Enrollment Guidance Card (z8_enroll_hud_card)
 * Returns 1 if handled by Z8UI LVGL, 0 to fall back to software RGBA8 canvas. */
int z8_face_lvgl_prepare(uint32_t status, uint32_t vw, uint32_t vh,
                         uint16_t rot_deg, uint8_t *out_clear_transp);

/* Execute LVGL face overlay paint inside Surface 4 VG lock.
 * Returns FxResult (0 = FX_OK, 5 = FX_BUSY -> caller retries next tick). */
uint32_t z8_face_lvgl_paint_locked(int32_t vx, int32_t vy,
                                   int32_t vw, int32_t vh,
                                   int32_t surf_h, uint8_t clear_transp);

/* Release LVGL face overlay widgets & cached VGImages inside Surface 4 VG lock.
 * Returns FxResult (0 = FX_OK, 5 = FX_BUSY -> caller retries next tick). */
uint32_t z8_face_lvgl_release_locked(void);

#ifdef __cplusplus
}
#endif

#endif /* Z8_FACE_LVGL_BRIDGE_H */
