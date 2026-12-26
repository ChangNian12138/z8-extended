/* SPDX-License-Identifier: GPL-3.0-only
 * Pure hardware-independent session policy engine for Video Dual-Card Recording.
 * Freestanding C11 scalar only: zero writable globals, zero FP/NEON.
 */
#include "vdc_policy.h"

int z8_vdc_is_raw_filetype(uint32_t movie_file_type) {
    return (movie_file_type == 5u || movie_file_type == 6u) ? 1 : 0;
}

int z8_vdc_is_std_filetype(uint32_t movie_file_type) {
    return (movie_file_type >= 1u && movie_file_type <= 4u) ? 1 : 0;
}

void z8_vdc_decide_session(uint32_t rec_mode,
                           uint32_t movie_file_type,
                           const Z8VdcCardInfo *card_info,
                           uint32_t raw_proxy_mode,
                           uint32_t std_video_mode,
                           Z8VdcDecision *out) {
    if (!out) {
        return;
    }

    out->mode           = Z8_VDC_M0_PASSTHROUGH;
    out->block_start    = 0u;
    out->primary_slot   = 0u;
    out->secondary_slot = 1u;
    out->need_4gb_stop  = 0u;
    out->suppress_split = 0u;

    if (card_info) {
        uint32_t pri = (card_info->active_primary_slot == 1u) ? 1u : 0u;
        out->primary_slot   = pri;
        out->secondary_slot = 1u - pri;
    }

    /* Photo-menu Time-lapse video unconditionally passes through as M0. */
    if (rec_mode != 0u || !card_info) {
        return;
    }

    uint32_t pri = out->primary_slot;
    uint32_t sec = out->secondary_slot;

    if (z8_vdc_is_raw_filetype(movie_file_type)) {
        if (raw_proxy_mode == (uint32_t)Z8_VDC_PROXY_PRIMARY) {
            return;
        }
        if (raw_proxy_mode == (uint32_t)Z8_VDC_PROXY_OFF) {
            out->mode = Z8_VDC_M4_PROXY_OFF;
            return;
        }
        if (raw_proxy_mode != (uint32_t)Z8_VDC_PROXY_SECONDARY &&
            raw_proxy_mode != (uint32_t)Z8_VDC_PROXY_BOTH) {
            return;
        }

        uint32_t sec_state = card_info->slot[sec].state;
        if (sec_state == Z8_VDC_CARD_ABSENT) {
            return;
        }
        if (sec_state != Z8_VDC_CARD_READY) {
            out->block_start = 1u;
            return;
        }

        out->mode = (raw_proxy_mode == (uint32_t)Z8_VDC_PROXY_SECONDARY)
                        ? Z8_VDC_M2_PROXY_SUB_ONLY
                        : Z8_VDC_M3_PROXY_BOTH;
        if (card_info->slot[pri].is_exfat == 0u ||
            card_info->slot[sec].is_exfat == 0u) {
            out->need_4gb_stop  = 1u;
            out->suppress_split = 1u;
        }
        return;
    }

    if (z8_vdc_is_std_filetype(movie_file_type)) {
        if (std_video_mode != (uint32_t)Z8_VDC_STD_BOTH) {
            return;
        }

        uint32_t sec_state = card_info->slot[sec].state;
        if (sec_state == Z8_VDC_CARD_ABSENT) {
            return;
        }
        if (sec_state != Z8_VDC_CARD_READY) {
            out->block_start = 1u;
            return;
        }

        out->mode = Z8_VDC_M1_STD_BOTH;
        if (card_info->slot[pri].is_exfat == 0u ||
            card_info->slot[sec].is_exfat == 0u) {
            out->need_4gb_stop  = 1u;
            out->suppress_split = 1u;
        }
        return;
    }
}

int z8_vdc_should_trigger_4gb_stop(uint32_t need_4gb_stop,
                                   uint32_t already_triggered,
                                   uint64_t max_pos_after_write) {
    if (need_4gb_stop == 0u || already_triggered != 0u) {
        return 0;
    }
    return (max_pos_after_write >= Z8_VDC_4GB_SAFE_LIMIT) ? 1 : 0;
}

uint32_t z8_vdc_proxy_chunk_len(uint32_t remaining) {
    return (remaining > Z8_VDC_PROXY_CHUNK_BYTES)
               ? Z8_VDC_PROXY_CHUNK_BYTES
               : remaining;
}
