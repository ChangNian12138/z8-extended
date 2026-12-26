/* SPDX-License-Identifier: GPL-3.0-only
 * Dual-Card DCF Lifecycle and MovieFileOps Mirror Engine for Nikon Z8 C3.11.
 *
 * Freestanding C11 scalar only:
 *   - Zero writable globals (.data/.bss).
 *   - Zero FP/NEON instructions (-mgeneral-regs-only safe).
 *   - Zero libc calls (explicit field resets).
 */
#include "vdc_engine.h"

#define VDC_DCF_TYPE_PROXY_MP4 UINT32_C(7)

static int vdc_dcf_ok(int rc) {
    return ((uint32_t)rc == Z8_VDC_DCF_OK) ? 1 : 0;
}

static void vdc_reset_session(Z8VdcSessionState *s) {
    s->active             = 0u;
    s->mode               = (uint32_t)Z8_VDC_M0_PASSTHROUGH;
    s->movie_file_type    = 0u;
    s->primary_slot       = 0u;
    s->secondary_slot     = 0u;
    s->need_4gb_stop      = 0u;
    s->suppress_split     = 0u;
    s->stop_4gb_triggered = 0u;
    s->sec_dcf_id         = 0u;
    s->sec_dcf_type       = 0u;
    s->sec_open           = 0u;
    s->sec_closed         = 0u;
    s->primary_failed     = 0u;
    s->secondary_failed   = 0u;
    s->target_fd          = Z8_VDC_FD_UNSET;
    s->virtual_null_fd    = 0u;
    s->sec_dcf_handle     = 0u;
    s->sec_cur_pos        = 0u;
    s->sec_max_pos        = 0u;
    s->sec_bytes_written  = 0u;
    s->reserved[0]        = 0u; /* open_seq counter within active session */
    s->reserved[1]        = 0u; /* pri_cur_pos (saturating u32 for M2/M3 RAW 4 GB) */
    s->reserved[2]        = 0u; /* pri_max_pos (saturating u32 for M2/M3 RAW 4 GB) */
    s->reserved[3]        = 0u;
}

static int vdc_is_passthrough(const Z8VideoDualState *st) {
    if (!st || !st->session.active ||
        st->session.mode == (uint32_t)Z8_VDC_M0_PASSTHROUGH) {
        return 1;
    }
    return 0;
}

static int vdc_is_target_fd(const Z8VideoDualState *st, int fd) {
    if (vdc_is_passthrough(st) || fd < 0) {
        return 0;
    }
    if (st->session.target_fd == Z8_VDC_FD_UNSET) {
        return 0;
    }
    return ((uint32_t)fd == st->session.target_fd) ? 1 : 0;
}

static int vdc_track_primary_4gb(const Z8VideoDualState *st) {
    if (!st || !st->session.active || st->session.need_4gb_stop == 0u) {
        return 0;
    }
    return (st->session.mode == (uint32_t)Z8_VDC_M2_PROXY_SUB_ONLY ||
            st->session.mode == (uint32_t)Z8_VDC_M3_PROXY_BOTH)
               ? 1
               : 0;
}

static uint32_t vdc_sat_u32(uint64_t val) {
    return (val > (uint64_t)UINT32_MAX) ? UINT32_MAX : (uint32_t)val;
}

static uint64_t vdc_apply_seek_offset(uint64_t base, int64_t off) {
    if (off >= 0) {
        return base + (uint64_t)off;
    }
    uint64_t mag = (uint64_t)(-(off + 1)) + 1u;
    return (mag >= base) ? 0u : (base - mag);
}

static void vdc_maybe_trigger_4gb_stop_pos(Z8VideoDualState *st,
                                           const Z8VdcOps *ops,
                                           uint64_t max_pos) {
    if (z8_vdc_should_trigger_4gb_stop(st->session.need_4gb_stop,
                                       st->session.stop_4gb_triggered,
                                       max_pos)) {
        st->session.stop_4gb_triggered = 1u;
        st->diag_4gb_stops++;
        if (ops->trigger_normal_stop) {
            ops->trigger_normal_stop();
        }
    }
}

static void vdc_maybe_trigger_4gb_stop(Z8VideoDualState *st, const Z8VdcOps *ops) {
    vdc_maybe_trigger_4gb_stop_pos(st, ops, st->session.sec_max_pos);
}

