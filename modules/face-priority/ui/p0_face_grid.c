/* SPDX-License-Identifier: GPL-3.0-only
 * Nikon Z8 C 4.71r2 — Track C P0 Face Registration & Management UX Prototype
 * People list and person pages in the style of the stock playback popups
 *
 * Strictly freestanding scalar C11 (-Oz -mgeneral-regs-only -mstrict-align):
 *   - 0 writable .data/.bss globals.
 *   - 0 FP, 0 SIMD, 0 Q-spills, 0 ARMv8.2+, 0 LL/SC.
 *   - Reuses Z8FaceVault 64x64 RGB565 thumbnails & z8_font20_draw_utf8_buf.
 */
#include "p0_face_grid.h"
#include "p0_ui_labels.h"
#include <string.h>

#if defined(__aarch64__) && !defined(__APPLE__) && !defined(V71R7_HOST_TEST) && \
    !defined(Z8_FACEPRIO_HOST_TEST) && !defined(Z8_ENROLL_HOST_TEST) && !defined(P0_UX_HOST_TEST)
#pragma clang section text=".face_ux_p0" rodata=".face_ux_p0.rodata"
#endif

/* ============================================================================
 * 1. Pure-Integer RGBA8888 Primitives (600x380 Canvas, Nikon Charcoal/Yellow)
 * ============================================================================ */

static inline void grid_set_px(uint8_t *rgba, int32_t x, int32_t y,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (x < 0 || y < 0 || x >= (int32_t)P0_GRID_W || y >= (int32_t)P0_GRID_H) return;
    uint8_t *p = rgba + ((uint32_t)y * P0_GRID_W + (uint32_t)x) * 4u;
    p[0] = r; p[1] = g; p[2] = b; p[3] = a;
}

static inline void grid_rgb565_to_rgb8(uint16_t px, uint8_t *r, uint8_t *g, uint8_t *b) {
    uint32_t r5 = (px >> 11u) & 31u;
    uint32_t g6 = (px >> 5u)  & 63u;
    uint32_t b5 = px & 31u;
    *r = (uint8_t)((r5 << 3u) | (r5 >> 2u));
    *g = (uint8_t)((g6 << 2u) | (g6 >> 4u));
    *b = (uint8_t)((b5 << 3u) | (b5 >> 2u));
}

/* Crisp integer bilinear RGB565 (64x64) -> arbitrary square (dw x dh) blit,
 * optional dimmed mode when VIP is disabled. */
