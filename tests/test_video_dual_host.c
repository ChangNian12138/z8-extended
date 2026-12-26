/* SPDX-License-Identifier: GPL-3.0-only
 * Host ASan+UBSan Unit Tests for Video Dual-Card Recording (video-dual-card).
 *
 * Task 1 coverage:
 *   1. Shared DRAM ABI sizes/offsets and z8_vdc_state() host accessor.
 *   2. MovieFileType classification (Category 1 RAW 5..6 vs Category 2 Std 1..4).
 *   3. Photo-menu Time-lapse bypass (rec_mode != 0) regardless of secondary card state.
 *   4. Full truth table for both primary slots (0 and 1) when both cards are ready.
 *   5. Secondary card absent (state == 1) silent fallback to M0, preserving M4 (OFF).
 *   6. Secondary card inserted but unusable (state 0, 2, 3, 4) blocking only when required.
 *   7. FAT32 4 GB stop & split suppression when either card has is_exfat == 0.
 *   8. 4 GB stop threshold edge cases & 256 KiB proxy chunk sizing.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "z8_video_dual.h"
#include "vdc_policy.h"

/* Host backing global required by z8_video_dual.h under V71R7_HOST_TEST */
Z8VideoDualState z8_vdc_host_state;

static Z8VdcCardInfo make_cards(uint32_t primary_slot,
                                uint32_t pri_state, uint32_t pri_exfat,
                                uint32_t sec_state, uint32_t sec_exfat) {
    Z8VdcCardInfo ci;
    memset(&ci, 0, sizeof(ci));
    ci.valid = 1u;
    ci.active_primary_slot = primary_slot;
    uint32_t pri = (primary_slot == 1u) ? 1u : 0u;
    uint32_t sec = 1u - pri;
    ci.slot[pri].state = pri_state;
    ci.slot[pri].is_exfat = pri_exfat;
    ci.slot[pri].free_bytes = UINT64_C(64) * 1024u * 1024u * 1024u;
    ci.slot[sec].state = sec_state;
    ci.slot[sec].is_exfat = sec_exfat;
    ci.slot[sec].free_bytes = UINT64_C(64) * 1024u * 1024u * 1024u;
    ci.both_non_zero = (pri_state != 0u && sec_state != 0u) ? 1u : 0u;
    return ci;
}

static void test_abi_and_accessor(void) {
    memset(&z8_vdc_host_state, 0, sizeof(z8_vdc_host_state));
    Z8VideoDualState *st = z8_vdc_state();
    assert(st == &z8_vdc_host_state);
    st->magic = Z8_VDC_MAGIC;
    st->raw_proxy_mode = Z8_VDC_PROXY_BOTH;
    st->std_video_mode = Z8_VDC_STD_BOTH;
    assert(z8_vdc_host_state.magic == UINT32_C(0x31434456));
    assert(z8_vdc_host_state.raw_proxy_mode == 2u);
    assert(z8_vdc_host_state.std_video_mode == 1u);
}

static void test_filetype_classification(void) {
    /* Category 1: RAW (ProRes RAW HQ = 5, N-RAW = 6) */
    assert(z8_vdc_is_raw_filetype(5u) == 1);
    assert(z8_vdc_is_std_filetype(5u) == 0);
    assert(z8_vdc_is_raw_filetype(6u) == 1);
    assert(z8_vdc_is_std_filetype(6u) == 0);

    /* Category 2: Standard Video (H.264 = 1, H.265 8-bit = 2, H.265 10-bit = 3, ProRes 422 HQ = 4) */
    for (uint32_t t = 1u; t <= 4u; ++t) {
        assert(z8_vdc_is_raw_filetype(t) == 0);
        assert(z8_vdc_is_std_filetype(t) == 1);
    }

    /* Unknown / out-of-range types */
    assert(z8_vdc_is_raw_filetype(0u) == 0);
    assert(z8_vdc_is_std_filetype(0u) == 0);
    assert(z8_vdc_is_raw_filetype(7u) == 0);
    assert(z8_vdc_is_std_filetype(7u) == 0);
    assert(z8_vdc_is_raw_filetype(99u) == 0);
    assert(z8_vdc_is_std_filetype(99u) == 0);
}