static int vdc_write_secondary(Z8VideoDualState *st,
                               const Z8VdcOps *ops,
                               const void *buf,
                               uint32_t len,
                               int use_chunking,
                               uint32_t *out_written) {
    if (st->session.secondary_failed != 0u ||
        st->session.sec_open == 0u ||
        st->session.sec_dcf_handle == 0u ||
        !ops->dcf_write) {
        st->session.secondary_failed = 1u;
        st->diag_secondary_errors++;
        st->diag_last_error = Z8_VDC_ERR_SEC_STATE;
        if (out_written) {
            *out_written = 0u;
        }
        return -1;
    }

    if (len == 0u) {
        if (out_written) {
            *out_written = 0u;
        }
        return 0;
    }

    const uint8_t *src = (const uint8_t *)buf;
    uint32_t remaining = len;
    uint32_t total = 0u;

    while (remaining > 0u) {
        uint32_t slice = use_chunking ? z8_vdc_proxy_chunk_len(remaining) : remaining;
        uint32_t chunk_written = 0u;
        int drc = ops->dcf_write((void *)st->session.sec_dcf_handle,
                                 src + total,
                                 slice,
                                 &chunk_written);
        if (!vdc_dcf_ok(drc) || chunk_written < slice) {
            uint32_t actual = (chunk_written <= slice) ? chunk_written : slice;
            if (actual > 0u) {
                total += actual;
                st->session.sec_cur_pos += (uint64_t)actual;
                st->session.sec_bytes_written += (uint64_t)actual;
                if (st->session.sec_cur_pos > st->session.sec_max_pos) {
                    st->session.sec_max_pos = st->session.sec_cur_pos;
                }
            }
            st->session.secondary_failed = 1u;
            st->diag_secondary_errors++;
            st->diag_last_error = !vdc_dcf_ok(drc) ? (uint32_t)drc : Z8_VDC_ERR_PARTIAL_WR;
            if (out_written) {
                *out_written = total;
            }
            return -1;
        }

        total += slice;
        remaining -= slice;
        st->session.sec_cur_pos += (uint64_t)slice;
        st->session.sec_bytes_written += (uint64_t)slice;
        if (st->session.sec_cur_pos > st->session.sec_max_pos) {
            st->session.sec_max_pos = st->session.sec_cur_pos;
        }
    }

    if (out_written) {
        *out_written = total;
    }
    return 0;
}

static int vdc_seek_secondary(Z8VideoDualState *st,
                              const Z8VdcOps *ops,
                              int64_t off,
                              uint32_t whence) {
    if (st->session.secondary_failed != 0u ||
        st->session.sec_open == 0u ||
        st->session.sec_dcf_handle == 0u ||
        !ops->dcf_seek) {
        st->session.secondary_failed = 1u;
        st->diag_secondary_errors++;
        st->diag_last_error = Z8_VDC_ERR_SEC_STATE;
        return -1;
    }

    int64_t new_pos = -1;
    int drc = ops->dcf_seek((void *)st->session.sec_dcf_handle, off, whence, &new_pos);
    if (drc != 0) {
        st->session.secondary_failed = 1u;
        st->diag_secondary_errors++;
        st->diag_last_error = (uint32_t)drc;
        return -1;
    }

    if (new_pos >= 0) {
        st->session.sec_cur_pos = (uint64_t)new_pos;
    } else if (whence == 0u) {
        st->session.sec_cur_pos = (off >= 0) ? (uint64_t)off : 0u;
    } else if (whence == 1u) {
        st->session.sec_cur_pos = vdc_apply_seek_offset(st->session.sec_cur_pos, off);
    } else if (whence == 2u) {
        st->session.sec_cur_pos = vdc_apply_seek_offset(st->session.sec_max_pos, off);
    }

    return 0;
}

