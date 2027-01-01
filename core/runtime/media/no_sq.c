/* SPDX-License-Identifier: GPL-3.0-only */
/* Keep the common UI and its in-memory config layout. Never publish an S&Q
 * mode, consume a button, touch the S&Q mailbox or open an S&Q settings file. */
#include "sq_engine.h"
#ifndef Z8_NO_FACE_PRIORITY
#include "fp_f2_ui.h"
#endif

void ext_sq_cfg_default(ExtSqCfg *cfg) { *cfg = (ExtSqCfg){0}; }
int z8_sq_is_enabled(void) { return 0; }
const Z8SqG2BtnInfo *z8_sq_g2_btn_info(uint32_t bit) { (void)bit; return 0; }
void z8_sq_runtime_apply_v2(const ExtSqCfg *cfg) { (void)cfg; }
void z8_sq_runtime_set_master(uint32_t on) { (void)on; }
void z8_sq_runtime_set_mode_mute(uint32_t mode, uint32_t mute) { (void)mode; (void)mute; }
void z8_sq_runtime_reset_dormant(void) {}
uint32_t z8_sq_osd_status(void) { return 0; }
uint32_t z8_sq_effective_orient(void) { return 0; }
uint32_t z8_sq_osd_pose_rot(uint32_t w, uint32_t h) { (void)w; (void)h; return 0; }
void z8_sq_osd_compose_rotated_rgba(uint32_t status, uint32_t rot, uint8_t *out)
{
    (void)status; (void)rot; (void)out;
}
void z8_sq_imenu_poll_redraw(void) {}
int sq_native_lookup_text(int32_t lang, uint32_t id, const uint16_t **text, uint32_t *bytes)
{
#ifndef Z8_NO_FACE_PRIORITY
    return fp_f2_lookup_text((uint32_t)lang, id, text, bytes);
#else
    (void)lang; (void)id; (void)text; (void)bytes;
    return 0;
#endif
}