static void grid_blit_thumb_scaled(uint8_t *rgba, int32_t dst_x, int32_t dst_y,
                                   int32_t dw, int32_t dh,
                                   const uint16_t rgb565[Z8_FACE_THUMB_PIXELS],
                                   int dimmed) {
    if (dw <= 0 || dh <= 0 || !rgb565) return;
    const int32_t sw = (int32_t)Z8_FACE_THUMB_W;
    const int32_t sh = (int32_t)Z8_FACE_THUMB_H;
    const int32_t dx = (sw * 65536) / dw;
    const int32_t dy = (sh * 65536) / dh;
    const int32_t max_x_q8 = (sw - 1) * 256;
    const int32_t max_y_q8 = (sh - 1) * 256;
    int32_t sy = (dy >> 1) - 32768;

    for (int32_t j = 0; j < dh; ++j, sy += dy) {
        int32_t sy_q8 = sy >> 8;
        if (sy_q8 < 0) sy_q8 = 0;
        if (sy_q8 > max_y_q8) sy_q8 = max_y_q8;
        int32_t y0 = sy_q8 >> 8;
        int32_t fy = sy_q8 & 255;
        int32_t y1 = (y0 + 1 < sh) ? (y0 + 1) : y0;
        int32_t wy0 = 256 - fy;
        const uint16_t *row0 = rgb565 + (uint32_t)y0 * Z8_FACE_THUMB_W;
        const uint16_t *row1 = rgb565 + (uint32_t)y1 * Z8_FACE_THUMB_W;

        int32_t sx = (dx >> 1) - 32768;
        for (int32_t i = 0; i < dw; ++i, sx += dx) {
            int32_t sx_q8 = sx >> 8;
            if (sx_q8 < 0) sx_q8 = 0;
            if (sx_q8 > max_x_q8) sx_q8 = max_x_q8;
            int32_t x0 = sx_q8 >> 8;
            int32_t fx = sx_q8 & 255;
            int32_t x1 = (x0 + 1 < sw) ? (x0 + 1) : x0;
            int32_t wx0 = 256 - fx;

            uint8_t r00, g00, b00, r01, g01, b01, r10, g10, b10, r11, g11, b11;
            grid_rgb565_to_rgb8(row0[x0], &r00, &g00, &b00);
            grid_rgb565_to_rgb8(row0[x1], &r01, &g01, &b01);
            grid_rgb565_to_rgb8(row1[x0], &r10, &g10, &b10);
            grid_rgb565_to_rgb8(row1[x1], &r11, &g11, &b11);

            int32_t rt = (int32_t)r00 * wx0 + (int32_t)r01 * fx;
            int32_t rb = (int32_t)r10 * wx0 + (int32_t)r11 * fx;
            int32_t gt = (int32_t)g00 * wx0 + (int32_t)g01 * fx;
            int32_t gb = (int32_t)g10 * wx0 + (int32_t)g11 * fx;
            int32_t bt = (int32_t)b00 * wx0 + (int32_t)b01 * fx;
            int32_t bb = (int32_t)b10 * wx0 + (int32_t)b11 * fx;

            uint8_t r = (uint8_t)((rt * wy0 + rb * fy + 32768) >> 16);
            uint8_t g = (uint8_t)((gt * wy0 + gb * fy + 32768) >> 16);
            uint8_t b = (uint8_t)((bt * wy0 + bb * fy + 32768) >> 16);
            if (dimmed) {
                /* Low-saturation grayish muted color instead of monochrome B&W */
                uint32_t luma = ((uint32_t)r * 77u + (uint32_t)g * 150u + (uint32_t)b * 29u) >> 8u;
                uint32_t dr = ((uint32_t)r + luma + 1u) >> 1u;
                uint32_t dg = ((uint32_t)g + luma + 1u) >> 1u;
                uint32_t db = ((uint32_t)b + luma + 1u) >> 1u;
                r = (uint8_t)((dr * 148u + 48u * 108u + 128u) >> 8u);
                g = (uint8_t)((dg * 148u + 48u * 108u + 128u) >> 8u);
                b = (uint8_t)((db * 148u + 48u * 108u + 128u) >> 8u);
            }
            grid_set_px(rgba, dst_x + i, dst_y + j, r, g, b, 255u);
        }
    }
}

/* Minimal freestanding UTF-8 string builder (zero snprintf bloat) */
typedef struct p0_gstr {
    char     buf[64];
    uint32_t len;
} P0GStr;

static void gstr_init(P0GStr *s) { s->len = 0u; s->buf[0] = '\0'; }
static void gstr_cat(P0GStr *s, const char *txt) {
    if (!txt) return;
    while (*txt && s->len + 1u < sizeof(s->buf)) s->buf[s->len++] = *txt++;
    s->buf[s->len] = '\0';
}
const uint16_t *p0_core_thumb(const Z8FaceVault *vault, uint32_t pslot) {
    if (!vault || vault->hdr.magic != Z8_FACE_VAULT_MAGIC || pslot >= Z8_FACE_VAULT_PERSONS) {
        return (const uint16_t *)0;
    }
    /* Prefer frontal anchor slot 0, then first valid core slot 1..3 */
    for (uint32_t s = 0u; s < Z8_FACE_VAULT_CORE_SLOTS; ++s) {
        if (vault->entries[pslot][s].meta.valid) {
            return vault->entries[pslot][s].rgb565;
        }
    }
    return (const uint16_t *)0;
}

/* ============================================================================
 * 2. Lifecycle & Key-Handling State Machine (0 Globals, Anti-Leak)
 * ============================================================================ */

/* The gallery is packed. Only the first free slot can append a person. */
static unsigned grid_add_slot(const P0GridPersonSlot *slots) {
    unsigned i=0;
    while (i<P0_GRID_SLOTS && slots[i].valid) ++i;
    return i;
}

void p0_face_grid_open(P0FaceGridState *st, uint8_t initial_cursor) {
    if (!st) return;
    uint32_t prev_seq = st->dirty_seq;
    memset(st, 0, sizeof(*st));
    st->active             = 1u;
    st->mode               = (uint8_t)P0_GRID_MODE_BROWSE;
    st->cursor             = (initial_cursor < P0_GRID_SLOTS) ? initial_cursor : 0u;
    st->nav_prev           = 0xFFFFu; /* Ignore held OK/MENU/DEL coming out of Setup Menu */
    st->source_target_slot = -1;
    st->dirty_seq          = prev_seq + 1u;
}

