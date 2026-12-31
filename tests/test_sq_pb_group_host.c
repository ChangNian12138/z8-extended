/* SPDX-License-Identifier: GPL-3.0-only
 * Host ASan+UBSan unit test for S&Q playback fixes in production sq_engine.c:
 * Hook 26 (0x40CFA3D8 ProRes 422 1080p 24/25/30p open), Hook 24 (0x402F3EB8
 * AVC/HEVC FHD ring buffer), Hook 22 (0x40CF9A04 non-CTTS reorder group),
 * and Hook 19 (0x4071AFF0 MoviePlayCfg slow-mo sanitizer).
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "sq_engine.h"
#include "ext_menu.h"
#include "fp_f2_ui.h"

/* Host-test globals required by sq_engine.c & z8_nf_shared.h */
Z8NfControlState z8_nf_host_ctrl;
Z8SqRuntimeState z8_sq_host_state;
uint32_t z8_sq_host_movie_mode = 0u;
uint32_t z8_sq_host_liveview_ok = 0u;
uint32_t z8_sq_host_rec_state = 0u;
uint32_t z8_sq_host_native_orient = 0u;
uint32_t z8_sq_host_portrait_gate = 0u;
uint32_t z8_sq_host_imenu_open = 0u;
uint32_t z8_sq_host_imenu_mode_id = 0u;
uint32_t z8_sq_host_imenu_slot = 0u;
int16_t  z8_sq_host_g1_slot = -1;
uint32_t z8_sq_host_pb_play_codec = 0u;
uint32_t z8_sq_host_pb_mp4_codec = 0u;
uint32_t z8_sq_host_pb_mp4_w = 0u;
uint32_t z8_sq_host_pb_mp4_h = 0u;
uint32_t z8_sq_host_pb_mp4_ctts_state = 0u;

uint32_t z8_sq_host_get_setting(uint32_t setting_id) { (void)setting_id; return 0u; }
void z8_fp_on_key_decode(const uint8_t *raw_body, uint32_t *decoded_words) {
    (void)raw_body; (void)decoded_words;
}
void z8_fp_f2_sync_native_state(void) {}
void z8_ext_save_sq_cfg(void) {}
void sq_native_ui_notify_mode_changed(void) {}

static void reset_env(void) {
    memset(&z8_nf_host_ctrl, 0, sizeof(z8_nf_host_ctrl));
    memset(&z8_sq_host_state, 0, sizeof(z8_sq_host_state));
    z8_sq_host_pb_play_codec = 0u;
    z8_sq_host_pb_mp4_codec = 0u;
    z8_sq_host_pb_mp4_w = 0u;
    z8_sq_host_pb_mp4_h = 0u;
    z8_sq_host_pb_mp4_ctts_state = 0u;
}

