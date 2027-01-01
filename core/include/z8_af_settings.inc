/* SPDX-License-Identifier: GPL-3.0-only
 * Shared AI settings. Include in exactly one translation unit with the UI ABI
 * and the profile masks available. The AF-only build has no face UI to reset.
 */
void z8_ai_ui_ensure_init(void) {
    volatile Z8AiUiState *u = z8_ai_ui_state();
    if (__atomic_load_n(&u->magic, __ATOMIC_ACQUIRE) == Z8_AI_UI_STATE_MAGIC &&
        u->version == Z8_AI_UI_STATE_VERSION) {
        return;
    }
    uint32_t prev_clut_hits = u->fp_blue_clut_hits;
    for (uint32_t i = 0u; i < sizeof(Z8AiUiState) / 4u; ++i) {
        ((volatile uint32_t *)u)[i] = 0u;
    }
    u->fp_blue_clut_hits   = prev_clut_hits;
    u->version             = Z8_AI_UI_STATE_VERSION;
    u->fp_blue_box_on      = 1u;                  /* Sky-Blue VIP focus box ON by default */
    u->fp_sensitivity      = Z8_FP_SENS_STANDARD; /* Standard (0.40 / margin 0.06)        */
    u->fp_multi_vip_policy = Z8_FP_VIP_POLICY_ORDER; /* List order = priority             */
    u->fp_hotkey_btn       = Z8_FP_HOTKEY_OFF;    /* DEFAULT OFF (user picks Fn2/Fn3!)    */
    u->fp_active_vip_person = -1;
    u->fp_active_vip_gid    = -1;
    u->fp_active_vip_rank   = 255u;
    u->af_master_on         = 0u;
    u->af_preset            = Z8_AF_PRESET_BIRD;
    u->af_pol_feat_mask     = Z8_POL_V2_FEAT_ALL;
    u->af_b1_feat_mask      = Z8_B1_FEAT_ALL;
    u->af_wave2_on          = 1u;
    u->enroll_target_person = -1;
    u->enroll_dup_person    = -1;
    u->enroll_reserved[Z8_AI_UI_RES_AUTO_LEARN_ON] = 0u; /* Background learning requires an explicit opt-in. */
    __atomic_store_n(&u->magic, Z8_AI_UI_STATE_MAGIC, __ATOMIC_RELEASE);
}

void z8_ai_ui_reset_dormant(void) {
    volatile Z8AiUiState *u = z8_ai_ui_state();
    for (uint32_t i = 0u; i < sizeof(Z8AiUiState) / 4u; ++i) {
        ((volatile uint32_t *)u)[i] = 0u;
    }
    u->fp_active_vip_person = -1;
    u->fp_active_vip_gid    = -1;
    u->fp_active_vip_rank   = 255u;
    u->enroll_target_person = -1;
    u->enroll_dup_person    = -1;
#if defined(V71R7_HOST_TEST) && !defined(Z8_NO_FACE_PRIORITY)
    bb_host_ss_gid_ov    = -1;
    bb_host_ss_gid_valid = 0u;
    bb_host_af_area_ov   = Z8_SETDB_AF_AREA_AUTO;
    bb_host_subj_det_ov  = 2u;
    bb_host_subject_db   = NULL;
    bb_host_dv_mbox      = NULL;
    bb_host_cv_w         = 384;
    bb_host_cv_h         = 256;
    bb_host_cur_view     = 0u;
    bb_host_rot_mode     = 0u;
    bb_host_open_gate    = 0u;
#endif
#ifndef Z8_NO_FACE_PRIORITY
    z8_enroll_shared_reset_dormant();
    z8_face_insp_close();
    z8_p0_grid_close();
    z8_p0_direct_reset_dormant();
#endif
}

void z8_af_preset_params(uint32_t preset, uint32_t *out_pol_profile,
                         uint32_t *out_pol_feat, uint32_t *out_b1_feat,
                         uint8_t *out_wave2) {
    uint32_t prof = Z8_POL_PROFILE_BIRD_ANIMAL;
    uint32_t pfm  = Z8_POL_V2_FEAT_ALL;
    uint32_t bfm  = Z8_B1_FEAT_ALL;
    uint8_t  w2   = 1u;
    if (preset == Z8_AF_PRESET_PORTRAIT) {
        prof = Z8_POL_PROFILE_PEOPLE;
        pfm  = Z8_POL_V2_FEAT_ALL;
        bfm  = Z8_B1_FEAT_BIAS_CANCEL | Z8_B1_FEAT_COAST_REFRESH | Z8_B1_FEAT_WAVE2_MBOX;
        w2   = 1u;
    } else if (preset == Z8_AF_PRESET_SPORTS) {
        prof = Z8_POL_PROFILE_FOREGROUND;
        pfm  = Z8_POL_V2_FEAT_ALL;
        bfm  = Z8_B1_FEAT_PART_TIGHTEN | Z8_B1_FEAT_DEPTH_SHRINK |
               Z8_B1_FEAT_BIAS_CANCEL | Z8_B1_FEAT_COAST_REFRESH;
        w2   = 0u;
    } else if (preset == Z8_AF_PRESET_VEHICLE) {
        prof = Z8_POL_PROFILE_VEHICLE;
        pfm  = Z8_POL_V2_FEAT_ALL;
        bfm  = Z8_B1_FEAT_PART_TIGHTEN | Z8_B1_FEAT_DEPTH_SHRINK |
               Z8_B1_FEAT_BIAS_CANCEL | Z8_B1_FEAT_COAST_REFRESH;
        w2   = 0u;
    }
    if (out_pol_profile) *out_pol_profile = prof;
    if (out_pol_feat)    *out_pol_feat    = pfm;
    if (out_b1_feat)     *out_b1_feat     = bfm;
    if (out_wave2)       *out_wave2       = w2;
}