void p0_face_grid_close(P0FaceGridState *st) {
    if (!st) return;
    st->active              = 0u;
    st->mode                = (uint8_t)P0_GRID_MODE_BROWSE;
    st->action_cursor       = 0u;
    st->source_cursor       = 0u;
    st->del_armed           = 0u;
    st->toast               = (uint8_t)P0_GRID_TOAST_NONE;
    st->toast_until_us      = 0u;
    st->source_target_slot  = -1;
    st->ui_flags            = 0u;
    st->source_replace_pose = 0u;
    st->dirty_seq++;
}

uint16_t p0_face_grid_decode_hw_keys(const uint8_t *raw_body,
                                     uint32_t      *decoded_words,
                                     int            strip_keys) {
    if (!raw_body || !decoded_words) return 0u;
    uint16_t b_right = ((raw_body[0x22u] != 0u) || ((decoded_words[0] & UINT32_C(0x00000080)) != 0u)) ? 1u : 0u;
    uint16_t b_left  = ((raw_body[0x23u] != 0u) || ((decoded_words[0] & UINT32_C(0x00000040)) != 0u)) ? 1u : 0u;
    uint16_t b_up    = ((raw_body[0x24u] != 0u) || ((decoded_words[0] & UINT32_C(0x00000020)) != 0u)) ? 1u : 0u;
    uint16_t b_down  = ((raw_body[0x25u] != 0u) || ((decoded_words[0] & UINT32_C(0x00000010)) != 0u)) ? 1u : 0u;
    uint16_t b_ok    = ((raw_body[0x2Au] != 0u) || (raw_body[0x4Au] != 0u) ||
                        ((decoded_words[0] & UINT32_C(0x00008000)) != 0u) ||
                        ((decoded_words[1] & UINT32_C(0x00000001)) != 0u) ||
                        ((decoded_words[2] & UINT32_C(0x00008000)) != 0u)) ? 1u : 0u;
    uint16_t b_disp  = ((decoded_words[2] & UINT32_C(0x00100000)) != 0u) ? 1u : 0u;
    uint16_t b_menu  = ((raw_body[0x43u] != 0u) ||
                        ((decoded_words[1] & UINT32_C(0x00008002)) != 0u)) ? 1u : 0u;
    uint16_t b_s1    = ((decoded_words[0] & UINT32_C(0x80000000)) != 0u) ? 1u : 0u;
    /* Nikon Z8 C 3.11 ID_SW1_DELETE (0x41020B90): raw_body[0x45] -> decoded_words[1] & 0x4000 */
    uint16_t b_del   = ((raw_body[0x45u] != 0u) ||
                        ((decoded_words[1] & UINT32_C(0x00004000)) != 0u)) ? 1u : 0u;

    if (strip_keys) {
        decoded_words[0] &= ~UINT32_C(0x400080F0);
        decoded_words[1] &= ~UINT32_C(0x00004001);
        decoded_words[2] &= ~UINT32_C(0x00108000);
        if (b_menu) decoded_words[1] &= ~UINT32_C(0x00008002);
    }

    return (uint16_t)((b_right << 0u) | (b_left << 1u) | (b_up << 2u) | (b_down << 3u) |
                      (b_ok << 4u) | (b_disp << 5u) | (b_menu << 6u) | (b_s1 << 7u) |
                      (b_del << 8u));
}

