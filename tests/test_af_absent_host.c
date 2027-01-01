/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <string.h>
#include "z8_ai_ui_abi.h"
#include "z8_pbface.h"
#include "fp_f2_ui.h"
#include "z8_subject_policy_v2_abi.h"
#include "z8_af_b1_abi.h"

Z8AiUiState z8_ai_ui_host_state;

int main(void) {
    /* A missing face module can neither intercept a key nor claim playback. */
    uint32_t decoded[4] = {7, 8, 9, 10};
    const uint32_t keys[4] = {7, 8, 9, 10};
    z8_fp_on_key_decode(NULL, decoded);
    assert(memcmp(decoded, keys, sizeof(keys)) == 0);
    assert(!z8_pbf_bind(NULL));
    assert(!z8_pbf_try_auto_open(NULL, 1, 2));
    assert(!z8_pbf_advance(NULL, 1, 2, 3, 4));
    assert(!z8_p0_direct_is_active());
    assert(!z8_p0_direct_poll(NULL, 1, 0, NULL));
    assert(z8_ai_hud_status() == Z8_AI_HUD_NONE);
    assert(!fp_f2_lookup_text(1, 2, NULL, NULL));

    uint32_t profile = ~0u, pol = ~0u, b1 = ~0u;
    uint8_t wave = 255;
    z8_af_preset_params(Z8_AF_PRESET_PORTRAIT, &profile, &pol, &b1, &wave);
#ifdef Z8_NO_AI_AF
    assert(profile == Z8_POL_PROFILE_STOCK && !pol && !b1 && !wave);
#else
    assert(profile == Z8_POL_PROFILE_PEOPLE && pol && b1 && wave);
    z8_ai_ui_ensure_init();
    assert(z8_ai_ui_host_state.magic == Z8_AI_UI_STATE_MAGIC);
    assert(!z8_ai_ui_host_state.af_master_on);
    z8_ai_ui_host_state.af_master_on = 1;
    z8_ai_ui_ensure_init();
    assert(z8_ai_ui_host_state.af_master_on);
    z8_ai_ui_reset_dormant();
    assert(!z8_ai_ui_host_state.af_master_on);
    ExtAfOptCfg cfg;
    ext_af_cfg_default(&cfg);
    assert(ext_af_cfg_valid(&cfg));
    cfg.preset = Z8_AF_PRESET_PORTRAIT;
    ext_af_cfg_finalize(&cfg, 15);
    assert(ext_af_cfg_valid(&cfg) && cfg.seq == 15);
    cfg.seq++;
    assert(!ext_af_cfg_valid(&cfg));
#endif
    return 0;
}