static void test_pb_group_matrix(void) {
    /* 1. 120p/100p N-RAW S&Q H.264 proxies (IPPP: 'stss' only -> ctts_state == 1):
     *    stock planner returns 3 (with upper byte 0x0403 from lsr 0x04030101 >> 16) -> must become 1. */
    assert(sq_pb_group_resolve(3u, 0u, 0u, 0u, 1920u, 1080u, 1u) == 1u);
    assert(sq_pb_group_resolve(0x0403u, 0u, 0u, 0u, 1920u, 1080u, 1u) == 1u);

    /* 2. All-I H.264 without 'ctts'/'stss' (ctts_state == 0) with valid dimensions -> 1. */
    assert(sq_pb_group_resolve(3u, 0u, 0u, 0u, 1920u, 1080u, 0u) == 1u);

    /* 3. B-frame H.264 clips ('ctts' + 'stss' present -> ctts_state == 2):
     *    N-RAW 60->30, H.264 60->30, ProRes RAW 60->30, and all stock 1080p <=60p AVC -> keep 3! */
    assert(sq_pb_group_resolve(3u, 0u, 0u, 0u, 1920u, 1080u, 2u) == 3u);
    assert(sq_pb_group_resolve(0x0403u, 0u, 0u, 0u, 1920u, 1080u, 2u) == 3u);

    /* 4. Unopened / closed MP4 info (width==0 or height==0 after 0x40CFB470 memset) -> fail-safe keep 3. */
    assert(sq_pb_group_resolve(3u, 0u, 0u, 0u, 0u, 0u, 0u) == 3u);
    assert(sq_pb_group_resolve(3u, 0u, 0u, 0u, 1920u, 0u, 1u) == 3u);
    assert(sq_pb_group_resolve(3u, 0u, 0u, 0u, 0u, 1080u, 1u) == 3u);

    /* 5. Non-AVC codecs (HEVC play_codec=1 or mp4_codec=1, ProRes=2/3, N-RAW=4) -> untouched. */
    assert(sq_pb_group_resolve(3u, 0u, 1u, 0u, 1920u, 1080u, 1u) == 3u);
    assert(sq_pb_group_resolve(3u, 0u, 0u, 1u, 1920u, 1080u, 1u) == 3u);
    assert(sq_pb_group_resolve(1u, 0u, 1u, 1u, 3840u, 2160u, 1u) == 1u);
    assert(sq_pb_group_resolve(0u, 0u, 2u, 2u, 3840u, 2160u, 0u) == 0u);

    /* 6. Non-3 stock groups (0, 1, 4) -> untouched even on non-ctts AVC. */
    assert(sq_pb_group_resolve(0u, 0u, 0u, 0u, 1920u, 1080u, 1u) == 0u);
    assert(sq_pb_group_resolve(1u, 0u, 0u, 0u, 1920u, 1080u, 1u) == 1u);
    assert(sq_pb_group_resolve(0x04030101u, 0u, 0u, 0u, 1920u, 1080u, 1u) == 1u);
    assert(sq_pb_group_resolve(4u, 0u, 0u, 0u, 1920u, 1080u, 1u) == 4u);

    /* 7. SAFE.FLAG bypass -> 100% stock passthrough (keep 3). */
    assert(sq_pb_group_resolve(3u, 1u, 0u, 0u, 1920u, 1080u, 1u) == 3u);
    assert(sq_pb_group_resolve(0x0403u, 1u, 0u, 0u, 1920u, 1080u, 1u) == 3u);
}

static void test_hook22_wrapper(void) {
    /* Zero-state uninitialized control block falls back to stock passthrough. */
    reset_env();
    z8_sq_host_pb_play_codec = 0u;
    z8_sq_host_pb_mp4_codec = 0u;
    z8_sq_host_pb_mp4_w = 1920u;
    z8_sq_host_pb_mp4_h = 1080u;
    z8_sq_host_pb_mp4_ctts_state = 1u;
    assert(sq_on_pb_group_fix(0x0403u) == 3u);

    /* Works even when S&Q recording master switch is OFF (0), since already-recorded clips must play! */
    z8_nf_host_ctrl.magic = Z8_NF_CTRL_MAGIC;
    assert(sq_on_pb_group_fix(0x0403u) == 1u);

    /* B-frame clip keeps group 3 */
    z8_sq_host_pb_mp4_ctts_state = 2u;
    assert(sq_on_pb_group_fix(0x0403u) == 3u);

    /* SAFE.FLAG forces pure stock passthrough */
    z8_sq_host_pb_mp4_ctts_state = 1u;
    z8_nf_host_ctrl.safe_bypass = 1u;
    assert(sq_on_pb_group_fix(0x0403u) == 3u);
}