int p0_face_grid_handle_key_mask(P0FaceGridState        *st,
                                 const P0GridPersonSlot  slots[P0_GRID_SLOTS],
                                 uint16_t                cur_mask,
                                 int                     in_lv,
                                 uint64_t                now_us,
                                 P0GridEvent            *out_ev) {
    if (out_ev) memset(out_ev, 0, sizeof(*out_ev));
    if (!st || !slots || !st->active) return 0;

    if (!in_lv) {
        if ((st->ui_flags & P0_GRID_FLAG_SEEN_LV) != 0u) {
            p0_face_grid_close(st);
            if (out_ev) {
                out_ev->action = (uint32_t)P0_GRID_ACT_CLOSE;
                out_ev->target_slot = -1;
                out_ev->dirty = 1u;
            }
        }
        return 0;
    }
    st->ui_flags |= P0_GRID_FLAG_SEEN_LV;

    /* Auto-expire transient toast */
    if (st->toast != (uint8_t)P0_GRID_TOAST_NONE && st->toast_until_us != 0u &&
        now_us >= st->toast_until_us) {
        st->toast = (uint8_t)P0_GRID_TOAST_NONE;
        st->toast_until_us = 0u;
        st->dirty_seq++;
        if (out_ev) out_ev->dirty = 1u;
    }

    uint16_t prev = st->nav_prev;
    st->nav_prev = cur_mask;
    uint16_t edge = (uint16_t)(cur_mask & (uint16_t)(~prev));
    if (edge == 0u) return 1;

    /* Half-press S1 always exits cleanly without stale state */
    if ((edge & P0_KEY_S1) != 0u) {
        p0_face_grid_close(st);
        if (out_ev) {
            out_ev->action = (uint32_t)P0_GRID_ACT_CLOSE;
            out_ev->target_slot = -1;
            out_ev->dirty = 1u;
        }
        return 1;
    }

    uint8_t cur = st->cursor & 7u;
    unsigned add=grid_add_slot(slots);
    if (cur>add) st->cursor=cur=(uint8_t)add;
    int occupied = (slots[cur].valid != 0u) ? 1 : 0;
    int dirty = 0;

    if (st->mode == (uint8_t)P0_GRID_MODE_BROWSE) {
        if ((edge & P0_KEY_MENU) != 0u) {
            p0_face_grid_close(st);
            if (out_ev) {
                out_ev->action = (uint32_t)P0_GRID_ACT_CLOSE;
                out_ev->target_slot = -1;
                out_ev->dirty = 1u;
            }
            return 1;
        } else if ((edge & (P0_KEY_RIGHT|P0_KEY_LEFT|P0_KEY_UP|P0_KEY_DOWN)) != 0u) {
            unsigned last=add<8 ? add : 7;
            if (edge & P0_KEY_RIGHT) cur=cur==last ? 0 : cur+1;
            else if (edge & P0_KEY_LEFT) cur=cur ? cur-1 : last;
            else if (last>=4) cur=(cur^4u)>last ? last : (cur^4u);
            else if (edge & P0_KEY_DOWN) cur=last;
            else cur=0;
            st->cursor=cur;
            dirty=1;
        } else if ((edge & P0_KEY_OK) != 0u) {
            if (!occupied) {
                /* Empty slot -> directly open Unified 2-Source Registration Picker */
                st->mode               = (uint8_t)P0_GRID_MODE_SOURCE_PICK;
                st->source_cursor      = (uint8_t)P0_SRC_PHOTO_CAPTURE;
                st->source_target_slot = -1;
                st->ui_flags          &= (uint8_t)~P0_GRID_FLAG_SRC_FROM_ACT;
                st->del_armed          = 0u;
                dirty = 1;
            } else {
                /* All occupied slots (#1..#8): OK uniformly opens the 4-item Action Menu! */
                st->mode          = (uint8_t)P0_GRID_MODE_ACTIONS;
                st->action_cursor = (uint8_t)((cur == 0u && !slots[0].enabled)
                                              ? P0_QACT_PIN_OR_TOGGLE : P0_QACT_ADD_SAMPLE);
                st->del_armed     = 0u;
                dirty = 1;
            }
        } else if ((edge & P0_KEY_DISP) != 0u) {
            if (occupied) {
                /* DISP on any occupied slot (#1..#8): 1-tap direct jump to Sample Inspector */
                if (out_ev) {
                    out_ev->action      = (uint32_t)P0_GRID_ACT_OPEN_INSPECTOR;
                    out_ev->target_slot = (int32_t)cur;
                    out_ev->dirty       = 1u;
                }
                dirty = 1;
            }
        } else if ((edge & P0_KEY_DELETE) != 0u) {
            if (occupied) {
                /* 1st Trash press: open stock Playback-style "是否删除?" translucent overlay */
                st->mode      = (uint8_t)P0_GRID_MODE_DEL_CONFIRM;
                st->ui_flags &= (uint8_t)~P0_GRID_FLAG_DEL_FROM_ACT;
                st->del_armed = 0u;
                dirty = 1;
            }
        }
    } else if (st->mode == (uint8_t)P0_GRID_MODE_ACTIONS) {
        if ((edge & P0_KEY_DELETE) != 0u) {
            if (occupied) {
                st->mode      = (uint8_t)P0_GRID_MODE_DEL_CONFIRM;
                st->ui_flags |= P0_GRID_FLAG_DEL_FROM_ACT;
                st->del_armed = 0u;
                dirty = 1;
            }
        } else if ((edge & (P0_KEY_MENU | P0_KEY_DISP)) != 0u) {
            st->mode      = (uint8_t)P0_GRID_MODE_BROWSE;
            st->del_armed = 0u;
            dirty = 1;
        } else if ((edge & (P0_KEY_UP | P0_KEY_LEFT)) != 0u) {
            st->action_cursor = (uint8_t)((st->action_cursor + P0_QACT_COUNT - 1u) % P0_QACT_COUNT);
            st->del_armed = 0u;
            dirty = 1;
        } else if ((edge & (P0_KEY_DOWN | P0_KEY_RIGHT)) != 0u) {
            st->action_cursor = (uint8_t)((st->action_cursor + 1u) % P0_QACT_COUNT);
            st->del_armed = 0u;
            dirty = 1;
        } else if ((edge & P0_KEY_OK) != 0u) {
            if (!occupied) {
                st->mode = (uint8_t)P0_GRID_MODE_BROWSE;
                st->del_armed = 0u;
                dirty = 1;
            } else if (st->action_cursor == (uint8_t)P0_QACT_ADD_SAMPLE) {
                if (slots[cur].core_count >= 4u) {
                    /* All 4 core samples full: open Sample Inspector so user chooses which slot to replace */
                    st->mode      = (uint8_t)P0_GRID_MODE_BROWSE;
                    st->del_armed = 0u;
                    if (out_ev) {
                        out_ev->action      = (uint32_t)P0_GRID_ACT_OPEN_INSPECTOR;
                        out_ev->target_slot = (int32_t)cur;
                        out_ev->dirty       = 1u;
                    }
                    dirty = 1;
                } else {
                    st->mode                = (uint8_t)P0_GRID_MODE_SOURCE_PICK;
                    st->source_cursor       = (uint8_t)P0_SRC_PHOTO_CAPTURE;
                    st->source_target_slot  = (int8_t)cur;
                    st->ui_flags           |= P0_GRID_FLAG_SRC_FROM_ACT;
                    st->source_replace_pose = 0u;
                    st->del_armed           = 0u;
                    dirty = 1;
                }
            } else if (st->action_cursor == (uint8_t)P0_QACT_VIEW_SAMPLES) {
                st->mode      = (uint8_t)P0_GRID_MODE_BROWSE;
                st->del_armed = 0u;
                if (out_ev) {
                    out_ev->action      = (uint32_t)P0_GRID_ACT_OPEN_INSPECTOR;
                    out_ev->target_slot = (int32_t)cur;
                    out_ev->dirty       = 1u;
                }
                dirty = 1;
            } else if (st->action_cursor == (uint8_t)P0_QACT_PIN_OR_TOGGLE) {
                st->mode      = (uint8_t)P0_GRID_MODE_BROWSE;
                st->del_armed = 0u;
                if (cur > 0u) {
                    if (out_ev) {
                        out_ev->action      = (uint32_t)P0_GRID_ACT_PIN_TOP;
                        out_ev->target_slot = (int32_t)cur;
                        out_ev->dirty       = 1u;
                    }
                    st->cursor         = 0u;
                    st->toast          = (uint8_t)P0_GRID_TOAST_PINNED;
                    st->toast_until_us = now_us + P0_GRID_TOAST_DURATION_US;
                } else {
                    if (out_ev) {
                        out_ev->action      = (uint32_t)P0_GRID_ACT_TOGGLE_ENABLE;
                        out_ev->target_slot = 0;
                        out_ev->dirty       = 1u;
                    }
                    st->toast          = (uint8_t)P0_GRID_TOAST_TOGGLED;
                    st->toast_until_us = now_us + P0_GRID_TOAST_DURATION_US;
                }
                dirty = 1;
            } else if (st->action_cursor == (uint8_t)P0_QACT_DELETE) {
                st->mode      = (uint8_t)P0_GRID_MODE_DEL_CONFIRM;
                st->ui_flags |= P0_GRID_FLAG_DEL_FROM_ACT;
                dirty = 1;
            }
        }
    } else if (st->mode == (uint8_t)P0_GRID_MODE_DEL_CONFIRM) {
        if ((edge & P0_KEY_DELETE) != 0u) {
            /* 2nd Trash press: immediately confirm & delete (exact stock Page 0x5CA behavior) */
            st->ui_flags &= (uint8_t)~P0_GRID_FLAG_DEL_FROM_ACT;
            st->del_armed = 0u;
            st->mode      = (uint8_t)P0_GRID_MODE_BROWSE;
            if (occupied) {
                st->toast          = (uint8_t)P0_GRID_TOAST_DELETED;
                st->toast_until_us = now_us + P0_GRID_TOAST_DURATION_US;
                if (out_ev) {
                    out_ev->action      = (uint32_t)P0_GRID_ACT_DELETE_PERSON;
                    out_ev->target_slot = (int32_t)cur;
                    out_ev->dirty       = 1u;
                }
            }
            dirty = 1;
        } else {
            /* Any other key (OK, MENU, DISP, D-pad) cancels & dismisses cleanly */
            st->mode      = ((st->ui_flags & P0_GRID_FLAG_DEL_FROM_ACT) != 0u)
                            ? (uint8_t)P0_GRID_MODE_ACTIONS
                            : (uint8_t)P0_GRID_MODE_BROWSE;
            st->ui_flags &= (uint8_t)~P0_GRID_FLAG_DEL_FROM_ACT;
            st->del_armed = 0u;
            dirty = 1;
        }
    } else if (st->mode == (uint8_t)P0_GRID_MODE_SOURCE_PICK) {
        if ((edge & P0_KEY_MENU) != 0u) {
            st->mode = ((st->ui_flags & P0_GRID_FLAG_SRC_FROM_ACT) != 0u)
                       ? (uint8_t)P0_GRID_MODE_ACTIONS
                       : (uint8_t)P0_GRID_MODE_BROWSE;
            st->source_target_slot  = -1;
            st->ui_flags           &= (uint8_t)~P0_GRID_FLAG_SRC_FROM_ACT;
            st->source_replace_pose = 0u;
            st->del_armed           = 0u;
            dirty = 1;
        } else if ((edge & (P0_KEY_UP | P0_KEY_LEFT)) != 0u) {
            st->source_cursor = (uint8_t)((st->source_cursor + P0_SRC_USER_COUNT - 1u) % P0_SRC_USER_COUNT);
            dirty = 1;
        } else if ((edge & (P0_KEY_DOWN | P0_KEY_RIGHT)) != 0u) {
            st->source_cursor = (uint8_t)((st->source_cursor + 1u) % P0_SRC_USER_COUNT);
            dirty = 1;
        } else if ((edge & P0_KEY_OK) != 0u) {
            int32_t tgt = (int32_t)st->source_target_slot;
            uint32_t src = (uint32_t)(st->source_cursor % P0_SRC_USER_COUNT);
            p0_face_grid_close(st);
            if (out_ev) {
                out_ev->action        = (uint32_t)P0_GRID_ACT_START_ENROLL;
                out_ev->target_slot   = tgt;
                out_ev->enroll_source = src;
                out_ev->dirty         = 1u;
            }
            return 1;
        }
    }

    if (dirty) {
        st->dirty_seq++;
        if (out_ev) out_ev->dirty = 1u;
    }
    return 1;
}