int z8_vdc_prepare_impl(Z8VideoDualState *st,
                        const Z8VdcOps *ops,
                        void *prep_arg,
                        uint32_t movie_file_type,
                        const Z8VdcCardInfo *card_info,
                        uint32_t *io_file_count) {
    if (!ops) {
        return 0;
    }
    if (!st) {
        return ops->stock_prepare ? ops->stock_prepare(prep_arg) : 0;
    }

    /* Ensure header magic/version while preserving config mirror & diag counters */
    if (st->magic != Z8_VDC_MAGIC) {
        st->magic   = Z8_VDC_MAGIC;
        st->version = Z8_VDC_VERSION;
        if (st->raw_proxy_mode > (uint32_t)Z8_VDC_PROXY_OFF) {
            st->raw_proxy_mode = (uint32_t)Z8_VDC_PROXY_PRIMARY;
        }
        if (st->std_video_mode > (uint32_t)Z8_VDC_STD_BOTH) {
            st->std_video_mode = (uint32_t)Z8_VDC_STD_PRIMARY;
        }
    } else if (st->version == 0u) {
        st->version = Z8_VDC_VERSION;
    }

    /* Always clear all per-session state before evaluating a new clip */
    vdc_reset_session(&st->session);

    uint32_t rec_mode = ops->read_rec_mode ? ops->read_rec_mode() : 0u;
    Z8VdcDecision dec;
    z8_vdc_decide_session(rec_mode,
                          movie_file_type,
                          card_info,
                          st->raw_proxy_mode,
                          st->std_video_mode,
                          &dec);

    /* Track silent fallback when secondary card was requested but physically absent */
    if (rec_mode == 0u && card_info != NULL &&
        dec.mode == (uint32_t)Z8_VDC_M0_PASSTHROUGH && dec.block_start == 0u) {
        int wanted_sec = 0;
        if (z8_vdc_is_raw_filetype(movie_file_type) &&
            (st->raw_proxy_mode == (uint32_t)Z8_VDC_PROXY_SECONDARY ||
             st->raw_proxy_mode == (uint32_t)Z8_VDC_PROXY_BOTH)) {
            wanted_sec = 1;
        } else if (z8_vdc_is_std_filetype(movie_file_type) &&
                   st->std_video_mode == (uint32_t)Z8_VDC_STD_BOTH) {
            wanted_sec = 1;
        }
        if (wanted_sec && card_info->slot[dec.secondary_slot].state == Z8_VDC_CARD_ABSENT) {
            st->diag_fallback_absent++;
        }
    }

    if (dec.block_start != 0u) {
        st->diag_blocked_starts++;
        st->diag_last_error = Z8_VDC_ERR_BLOCKED;
        return 0;
    }

    if (dec.mode == (uint32_t)Z8_VDC_M0_PASSTHROUGH) {
        st->session.movie_file_type = movie_file_type;
        st->session.primary_slot    = dec.primary_slot;
        st->session.secondary_slot  = dec.secondary_slot;
        return ops->stock_prepare ? ops->stock_prepare(prep_arg) : 0;
    }

    if (dec.mode == (uint32_t)Z8_VDC_M4_PROXY_OFF) {
        int ok = ops->stock_prepare ? ops->stock_prepare(prep_arg) : 0;
        if (!ok) {
            return 0;
        }
        st->session.active          = 1u;
        st->session.mode            = (uint32_t)Z8_VDC_M4_PROXY_OFF;
        st->session.movie_file_type = movie_file_type;
        st->session.primary_slot    = dec.primary_slot;
        st->session.secondary_slot  = dec.secondary_slot;
        st->session.target_fd       = (uint32_t)Z8_VDC_FD_RAW_PROXY;
        st->session.virtual_null_fd = 1u;
        return ok;
    }

    /* M1 / M2 / M3: suppress stock 8-segment split when either card is FAT32 */
    if (dec.suppress_split != 0u && io_file_count != NULL) {
        *io_file_count = 1u;
    }

    if (!ops->dcf_dual_allocate) {
        st->diag_blocked_starts++;
        st->diag_last_error = Z8_VDC_ERR_ALLOC;
        return 0;
    }

    uint32_t sec_id = 0u;
    void *sec_handle = NULL;
    int alloc_rc = ops->dcf_dual_allocate(dec.primary_slot,
                                          dec.secondary_slot,
                                          dec.mode,
                                          movie_file_type,
                                          prep_arg,
                                          &sec_id,
                                          &sec_handle);
    if (alloc_rc != 0 || sec_handle == NULL) {
        st->diag_blocked_starts++;
        st->diag_last_error = (alloc_rc != 0) ? (uint32_t)alloc_rc : Z8_VDC_ERR_ALLOC;
        return 0;
    }

    if (dec.suppress_split != 0u && io_file_count != NULL) {
        *io_file_count = 1u;
    }

    st->session.active          = 1u;
    st->session.mode            = dec.mode;
    st->session.movie_file_type = movie_file_type;
    st->session.primary_slot    = dec.primary_slot;
    st->session.secondary_slot  = dec.secondary_slot;
    st->session.need_4gb_stop   = dec.need_4gb_stop;
    st->session.suppress_split  = dec.suppress_split;
    st->session.sec_dcf_id      = sec_id;
    st->session.sec_dcf_type    = (dec.mode == (uint32_t)Z8_VDC_M1_STD_BOTH)
                                      ? movie_file_type
                                      : VDC_DCF_TYPE_PROXY_MP4;
    st->session.sec_dcf_handle  = (uintptr_t)sec_handle;
    if (dec.mode == (uint32_t)Z8_VDC_M2_PROXY_SUB_ONLY ||
        dec.mode == (uint32_t)Z8_VDC_M3_PROXY_BOTH) {
        st->session.target_fd = (uint32_t)Z8_VDC_FD_RAW_PROXY;
    } else {
        st->session.target_fd = Z8_VDC_FD_UNSET;
    }
    return 1;
}