static void test_timelapse_bypass(void) {
    const uint32_t bad_states[] = { 0u, 1u, 2u, 3u, 4u, 5u };
    for (uint32_t rec_mode = 1u; rec_mode <= 2u; ++rec_mode) {
        for (size_t i = 0; i < sizeof(bad_states) / sizeof(bad_states[0]); ++i) {
            Z8VdcCardInfo ci = make_cards(0u, Z8_VDC_CARD_READY, 1u, bad_states[i], 0u);
            for (uint32_t ft = 1u; ft <= 6u; ++ft) {
                for (uint32_t rp = 0u; rp <= 3u; ++rp) {
                    for (uint32_t sm = 0u; sm <= 1u; ++sm) {
                        Z8VdcDecision d;
                        z8_vdc_decide_session(rec_mode, ft, &ci, rp, sm, &d);
                        assert(d.mode == Z8_VDC_M0_PASSTHROUGH);
                        assert(d.block_start == 0u);
                        assert(d.need_4gb_stop == 0u);
                        assert(d.suppress_split == 0u);
                    }
                }
            }
        }
    }
}

static void test_truth_table_both_ready(void) {
    for (uint32_t pri = 0u; pri <= 1u; ++pri) {
        Z8VdcCardInfo ci = make_cards(pri, Z8_VDC_CARD_READY, 1u, Z8_VDC_CARD_READY, 1u);
        for (uint32_t ft = 1u; ft <= 6u; ++ft) {
            for (uint32_t rp = 0u; rp <= 3u; ++rp) {
                for (uint32_t sm = 0u; sm <= 1u; ++sm) {
                    Z8VdcDecision d;
                    z8_vdc_decide_session(0u, ft, &ci, rp, sm, &d);
                    assert(d.primary_slot == pri);
                    assert(d.secondary_slot == 1u - pri);
                    assert(d.block_start == 0u);
                    assert(d.need_4gb_stop == 0u);
                    assert(d.suppress_split == 0u);

                    uint32_t expected_mode = Z8_VDC_M0_PASSTHROUGH;
                    if (ft >= 5u && ft <= 6u) {
                        if (rp == Z8_VDC_PROXY_PRIMARY)        expected_mode = Z8_VDC_M0_PASSTHROUGH;
                        else if (rp == Z8_VDC_PROXY_SECONDARY) expected_mode = Z8_VDC_M2_PROXY_SUB_ONLY;
                        else if (rp == Z8_VDC_PROXY_BOTH)      expected_mode = Z8_VDC_M3_PROXY_BOTH;
                        else if (rp == Z8_VDC_PROXY_OFF)       expected_mode = Z8_VDC_M4_PROXY_OFF;
                    } else {
                        expected_mode = (sm == Z8_VDC_STD_BOTH)
                                            ? Z8_VDC_M1_STD_BOTH
                                            : Z8_VDC_M0_PASSTHROUGH;
                    }
                    assert(d.mode == expected_mode);
                }
            }
        }
    }
}

static void test_secondary_absent_silent_fallback(void) {
    for (uint32_t pri = 0u; pri <= 1u; ++pri) {
        Z8VdcCardInfo ci = make_cards(pri, Z8_VDC_CARD_READY, 1u, Z8_VDC_CARD_ABSENT, 0u);

        /* Category 2: Std BOTH silently falls back to M0 */
        for (uint32_t ft = 1u; ft <= 4u; ++ft) {
            Z8VdcDecision d;
            z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_BOTH, Z8_VDC_STD_BOTH, &d);
            assert(d.mode == Z8_VDC_M0_PASSTHROUGH);
            assert(d.block_start == 0u);
            assert(d.need_4gb_stop == 0u);
            assert(d.suppress_split == 0u);
        }

        /* Category 1: SECONDARY/BOTH fall back to M0, while OFF stays M4 */
        for (uint32_t ft = 5u; ft <= 6u; ++ft) {
            Z8VdcDecision d;

            z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_SECONDARY, Z8_VDC_STD_BOTH, &d);
            assert(d.mode == Z8_VDC_M0_PASSTHROUGH);
            assert(d.block_start == 0u);

            z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_BOTH, Z8_VDC_STD_BOTH, &d);
            assert(d.mode == Z8_VDC_M0_PASSTHROUGH);
            assert(d.block_start == 0u);

            z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_PRIMARY, Z8_VDC_STD_BOTH, &d);
            assert(d.mode == Z8_VDC_M0_PASSTHROUGH);
            assert(d.block_start == 0u);

            z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_OFF, Z8_VDC_STD_BOTH, &d);
            assert(d.mode == Z8_VDC_M4_PROXY_OFF);
            assert(d.block_start == 0u);
        }
    }
}