/* ============================================================================
 * 3. Registration pages in the stock popup style, 600x380
 * ============================================================================ */

#define PANEL 0, 0, (int)P0_GRID_W, (int)P0_GRID_H, 255u
#define DIM   0x888888u
#define HINT_Y 348

/* Same box, icon and key guides as the stock "delete this photo" message. */
P0_UX_FONT_SEC void p0_draw_delete_confirm_overlay(uint8_t *rgba, uint32_t w, uint32_t h, const char *text) {
    if (!rgba || w < 240u || h < 200u) return;
    z8_face_dialog(rgba, w, h, Z8_FACE_DLG_ERROR, text, "",
                   Z8_FACE_ICON_TRASH, P0_F20_DEL_CONFIRM_YES, Z8_FACE_ICON_MENU, P0_F20_DEL_CONFIRM_CANCEL);
}

static void grid_photo(uint8_t *rgba, const Z8FaceVault *vault, unsigned slot, int x, int y, int side, int enabled) {
    const uint16_t *photo = p0_core_thumb(vault, slot);
    if (photo) {
        grid_blit_thumb_scaled(rgba, x, y, side, side, photo, !enabled);
        return;
    }
    z8_face_fill(rgba, P0_GRID_W, P0_GRID_H, x, y, side, side, 0x222222);
    int w = z8_face_width(P0_F20_NO_PHOTO, 28);
    z8_face_line(rgba, P0_GRID_W, P0_GRID_H, x + (side - w) / 2, x + side, y + side / 2, P0_F20_NO_PHOTO, 28, DIM);
}