void z8_vdc_finalize_impl(Z8VideoDualState *st,
                          const Z8VdcOps *ops,
                          const void *date_time_6b) {
    if (!ops) {
        return;
    }
    if (vdc_is_passthrough(st)) {
        if (ops->stock_finalize) {
            ops->stock_finalize();
        }
        if (st) {
            vdc_reset_session(&st->session);
        }
        return;
    }

    if (st->session.mode == (uint32_t)Z8_VDC_M4_PROXY_OFF) {
        if (st->session.primary_failed == 0u) {
            st->diag_sessions_ok++;
        }
        if (ops->stock_finalize) {
            ops->stock_finalize();
        }
        vdc_reset_session(&st->session);
        return;
    }

    /* M1 / M2 / M3: finalize secondary entry strictly before stock_finalize */
    if (st->session.sec_open != 0u && st->session.sec_dcf_handle != 0u) {
        if (ops->dcf_close) {
            (void)ops->dcf_close((void *)st->session.sec_dcf_handle);
        }
        st->session.sec_open = 0u;
        st->session.sec_closed = 1u;
    }

    if (st->session.sec_bytes_written == 0u) {
        /* Never opened, failed at open, or 0 bytes written -> cancel/delete entry */
        if (ops->dcf_delete_cancel) {
            ops->dcf_delete_cancel(st->session.sec_dcf_id);
        }
    } else if (st->session.secondary_failed != 0u) {
        /* Damaged mid-recording -> release handle, skip commit & PlaybackDB */
        if (st->session.sec_dcf_handle != 0u && ops->dcf_release_handle) {
            ops->dcf_release_handle((void *)st->session.sec_dcf_handle);
        }
    } else {
        /* Healthy secondary -> check size, commit, release handle, register PlaybackDB */
        void *h = (void *)st->session.sec_dcf_handle;
        int commit_ok = 1;
        if (h != NULL) {
            uint64_t size_res = ops->dcf_check_size ? ops->dcf_check_size(h) : 0u;
            if (ops->dcf_commit) {
                int c_rc = ops->dcf_commit(size_res);
                if (c_rc != 0) {
                    commit_ok = 0;
                    st->session.secondary_failed = 1u;
                    st->diag_secondary_errors++;
                    st->diag_last_error = (uint32_t)c_rc;
                }
            }
            if (ops->dcf_release_handle) {
                ops->dcf_release_handle(h);
            }
        }
        if (commit_ok) {
            int pb_ok = 1;
            if (ops->playback_db_register) {
                int p_rc = ops->playback_db_register(st->session.sec_dcf_id, date_time_6b);
                if (p_rc != 0) {
                    pb_ok = 0;
                    st->diag_secondary_errors++;
                    st->diag_last_error = (uint32_t)p_rc;
                }
            }
            if (pb_ok && st->session.primary_failed == 0u) {
                st->diag_sessions_ok++;
            }
        }
    }

    if (ops->stock_finalize) {
        ops->stock_finalize();
    }
    vdc_reset_session(&st->session);
}