static uint32_t af_cfg_crc(const ExtAfOptCfg *c) {
    uint8_t raw[EXT_AFOPT_CFG_BYTES];
    memcpy(raw, c, sizeof(raw));
    raw[12] = raw[13] = raw[14] = raw[15] = 0u;
    return ext_crc32_ieee(raw, EXT_AFOPT_CFG_BYTES);
}

static uint32_t af_cfg_more_crc(const ExtAfOptCfg *c) {
    uint8_t raw[sizeof(c->crc32) + EXT_AFOPT_FILE_BYTES - EXT_AFOPT_CFG_BYTES - sizeof(c->more_crc)];
    memcpy(raw, &c->crc32, sizeof(c->crc32));
    memcpy(raw + sizeof(c->crc32), (const uint8_t *)c + EXT_AFOPT_CFG_BYTES, sizeof(raw) - sizeof(c->crc32));
    return ext_crc32_ieee(raw, (uint32_t)sizeof(raw));
}

void ext_af_cfg_default(ExtAfOptCfg *c) {
    memset(c, 0, sizeof(*c));
    c->master_on     = 0u; /* Opt-in OFF by default until user enables in menu or SUBJPOL.CFG */
    c->preset        = Z8_AF_PRESET_BIRD;
    c->wave2_on      = 1u;
    c->b1_enabled    = 1u;
    c->c2_hd_mode    = Z8_AF_C2_AUTO;
    c->pol_feat_mask = Z8_POL_V2_FEAT_ALL;
    c->b1_feat_mask  = Z8_B1_FEAT_ALL;
    ext_af_cfg_finalize(c, 0u);
}

void ext_af_cfg_finalize(ExtAfOptCfg *c, uint32_t seq) {
    c->magic      = EXT_AFOPT_CFG_MAGIC;
    c->version    = EXT_AFOPT_CFG_VERSION;
    c->bytes      = EXT_AFOPT_CFG_BYTES;
    c->seq        = seq;
    c->master_on  = c->master_on ? 1u : 0u;
    if (c->preset >= Z8_AF_PRESET_COUNT) c->preset = Z8_AF_PRESET_BIRD;
    c->wave2_on   = c->wave2_on ? 1u : 0u;
    c->b1_enabled = c->b1_enabled ? 1u : 0u;
    c->follow_subject = !!c->follow_subject;
    c->c2_hd_mode = (uint8_t)z8_af_c2_mode(c->c2_hd_mode);
    if (c->bird_af != EXT_AFOPT_BIRD_OFF) c->bird_af = 0u;
    c->pol_feat_mask &= Z8_POL_V2_FEAT_ALL;
    c->b1_feat_mask  &= Z8_AF_UI_MASK;
    memset(c->bird.zero, 0, sizeof(c->bird.zero));
    memset(c->reserved, 0, sizeof(c->reserved));
    c->crc32 = 0u;
    c->crc32 = af_cfg_crc(c);
    c->more_crc = af_cfg_more_crc(c);
}

int ext_af_cfg_read(ExtAfOptCfg *c, uint32_t got) {
    if (!c || got < EXT_AFOPT_CFG_BYTES) return 0;
    if (got < EXT_AFOPT_FILE_BYTES || c->more_crc != af_cfg_more_crc(c)) {
        memset((uint8_t *)c + EXT_AFOPT_CFG_BYTES, 0, EXT_AFOPT_FILE_BYTES - EXT_AFOPT_CFG_BYTES);
        c->more_crc = af_cfg_more_crc(c);
    }
    return ext_af_cfg_valid(c);
}

int ext_af_cfg_valid(const ExtAfOptCfg *c) {
    if (!c) return 0;
    if (c->magic != EXT_AFOPT_CFG_MAGIC || c->version != EXT_AFOPT_CFG_VERSION ||
        c->bytes != EXT_AFOPT_CFG_BYTES) return 0;
    if (c->master_on > 1u || c->preset >= Z8_AF_PRESET_COUNT ||
        c->wave2_on > 1u || c->follow_subject > 1u || c->b1_enabled > 1u ||
        c->c2_hd_mode >= Z8_AF_C2_COUNT || c->bird_af > EXT_AFOPT_BIRD_OFF ||
        c->bird.zero[0] || c->bird.zero[1]) return 0;
    for (uint32_t i = 0u; i < sizeof(c->reserved); ++i)
        if (c->reserved[i] != 0u) return 0;
    return c->crc32 == af_cfg_crc(c);
}