static void grid_render_tile(uint8_t *rgba, const Z8FaceVault *vault,
                             const P0GridPersonSlot *ps, uint32_t slot, int is_sel, int add) {
    const int tw = 140, th = 134, tx = 14 + (int)(slot & 3u) * 144, ty = 52 + (int)(slot >> 2) * 138;
    const uint32_t w = P0_GRID_W, h = P0_GRID_H;
    if (!ps->valid && !add) {
        z8_face_fill(rgba, w, h, tx, ty, tw, th, 0x111111);
        return;
    }
    z8_face_fill(rgba, w, h, tx, ty, tw, th, is_sel ? 0xfbd624 : 0x222222);
    if (is_sel) z8_face_fill(rgba, w, h, tx + 3, ty + 3, tw - 6, th - 39, 0x222222);
    uint32_t ink = is_sel ? 0u : ps->valid && !ps->enabled ? DIM : 0xffffffu;
    char name[24];
    const char *text = P0_F20_DIR_TITLE_NEW;
    int star = 0;
    if (ps->valid) {
        grid_photo(rgba, vault, slot, tx + (tw - 95) / 2, ty + 3, 95, ps->enabled);
        text = z8_face_person(name, slot + 1u, ps->label);
        star = slot == 0u ? z8_face_icon_width(Z8_FACE_ICON_STAR) + 6 : 0;
    } else {
        uint32_t v = is_sel ? 0xffffffu : 0xbfbfbfu;
        z8_face_fill(rgba, w, h, tx + tw / 2 - 16, ty + 48, 32, 4, v);
        z8_face_fill(rgba, w, h, tx + tw / 2 - 2, ty + 34, 4, 32, v);
    }
    int size = 30;
    while (size > 16 && z8_face_width(text, size) > tw - 10 - star) --size;
    int x = tx + (tw - star - z8_face_width(text, size)) / 2, cy = ty + th - 18;
    if (star) {
        uint8_t v = (uint8_t)ink;
        z8_face_icon(rgba, w, h, x, cy - 10, Z8_FACE_ICON_STAR, v, v, v);
    }
    z8_face_line(rgba, w, h, x + star, tx + tw, cy, text, size, ink);
}