int z8_vdc_open_impl(Z8VideoDualState *st,
                     const Z8VdcOps *ops,
                     const char *path,
                     uint32_t mode) {
    if (!ops) {
        return -1;
    }
    if (vdc_is_passthrough(st)) {
        return ops->stock_open ? ops->stock_open(path, mode) : -1;
    }

    uint32_t smode = st->session.mode;
    uint32_t open_seq = st->session.reserved[0];

    if (smode == (uint32_t)Z8_VDC_M1_STD_BOTH) {
        if (st->session.secondary_failed != 0u) {
            return -1;
        }
        int fd = ops->stock_open ? ops->stock_open(path, mode) : -1;
        if (fd < 0) {
            st->session.primary_failed = 1u;
            st->diag_last_error = Z8_VDC_ERR_PRI_OPEN;
            return -1;
        }
        if (st->session.target_fd == Z8_VDC_FD_UNSET &&
            st->session.sec_open == 0u &&
            st->session.sec_closed == 0u &&
            st->session.secondary_failed == 0u) {
            void *h = (void *)st->session.sec_dcf_handle;
            int drc = ops->dcf_open ? ops->dcf_open(&h, mode) : -1;
            st->session.sec_dcf_handle = (uintptr_t)h;
            if (!vdc_dcf_ok(drc)) {
                st->session.secondary_failed = 1u;
                st->diag_secondary_errors++;
                st->diag_last_error = (uint32_t)drc;
                if (ops->stock_close) {
                    (void)ops->stock_close(fd);
                }
                return -1;
            }
            st->session.sec_open    = 1u;
            st->session.sec_closed  = 0u;
            st->session.sec_cur_pos = 0u;
            st->session.sec_max_pos = 0u;
            st->session.target_fd   = (uint32_t)fd;
        }
        st->session.reserved[0] = open_seq + 1u;
        return fd;
    }

    if (smode == (uint32_t)Z8_VDC_M2_PROXY_SUB_ONLY) {
        if (open_seq == 0u) {
            /* 1st open: Entry 0 Main RAW on primary */
            int fd = ops->stock_open ? ops->stock_open(path, mode) : -1;
            if (fd < 0) {
                st->session.primary_failed = 1u;
                st->diag_last_error = Z8_VDC_ERR_PRI_OPEN;
                return -1;
            }
            st->session.reserved[0] = 1u;
            return fd;
        }
        /* 2nd open: Entry 1 Proxy MP4 strictly on secondary DCF handle */
        if (st->session.secondary_failed != 0u ||
            st->session.sec_open != 0u ||
            st->session.sec_closed != 0u) {
            return -1;
        }
        void *h = (void *)st->session.sec_dcf_handle;
        int drc = ops->dcf_open ? ops->dcf_open(&h, mode) : -1;
        st->session.sec_dcf_handle = (uintptr_t)h;
        if (!vdc_dcf_ok(drc)) {
            st->session.secondary_failed = 1u;
            st->diag_secondary_errors++;
            st->diag_last_error = (uint32_t)drc;
            return -1;
        }
        st->session.sec_open    = 1u;
        st->session.sec_closed  = 0u;
        st->session.sec_cur_pos = 0u;
        st->session.sec_max_pos = 0u;
        st->session.target_fd   = (uint32_t)Z8_VDC_FD_RAW_PROXY;
        st->session.reserved[0] = open_seq + 1u;
        return Z8_VDC_FD_RAW_PROXY;
    }

    if (smode == (uint32_t)Z8_VDC_M3_PROXY_BOTH) {
        if (open_seq >= 1u && st->session.secondary_failed != 0u) {
            return -1;
        }
        int fd = ops->stock_open ? ops->stock_open(path, mode) : -1;
        if (fd < 0) {
            st->session.primary_failed = 1u;
            st->diag_last_error = Z8_VDC_ERR_PRI_OPEN;
            return -1;
        }
        if (fd == Z8_VDC_FD_RAW_PROXY || open_seq == 1u) {
            if (st->session.secondary_failed != 0u ||
                st->session.sec_open != 0u ||
                st->session.sec_closed != 0u) {
                if (ops->stock_close) {
                    (void)ops->stock_close(fd);
                }
                return -1;
            }
            void *h = (void *)st->session.sec_dcf_handle;
            int drc = ops->dcf_open ? ops->dcf_open(&h, mode) : -1;
            st->session.sec_dcf_handle = (uintptr_t)h;
            if (!vdc_dcf_ok(drc)) {
                st->session.secondary_failed = 1u;
                st->diag_secondary_errors++;
                st->diag_last_error = (uint32_t)drc;
                if (ops->stock_close) {
                    (void)ops->stock_close(fd);
                }
                return -1;
            }
            st->session.sec_open    = 1u;
            st->session.sec_closed  = 0u;
            st->session.sec_cur_pos = 0u;
            st->session.sec_max_pos = 0u;
            st->session.target_fd   = (uint32_t)fd;
        }
        st->session.reserved[0] = open_seq + 1u;
        return fd;
    }

    if (smode == (uint32_t)Z8_VDC_M4_PROXY_OFF) {
        if (open_seq == 0u) {
            /* 1st open: Entry 0 Main RAW on primary */
            int fd = ops->stock_open ? ops->stock_open(path, mode) : -1;
            if (fd < 0) {
                st->session.primary_failed = 1u;
                st->diag_last_error = Z8_VDC_ERR_PRI_OPEN;
                return -1;
            }
            st->session.reserved[0] = 1u;
            return fd;
        }
        /* 2nd open: Entry 1 Proxy virtual null sink */
        st->session.target_fd       = (uint32_t)Z8_VDC_FD_RAW_PROXY;
        st->session.virtual_null_fd = 1u;
        st->session.reserved[0]     = open_seq + 1u;
        return Z8_VDC_FD_RAW_PROXY;
    }

    return ops->stock_open ? ops->stock_open(path, mode) : -1;
}