static void test_hook19_cfg_fix(void) {
    uint8_t cfg[0x30];
    memset(cfg, 0, sizeof(cfg));
    cfg[0x04] = 1u; /* HEVC */
    cfg[0x08] = 1u; /* 4K */
    cfg[0x0C] = 7u; /* Slow 30p */
    cfg[0x18] = 2u; /* 10-bit */
    cfg[0x28] = 1u; /* is_slow */

    /* Zero-state uninitialized control block leaves cfg untouched. */
    reset_env();
    sq_on_pb_cfg_fix(cfg);
    assert(cfg[0x0C] == 7u && cfg[0x28] == 1u);

    /* Initialized active control block normalizes non-1080p-8b-H264 slow-mo. */
    z8_nf_host_ctrl.magic = Z8_NF_CTRL_MAGIC;
    sq_on_pb_cfg_fix(cfg);
    assert(cfg[0x0C] == 2u && cfg[0x28] == 0u);

    /* Stock 1080p 8-bit H.264 slow-mo untouched */
    memset(cfg, 0, sizeof(cfg));
    cfg[0x04] = 0u; cfg[0x08] = 2u; cfg[0x0C] = 7u; cfg[0x18] = 1u; cfg[0x28] = 1u;
    sq_on_pb_cfg_fix(cfg);
    assert(cfg[0x0C] == 7u && cfg[0x28] == 1u);
}

static void test_playback_ring(void) {
    const uint32_t avc_small   = 10500096u; /* 28 Mbps FHD 24/25/30p AVC */
    const uint32_t hevc8_small = 16875520u; /* 45 Mbps FHD 24/25/30p HEVC 8-bit */
    const uint32_t hevc10_small = 21000192u; /* 56 Mbps FHD 24/25/30p HEVC 10-bit */
    const uint32_t avc24[4]    = {0, 0, 2, 6};
    const uint32_t hevc8_25[4] = {1, 0, 2, 5};
    const uint32_t hevc10_30[4] = {1, 1, 2, 4};

    /* Zero-state uninitialized control block (magic == 0) must fall back to stock
     * and must NOT double HEVC 10-bit or raise AVC/HEVC 8-bit buffers. */
    reset_env();
    assert(sq_pb_ring_bytes(avc24, avc_small) == avc_small);
    assert(sq_pb_ring_bytes(hevc8_25, hevc8_small) == hevc8_small);
    assert(sq_pb_ring_bytes(hevc10_30, hevc10_small) == hevc10_small);

    /* Initialized active control block enables the FHD 24/25/30p ring floor. */
    reset_env();
    z8_nf_host_ctrl.magic = Z8_NF_CTRL_MAGIC;

    for (uint32_t codec = 0; codec < 3; ++codec)
    for (uint32_t depth = 0; depth < 2; ++depth)
    for (uint32_t size = 0; size < 4; ++size)
    for (uint32_t rate = 0; rate < 10; ++rate) {
        const uint32_t plan[4] = {codec, depth, size, rate};
        int fhd_low_fps = (size == 2u && rate >= 4u && rate <= 6u);
        uint32_t target = 0u;
        if (fhd_low_fps) {
            if (codec == 0u && depth == 0u) target = 21000192u;
            else if (codec == 1u && depth == 0u) target = 33751040u;
            else if (codec == 1u && depth == 1u) target = 42000384u;
        }
        assert(sq_pb_ring_bytes(plan, avc_small) ==
               (target && avc_small < target ? target : avc_small));
        assert(sq_pb_ring_bytes(plan, hevc8_small) ==
               (target && hevc8_small < target ? target : hevc8_small));
        assert(sq_pb_ring_bytes(plan, hevc10_small) ==
               (target && hevc10_small < target ? target : hevc10_small));
        assert(sq_pb_ring_bytes(plan, 0u) == 0u);
        assert(sq_pb_ring_bytes(plan, 45000704u) == 45000704u);
    }

    /* Two 60-frame GOPs from a 120 -> 24p AVC proxy, plus initial headers. */
    const uint32_t avc_needed = 5532535u + 5302853u + 24u + 4u + 12u;
    assert(avc_needed > avc_small && avc_needed <= sq_pb_ring_bytes(avc24, avc_small));

    /* Two 60-frame GOPs from 180 Mbps HEVC 8-bit 120p -> 25/30p (22.5 MB peak). */
    const uint32_t hevc8_needed = 22522500u;
    assert(hevc8_needed > hevc8_small && hevc8_needed <= sq_pb_ring_bytes(hevc8_25, hevc8_small));

    /* Two 60-frame GOPs from 225 Mbps HEVC 10-bit 120p -> 24/30p (28.15 MB peak). */
    const uint32_t hevc10_needed = 28153125u;
    assert(hevc10_needed > hevc10_small && hevc10_needed <= sq_pb_ring_bytes(hevc10_30, hevc10_small));

    /* Normal video (e.g. 4K or FHD 60p) keeps stock buffer untouched. */
    const uint32_t normal_4k[4] = {1, 1, 1, 4};
    const uint32_t normal_fhd60[4] = {1, 1, 2, 2};
    assert(sq_pb_ring_bytes(normal_4k, hevc10_small) == hevc10_small);
    assert(sq_pb_ring_bytes(normal_fhd60, hevc10_small) == hevc10_small);

    /* Low-memory path (stock_bytes == 0) never inflates an unavailable pool. */
    assert(sq_pb_ring_bytes(avc24, 0u) == 0u);
    assert(sq_pb_ring_bytes(hevc8_25, 0u) == 0u);
    assert(sq_pb_ring_bytes(hevc10_30, 0u) == 0u);

    /* Explicit SAFE.FLAG forces pure stock passthrough for all codecs. */
    z8_nf_host_ctrl.safe_bypass = 1u;
    assert(sq_pb_ring_bytes(avc24, avc_small) == avc_small);
    assert(sq_pb_ring_bytes(hevc8_25, hevc8_small) == hevc8_small);
    assert(sq_pb_ring_bytes(hevc10_30, hevc10_small) == hevc10_small);
}