/* Person actions and photo source. Both are the stock list popup. The selected
 * person stays beside the rows. A picker target can differ from the cursor. */
static void grid_person_page(uint8_t *rgba, const P0FaceGridState *st,
                             const Z8FaceVault *vault, const P0GridPersonSlot *slots) {
    const uint32_t w = P0_GRID_W, h = P0_GRID_H;
    int picking = st->mode == P0_GRID_MODE_SOURCE_PICK;
    int slot = picking ? st->source_target_slot : (st->cursor & 7);
    int person = (unsigned)slot < P0_GRID_SLOTS;
    char name[24];
    const char *title = P0_F20_PICK_TITLE_NEW;
    if (person) {
        const P0GridPersonSlot *ps = slots + slot;
        title = z8_face_person(name, (unsigned)slot + 1u, ps->label);
        if (picking) {
            z8_face_line(rgba, w, h, 584 - z8_face_width(title, Z8_FACE_EM), 590, 28, title, Z8_FACE_EM, 0xbfbfbf);
            title = P0_F20_PICK_TITLE_ADD;
        }
        grid_photo(rgba, vault, (unsigned)slot, 14, 60, 174, ps->enabled);
        char count[] = P0_F20_SAMPLES " 0/4";
        count[sizeof(count) - 4] += (char)(ps->core_count > 4 ? 4 : ps->core_count);
        z8_face_line(rgba, w, h, 14 + (174 - z8_face_width(count, 30)) / 2, 190, 260, count, 30, 0xbfbfbf);
    }
    z8_face_line(rgba, w, h, 14, 420, 28, title, Z8_FACE_EM, 0xffffff);

    const char *items[P0_QACT_COUNT] = {
        (person && slots[slot].core_count >= 4u) ? P0_F20_ACT_REPLACE_SAMPLE : P0_F20_ACT_ADD_SAMPLE,
        P0_F20_ACT_VIEW_SAMPLES,
        slot > 0 ? P0_F20_ACT_PIN_TOP
                 : ((person && !slots[slot].enabled) ? P0_F20_ACT_TOGGLE_ON : P0_F20_ACT_TOGGLE_OFF),
        P0_F20_ACT_DELETE
    };
    if (picking) {
        items[0] = person ? P0_F20_SRC_PHOTO_ADD : P0_F20_SRC_PHOTO_NEW;
        items[1] = person ? P0_F20_SRC_ALBUM_ADD : P0_F20_SRC_ALBUM;
    }
    unsigned cursor = picking ? st->source_cursor : st->action_cursor;
    for (unsigned i = 0; i < (picking ? P0_SRC_USER_COUNT : P0_QACT_COUNT); ++i)
        z8_face_row(rgba, w, h, person ? 202 : 14, 60 + (int)i * 59, 586, items[i], i == cursor,
                    picking || i != P0_QACT_PIN_OR_TOGGLE);
    int right = z8_face_hint(rgba, w, h, 588, HINT_Y, Z8_FACE_ICON_OK, P0_F20_DIR_BTN_CONFIRM);
    z8_face_hint(rgba, w, h, right, HINT_Y, Z8_FACE_ICON_MENU, P0_F20_DIR_BTN_CANCEL);
}