int z8_vdc_close_impl(Z8VideoDualState *st,
                      const Z8VdcOps *ops,
                      int fd) {
    if (!ops) {
        return -1;
    }
    if (!vdc_is_target_fd(st, fd)) {
        int rc = ops->stock_close ? ops->stock_close(fd) : -1;
        if (st && st->session.active && rc != 0) {
            st->session.primary_failed = 1u;
        }
        return rc;
    }

    if (st->session.virtual_null_fd != 0u) {
        return 0;
    }

    if (st->session.mode == (uint32_t)Z8_VDC_M2_PROXY_SUB_ONLY) {
        int sec_err = (st->session.secondary_failed != 0u) ? 1 : 0;
        if (st->session.sec_open != 0u && st->session.sec_dcf_handle != 0u) {
            int drc = ops->dcf_close ? ops->dcf_close((void *)st->session.sec_dcf_handle) : -1;
            st->session.sec_open = 0u;
            st->session.sec_closed = 1u;
            if (!vdc_dcf_ok(drc)) {
                st->session.secondary_failed = 1u;
                st->diag_secondary_errors++;
                st->diag_last_error = (uint32_t)drc;
                sec_err = 1;
            }
        }
        return sec_err ? -1 : 0;
    }

    /* M1 / M3 mirrored close: always preserve healthy card flush & close */
    int pri_err = (st->session.primary_failed != 0u) ? 1 : 0;
    int sec_err = (st->session.secondary_failed != 0u) ? 1 : 0;

    if (st->session.primary_failed == 0u &&
        st->session.secondary_failed != 0u &&
        ops->stock_flush) {
        int f_rc = ops->stock_flush(fd);
        if (f_rc != 0) {
            st->session.primary_failed = 1u;
            st->diag_last_error = (uint32_t)f_rc;
            pri_err = 1;
        }
    }
    if (ops->stock_close) {
        int p_rc = ops->stock_close(fd);
        if (p_rc != 0) {
            st->session.primary_failed = 1u;
            st->diag_last_error = (uint32_t)p_rc;
            pri_err = 1;
        }
    } else {
        pri_err = 1;
    }

    if (st->session.sec_open != 0u && st->session.sec_dcf_handle != 0u) {
        if (st->session.secondary_failed == 0u &&
            st->session.primary_failed != 0u &&
            ops->dcf_flush) {
            int sf_rc = ops->dcf_flush((void *)st->session.sec_dcf_handle);
            if (!vdc_dcf_ok(sf_rc)) {
                st->session.secondary_failed = 1u;
                st->diag_secondary_errors++;
                st->diag_last_error = (uint32_t)sf_rc;
                sec_err = 1;
            }
        }
        int drc = ops->dcf_close ? ops->dcf_close((void *)st->session.sec_dcf_handle) : -1;
        st->session.sec_open = 0u;
        st->session.sec_closed = 1u;
        if (!vdc_dcf_ok(drc)) {
            st->session.secondary_failed = 1u;
            st->diag_secondary_errors++;
            st->diag_last_error = (uint32_t)drc;
            sec_err = 1;
        }
    }

    return (pri_err || sec_err) ? -1 : 0;
}