static void test_prores_1080p_fps(void) {
    /* Zero-state uninitialized control block (magic == 0) keeps stock 0x63 whitelist. */
    reset_env();
    assert(sq_pb_prores_1080p_fps(0u) == 0);
    assert(sq_pb_prores_1080p_fps(1u) == 1);
    assert(sq_pb_prores_1080p_fps(2u) == -1);
    assert(sq_pb_prores_1080p_fps(3u) == -1);
    assert(sq_pb_prores_1080p_fps(4u) == -1);
    assert(sq_pb_prores_1080p_fps(5u) == 6);
    assert(sq_pb_prores_1080p_fps(6u) == 5);
    assert(sq_pb_prores_1080p_fps(7u) == -1);

    /* Normal operation with initialized control block: all 7 fps_id values
     * (60/50/30/25/24/120/100p) map via Nikon's full 0x42AB2B80 table. */
    reset_env();
    z8_nf_host_ctrl.magic = Z8_NF_CTRL_MAGIC;
    static const int32_t k_expected[7] = { 0, 1, 2, 3, 4, 6, 5 };
    for (uint32_t id = 0u; id < 7u; ++id) {
        assert(sq_pb_prores_1080p_fps(id) == k_expected[id]);
    }
    /* Out-of-range fps_id values remain rejected. */
    assert(sq_pb_prores_1080p_fps(7u) == -1);
    assert(sq_pb_prores_1080p_fps(8u) == -1);
    assert(sq_pb_prores_1080p_fps(0xFFu) == -1);
    assert(sq_pb_prores_1080p_fps(UINT32_MAX) == -1);

    /* Explicit SAFE.FLAG restores stock 0x63 whitelist (only 60/50/120/100p accepted). */
    z8_nf_host_ctrl.safe_bypass = 1u;
    assert(sq_pb_prores_1080p_fps(0u) == 0);
    assert(sq_pb_prores_1080p_fps(1u) == 1);
    assert(sq_pb_prores_1080p_fps(2u) == -1);
    assert(sq_pb_prores_1080p_fps(3u) == -1);
    assert(sq_pb_prores_1080p_fps(4u) == -1);
    assert(sq_pb_prores_1080p_fps(5u) == 6);
    assert(sq_pb_prores_1080p_fps(6u) == 5);
    assert(sq_pb_prores_1080p_fps(7u) == -1);
}

int main(void) {
    test_playback_ring();
    test_prores_1080p_fps();
    test_pb_group_matrix();
    test_hook22_wrapper();
    test_hook19_cfg_fix();
    printf("PASS: test_sq_pb_group_host (Hook 26 ProRes 1080p + Hook 24 ring + Hook 22 + Hook 19 + SAFE.FLAG)\n");
    return 0;
}