void p0_face_grid_render_rgba(const P0FaceGridState  *st,
                              const Z8FaceVault      *vault,
                              const P0GridPersonSlot  slots[P0_GRID_SLOTS],
                              uint64_t                now_us,
                              uint8_t                *rgba_out) {
    if (!rgba_out) return;
    memset(rgba_out, 0, P0_GRID_BYTES);
    if (!st || !slots) return;

    const uint32_t w = P0_GRID_W, h = P0_GRID_H;
    const uint32_t cur = st->cursor & 7u;
    char name[24];
    P0GStr text;
    z8_face_box(rgba_out, w, h, PANEL);
    int asking = st->mode == (uint8_t)P0_GRID_MODE_DEL_CONFIRM;
    if (st->mode == P0_GRID_MODE_SOURCE_PICK || st->mode == P0_GRID_MODE_ACTIONS ||
        (asking && (st->ui_flags & P0_GRID_FLAG_DEL_FROM_ACT) != 0u)) {
        grid_person_page(rgba_out, st, vault, slots);
    } else {
        const unsigned add = grid_add_slot(slots);
        z8_face_line(rgba_out, w, h, 14, 400, 28, P0_F20_GRID_TITLE, Z8_FACE_EM, 0xffffff);
        /* The result of the last action takes the place of the counter. */
        char count[] = "0/8";
        count[0] += (char)add;
        const char *note = count;
        if (st->toast != (uint8_t)P0_GRID_TOAST_NONE && (st->toast_until_us == 0u || now_us < st->toast_until_us))
            note = st->toast == (uint8_t)P0_GRID_TOAST_PINNED      ? P0_F20_PINNED_OK :
                   st->toast == (uint8_t)P0_GRID_TOAST_ALREADY_TOP ? P0_F20_ALREADY_TOP :
                   st->toast == (uint8_t)P0_GRID_TOAST_DELETED     ? P0_F20_DELETED_OK :
                   slots[0].enabled                                ? P0_F20_ENABLED_OK : P0_F20_DISABLED_OK;
        z8_face_line(rgba_out, w, h, 584 - z8_face_width(note, Z8_FACE_EM), 590, 28, note, Z8_FACE_EM,
                     note == count ? 0xbfbfbf : 0xffffff);
        for (uint32_t s = 0u; s < P0_GRID_SLOTS; ++s)
            grid_render_tile(rgba_out, vault, &slots[s], s, s == cur, s == add);
        int right = z8_face_hint(rgba_out, w, h, 588, HINT_Y, Z8_FACE_ICON_OK,
                                 slots[cur].valid ? P0_F20_KEY_MENU : P0_F20_DIR_TITLE_NEW);
        if (slots[cur].valid) {
            right = z8_face_hint(rgba_out, w, h, right, HINT_Y, Z8_FACE_ICON_DISP, P0_F20_SAMPLES);
            right = z8_face_hint(rgba_out, w, h, right, HINT_Y, Z8_FACE_ICON_TRASH, P0_F20_KEY_DELETE);
        }
        z8_face_hint(rgba_out, w, h, right, HINT_Y, Z8_FACE_ICON_MENU, P0_F20_DIR_BTN_CLOSE);
    }
    if (!asking) return;
    gstr_init(&text);
    gstr_cat(&text, P0_F20_DEL_PERSON);
    gstr_cat(&text, z8_face_person(name, cur + 1u, slots[cur].label));
    gstr_cat(&text, "?");
    p0_draw_delete_confirm_overlay(rgba_out, w, h, text.buf);
}