int z8_vdc_read_impl(Z8VideoDualState *st,
                     const Z8VdcOps *ops,
                     int fd,
                     void *buf,
                     uint32_t len,
                     uint32_t *out_n) {
    if (!ops) {
        if (out_n) {
            *out_n = 0u;
        }
        return -1;
    }
    if (!vdc_is_target_fd(st, fd)) {
        uint32_t n = 0u;
        int rc = ops->stock_read ? ops->stock_read(fd, buf, len, &n) : -1;
        if (out_n) {
            *out_n = n;
        }
        if (rc == 0 && vdc_track_primary_4gb(st)) {
            uint64_t new_pos = (uint64_t)st->session.reserved[1] + (uint64_t)n;
            st->session.reserved[1] = vdc_sat_u32(new_pos);
        }
        return rc;
    }

    if (st->session.virtual_null_fd != 0u) {
        if (out_n) {
            *out_n = 0u;
        }
        return 0;
    }

    if (st->session.mode == (uint32_t)Z8_VDC_M2_PROXY_SUB_ONLY) {
        if (st->session.sec_open == 0u ||
            st->session.sec_dcf_handle == 0u ||
            !ops->dcf_read) {
            if (out_n) {
                *out_n = 0u;
            }
            st->session.secondary_failed = 1u;
            st->diag_secondary_errors++;
            st->diag_last_error = Z8_VDC_ERR_SEC_STATE;
            return -1;
        }
        uint32_t n = 0u;
        int drc = ops->dcf_read((void *)st->session.sec_dcf_handle, buf, len, &n);
        if (out_n) {
            *out_n = n;
        }
        if (!vdc_dcf_ok(drc)) {
            st->session.secondary_failed = 1u;
            st->diag_secondary_errors++;
            st->diag_last_error = (uint32_t)drc;
            return -1;
        }
        st->session.sec_cur_pos += (uint64_t)n;
        return 0;
    }

    /* M1 / M3: read primary only to avoid double-read, then advance secondary
     * cursor via SEEK_CUR so primary and secondary offsets stay synchronized. */
    uint32_t n = 0u;
    int rc = ops->stock_read ? ops->stock_read(fd, buf, len, &n) : -1;
    if (out_n) {
        *out_n = n;
    }
    if (rc != 0) {
        st->session.primary_failed = 1u;
        st->diag_last_error = (uint32_t)rc;
        return -1;
    }
    if (n > 0u &&
        st->session.secondary_failed == 0u &&
        st->session.sec_open != 0u) {
        if (vdc_seek_secondary(st, ops, (int64_t)n, 1u) != 0) {
            return -1;
        }
    }
    return 0;
}

int z8_vdc_write_impl(Z8VideoDualState *st,
                      const Z8VdcOps *ops,
                      int fd,
                      const void *buf,
                      uint32_t len,
                      uint32_t *out_n) {
    if (!ops) {
        if (out_n) {
            *out_n = 0u;
        }
        return -1;
    }
    if (!vdc_is_target_fd(st, fd)) {
        uint32_t n = 0u;
        int rc = ops->stock_write ? ops->stock_write(fd, buf, len, &n) : -1;
        if (out_n) {
            *out_n = n;
        }
        if (st && st->session.active && (rc != 0 || n < len)) {
            st->session.primary_failed = 1u;
            st->diag_last_error = (rc != 0) ? (uint32_t)rc : Z8_VDC_ERR_PRI_WRITE;
            return -1;
        }
        if (rc == 0 && vdc_track_primary_4gb(st)) {
            uint64_t new_pos = (uint64_t)st->session.reserved[1] + (uint64_t)n;
            st->session.reserved[1] = vdc_sat_u32(new_pos);
            if (st->session.reserved[1] > st->session.reserved[2]) {
                st->session.reserved[2] = st->session.reserved[1];
            }
            vdc_maybe_trigger_4gb_stop_pos(st, ops, (uint64_t)st->session.reserved[2]);
        }
        return rc;
    }

    if (st->session.virtual_null_fd != 0u) {
        if (out_n) {
            *out_n = len;
        }
        return 0;
    }

    if (st->session.mode == (uint32_t)Z8_VDC_M2_PROXY_SUB_ONLY) {
        uint32_t sec_written = 0u;
        int s_rc = vdc_write_secondary(st, ops, buf, len, 1, &sec_written);
        if (out_n) {
            *out_n = sec_written;
        }
        if (s_rc != 0) {
            return -1;
        }
        vdc_maybe_trigger_4gb_stop(st, ops);
        return 0;
    }

    /* M1 / M3 mirrored write: never silently degrade after a failure */
    if (st->session.primary_failed != 0u || st->session.secondary_failed != 0u) {
        if (out_n) {
            *out_n = 0u;
        }
        return -1;
    }

    uint32_t pri_written = 0u;
    int p_rc = ops->stock_write ? ops->stock_write(fd, buf, len, &pri_written) : -1;
    if (p_rc != 0 || pri_written < len) {
        st->session.primary_failed = 1u;
        st->diag_last_error = (p_rc != 0) ? (uint32_t)p_rc : Z8_VDC_ERR_PRI_WRITE;
        if (out_n) {
            *out_n = pri_written;
        }
        return -1;
    }

    int use_chunking = (st->session.mode == (uint32_t)Z8_VDC_M3_PROXY_BOTH) ? 1 : 0;
    uint32_t sec_written = 0u;
    int s_rc = vdc_write_secondary(st, ops, buf, len, use_chunking, &sec_written);
    if (s_rc != 0) {
        if (out_n) {
            *out_n = sec_written;
        }
        return -1;
    }

    if (out_n) {
        *out_n = pri_written;
    }
    vdc_maybe_trigger_4gb_stop(st, ops);
    return 0;
}

