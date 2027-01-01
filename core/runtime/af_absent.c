/* SPDX-License-Identifier: GPL-3.0-only
 * Optional face UI consumers in playback, Live Photo and S&Q keep their ABI
 * with the face module omitted. No state, card I/O or AF hooks are installed
 * by these fallbacks. A zero status means there is no overlay or active job.
 */
#include "z8_ai_ui_abi.h"
#include "z8_pbface.h"
#include "fp_f2_ui.h"
#include "z8_face_vault.h"
#include "z8_enroll_hud_card.h"
#include "z8_faceprio_abi.h"
#include "z8_subject_policy_v2_abi.h"
#include "z8_af_b1_abi.h"
#include <string.h>

#ifndef Z8_NO_FACE_PRIORITY
#error "Compile af_absent only when face-priority is omitted"
#endif

#if defined(Z8_AF_RUNTIME) || !defined(Z8_NO_AI_AF)
extern uint32_t ext_crc32_ieee(const uint8_t *, uint32_t);
#include "z8_af_settings.inc"

#else
void z8_af_preset_params(uint32_t preset, uint32_t *profile, uint32_t *pol,
                         uint32_t *b1, uint8_t *wave) {
    (void)preset;
    if (profile) *profile = Z8_POL_PROFILE_STOCK;
    if (pol) *pol = 0;
    if (b1) *b1 = 0;
    if (wave) *wave = 0;
}
#endif

int fp_f2_lookup_text(uint32_t lang, uint32_t id, const uint16_t **text, uint32_t *bytes) {
    (void)lang; (void)id; (void)text; (void)bytes;
    return 0;
}
void z8_fp_f2_sync_native_state(void) {}
void z8_fp_on_key_decode(const uint8_t *raw, uint32_t *decoded) { (void)raw; (void)decoded; }
void z8_face_enroll_cancel(void) {}
void z8_face_insp_open(uint32_t slot) { (void)slot; }
void z8_p0_grid_open(uint8_t cursor) { (void)cursor; }
int z8_fp_photo_session(uint32_t target, uint32_t capture) {
    (void)target; (void)capture;
    return 0;
}

uint32_t z8_ai_hud_status(void) { return Z8_AI_HUD_NONE; }
void z8_ai_hud_compose_rgba(uint32_t status, uint32_t rot, uint8_t *out) {
    (void)status; (void)rot; (void)out;
}
void z8_face_insp_release_heap_buf(void) {}
void z8_enroll_hud_release_heap_buf(void) {}
int z8_enroll_hud_compose_scene_img(uint32_t status, uint32_t rot, uint8_t **data,
                                    uint32_t *cap, uint32_t *bytes) {
    (void)status; (void)rot; (void)data; (void)cap; (void)bytes;
    return 0;
}
int z8_face_insp_compose_scene_img(uint32_t status, uint8_t **data,
                                  uint32_t *cap, uint32_t *bytes) {
    (void)status; (void)data; (void)cap; (void)bytes;
    return 0;
}
int z8_p0_guide_compose_scene_img(uint32_t status, uint32_t w, uint32_t h,
                                 uint8_t **data, uint32_t *cap, uint32_t *bytes) {
    (void)status; (void)w; (void)h; (void)data; (void)cap; (void)bytes;
    return 0;
}
int z8_p0_direct_confirm_compose_scene_img(uint32_t status, uint32_t w, uint32_t h,
                                          uint8_t **data, uint32_t *cap, uint32_t *bytes) {
    return z8_p0_guide_compose_scene_img(status, w, h, data, cap, bytes);
}

int z8_pbf_bind(Z8Pbf *p) { (void)p; return 0; }
int z8_pbf_try_auto_open(Z8Pbf *p, uint32_t id, uint32_t ep) {
    (void)p; (void)id; (void)ep;
    return 0;
}
int z8_pbf_advance(Z8Pbf *p, uint32_t id, uint32_t ep, uint32_t key, uint64_t now) {
    (void)p; (void)id; (void)ep; (void)key; (void)now;
    return 0;
}
void z8_pbf_finish(Z8Pbf *p, int ok, int n) { (void)p; (void)ok; (void)n; }
int z8_p0_direct_is_active(void) { return 0; }
int z8_p0_direct_poll(Z8Pbf *p, uint64_t now, int paused, char path[32]) {
    (void)p; (void)now; (void)paused; (void)path;
    return 0;
}
void z8_p0_direct_on_decoded(Z8Pbf *p, int ok, int n, uint8_t tier, uint16_t ms,
                             uint8_t *buf, uint64_t now) {
    (void)p; (void)ok; (void)n; (void)tier; (void)ms; (void)buf; (void)now;
}
void z8_pbface_draw(uint8_t *rgba, const Z8PbfView *v) { (void)rgba; (void)v; }
int z8_pbface_detect(const Z8PbfImage *im, Z8PbfBox *boxes, uint32_t max) {
    (void)im; (void)boxes; (void)max;
    return 0;
}
int z8_pbface_refine(const Z8PbfImage *im, Z8PbfBox *boxes, uint32_t max) {
    (void)im; (void)boxes; (void)max;
    return 0;
}
int z8_pbface_read(uint32_t id, uint8_t *dst, uint32_t cap, Z8PbfImage *im) {
    (void)id; (void)dst; (void)cap; (void)im;
    return 0;
}
int z8_pbface_read_center_path(const char *path, uint8_t *dst, uint32_t cap,
                               Z8PbfImage *im, uint8_t *tier) {
    (void)path; (void)dst; (void)cap; (void)im; (void)tier;
    return 0;
}
int z8_pbface_roi(uint32_t id, uint8_t *dst, uint32_t cap, Z8PbfImage *im,
                  Z8PbfBox box, uint32_t w, uint32_t h) {
    (void)id; (void)dst; (void)cap; (void)im; (void)box; (void)w; (void)h;
    return 0;
}