static void test_secondary_inserted_unusable_blocks(void) {
    const uint32_t unusable_states[] = { 0u, 2u, 3u, 4u };
    for (size_t i = 0; i < sizeof(unusable_states) / sizeof(unusable_states[0]); ++i) {
        for (uint32_t pri = 0u; pri <= 1u; ++pri) {
            Z8VdcCardInfo ci = make_cards(pri, Z8_VDC_CARD_READY, 1u, unusable_states[i], 1u);

            /* Category 2: BOTH blocks, PRIMARY does not */
            for (uint32_t ft = 1u; ft <= 4u; ++ft) {
                Z8VdcDecision d;
                z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_PRIMARY, Z8_VDC_STD_BOTH, &d);
                assert(d.block_start == 1u);

                z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_BOTH, Z8_VDC_STD_PRIMARY, &d);
                assert(d.block_start == 0u);
                assert(d.mode == Z8_VDC_M0_PASSTHROUGH);
            }

            /* Category 1: SECONDARY/BOTH block, PRIMARY/OFF do not */
            for (uint32_t ft = 5u; ft <= 6u; ++ft) {
                Z8VdcDecision d;
                z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_SECONDARY, Z8_VDC_STD_PRIMARY, &d);
                assert(d.block_start == 1u);

                z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_BOTH, Z8_VDC_STD_PRIMARY, &d);
                assert(d.block_start == 1u);

                z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_PRIMARY, Z8_VDC_STD_BOTH, &d);
                assert(d.block_start == 0u);
                assert(d.mode == Z8_VDC_M0_PASSTHROUGH);

                z8_vdc_decide_session(0u, ft, &ci, Z8_VDC_PROXY_OFF, Z8_VDC_STD_BOTH, &d);
                assert(d.block_start == 0u);
                assert(d.mode == Z8_VDC_M4_PROXY_OFF);
            }
        }
    }
}

static void test_fat32_4gb_flag_either_card(void) {
    /* Review Focus #1: primary FAT32 + secondary exFAT, vice versa, both FAT32, both exFAT */
    struct {
        uint32_t pri_exfat;
        uint32_t sec_exfat;
        uint32_t expect_flag;
    } cases[] = {
        { 0u, 1u, 1u },
        { 1u, 0u, 1u },
        { 0u, 0u, 1u },
        { 1u, 1u, 0u }
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        Z8VdcCardInfo ci = make_cards(0u, Z8_VDC_CARD_READY, cases[i].pri_exfat,
                                      Z8_VDC_CARD_READY, cases[i].sec_exfat);
        Z8VdcDecision d;
        z8_vdc_decide_session(0u, 3u, &ci, Z8_VDC_PROXY_PRIMARY, Z8_VDC_STD_BOTH, &d);
        assert(d.mode == Z8_VDC_M1_STD_BOTH);
        assert(d.block_start == 0u);
        assert(d.need_4gb_stop == cases[i].expect_flag);
        assert(d.suppress_split == cases[i].expect_flag);
    }
}

static void test_4gb_threshold_and_chunking(void) {
    /* 4 GB threshold checks */
    assert(z8_vdc_should_trigger_4gb_stop(0u, 0u, Z8_VDC_4GB_SAFE_LIMIT) == 0);
    assert(z8_vdc_should_trigger_4gb_stop(1u, 0u, 0u) == 0);
    assert(z8_vdc_should_trigger_4gb_stop(1u, 0u, Z8_VDC_4GB_SAFE_LIMIT - 1u) == 0);
    assert(z8_vdc_should_trigger_4gb_stop(1u, 0u, Z8_VDC_4GB_SAFE_LIMIT) == 1);
    assert(z8_vdc_should_trigger_4gb_stop(1u, 0u, Z8_VDC_4GB_SAFE_LIMIT + 4096u) == 1);
    assert(z8_vdc_should_trigger_4gb_stop(1u, 1u, Z8_VDC_4GB_SAFE_LIMIT) == 0);
    assert(z8_vdc_should_trigger_4gb_stop(1u, 1u, Z8_VDC_4GB_SAFE_LIMIT + 1000000u) == 0);

    /* 256 KiB proxy chunk sizing */
    assert(z8_vdc_proxy_chunk_len(0u) == 0u);
    assert(z8_vdc_proxy_chunk_len(17u) == 17u);
    assert(z8_vdc_proxy_chunk_len(262143u) == 262143u);
    assert(z8_vdc_proxy_chunk_len(262144u) == 262144u);
    assert(z8_vdc_proxy_chunk_len(262145u) == 262144u);
    assert(z8_vdc_proxy_chunk_len(600u * 1024u) == 262144u);
}

int main(void) {
    test_abi_and_accessor();
    test_filetype_classification();
    test_timelapse_bypass();
    test_truth_table_both_ready();
    test_secondary_absent_silent_fallback();
    test_secondary_inserted_unusable_blocks();
    test_fat32_4gb_flag_either_card();
    test_4gb_threshold_and_chunking();
    printf("PASS: test_video_dual_host (Task 1 policy & ABI)\n");
    return 0;
}