int z8_vdc_seek_impl(Z8VideoDualState *st,
                     const Z8VdcOps *ops,
                     int fd,
                     int64_t off,
                     uint32_t whence) {
    if (!ops) {
        return -1;
    }
    if (!vdc_is_target_fd(st, fd)) {
        int rc = ops->stock_seek ? ops->stock_seek(fd, off, whence) : -1;
        if (st && st->session.active && rc != 0) {
            st->session.primary_failed = 1u;
        } else if (rc == 0 && vdc_track_primary_4gb(st)) {
            uint64_t pos = (uint64_t)st->session.reserved[1];
            uint64_t maxp = (uint64_t)st->session.reserved[2];
            if (whence == 0u) {
                pos = (off >= 0) ? (uint64_t)off : 0u;
            } else if (whence == 1u) {
                pos = vdc_apply_seek_offset(pos, off);
            } else if (whence == 2u) {
                pos = vdc_apply_seek_offset(maxp, off);
            }
            st->session.reserved[1] = vdc_sat_u32(pos);
        }
        return rc;
    }

    if (st->session.virtual_null_fd != 0u) {
        return 0;
    }

    if (st->session.mode == (uint32_t)Z8_VDC_M2_PROXY_SUB_ONLY) {
        return vdc_seek_secondary(st, ops, off, whence);
    }

    /* M1 / M3 mirrored seek */
    if (st->session.primary_failed != 0u || st->session.secondary_failed != 0u) {
        return -1;
    }

    int p_rc = ops->stock_seek ? ops->stock_seek(fd, off, whence) : -1;
    if (p_rc != 0) {
        st->session.primary_failed = 1u;
        st->diag_last_error = (uint32_t)p_rc;
        return -1;
    }

    return vdc_seek_secondary(st, ops, off, whence);
}

int z8_vdc_flush_impl(Z8VideoDualState *st,
                      const Z8VdcOps *ops,
                      int fd) {
    if (!ops) {
        return -1;
    }
    if (!vdc_is_target_fd(st, fd)) {
        int rc = ops->stock_flush ? ops->stock_flush(fd) : -1;
        if (st && st->session.active && rc != 0) {
            st->session.primary_failed = 1u;
        }
        return rc;
    }

    if (st->session.virtual_null_fd != 0u) {
        return 0;
    }

    if (st->session.mode == (uint32_t)Z8_VDC_M2_PROXY_SUB_ONLY) {
        if (st->session.secondary_failed != 0u ||
            st->session.sec_open == 0u ||
            st->session.sec_dcf_handle == 0u ||
            !ops->dcf_flush) {
            st->session.secondary_failed = 1u;
            st->diag_secondary_errors++;
            st->diag_last_error = Z8_VDC_ERR_SEC_STATE;
            return -1;
        }
        int drc = ops->dcf_flush((void *)st->session.sec_dcf_handle);
        if (!vdc_dcf_ok(drc)) {
            st->session.secondary_failed = 1u;
            st->diag_secondary_errors++;
            st->diag_last_error = (uint32_t)drc;
            return -1;
        }
        return 0;
    }

    /* M1 / M3 mirrored flush: still flush healthy card even if the other failed */
    int pri_err = (st->session.primary_failed != 0u) ? 1 : 0;
    int sec_err = (st->session.secondary_failed != 0u) ? 1 : 0;

    if (st->session.primary_failed == 0u) {
        int p_rc = ops->stock_flush ? ops->stock_flush(fd) : -1;
        if (p_rc != 0) {
            st->session.primary_failed = 1u;
            st->diag_last_error = (uint32_t)p_rc;
            pri_err = 1;
        }
    }

    if (st->session.secondary_failed == 0u &&
        st->session.sec_open != 0u &&
        st->session.sec_dcf_handle != 0u) {
        int drc = ops->dcf_flush ? ops->dcf_flush((void *)st->session.sec_dcf_handle) : -1;
        if (!vdc_dcf_ok(drc)) {
            st->session.secondary_failed = 1u;
            st->diag_secondary_errors++;
            st->diag_last_error = (uint32_t)drc;
            sec_err = 1;
        }
    }

    return (pri_err || sec_err) ? -1 : 0;
}

#ifndef V71R7_HOST_TEST
/* Bare-metal C3.11 ROM bindings and hook entry points are added in Task 5. */
#endif
