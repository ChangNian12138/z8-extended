/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#define Z8_BIRD_AF
#include "ext_menu_ui.c"

int sq_native_lookup_text(int32_t lang, uint32_t id, const uint16_t **text, uint32_t *bytes) {
    return 0;
}

/* Firmware symbols that the UI controller links against. Only z8_sq_is_enabled() runs here. */
int z8_sq_is_enabled(void) {
    return 1;
}
const Z8SqG2BtnInfo *z8_sq_g2_btn_info(uint32_t g2_bit) {
    (void)g2_bit;
    return NULL;
}
uint32_t z8_nf_ptp_status_ui(uint32_t *executions_out) {
    if (executions_out) *executions_out = 0u;
    return 0u;
}
const ExtMenuDescriptor v71nf_ext_child_desc = {0};
uint32_t ext_cfg_list_c64_slots(ExtC64SlotSummary *out, uint32_t cap) {
    (void)out;
    (void)cap;
    return 0u;
}
uint32_t ext_crc32_ieee(const uint8_t *p, uint32_t n) {
    (void)p;
    (void)n;
    return 0u;
}
void ext_cfg_snapshot(ExtSnapshot *out) {
    memset(out, 0, sizeof *out);
}

/* WBuf holds UTF-16LE text: buf[0..len) plus a terminator at buf[len]. */
static int wb_is_ascii(const WBuf *b, const char *s) {
    uint32_t n = 0u;
    for (; s[n] && n < b->len; ++n)
        if (b->buf[n] != (uint16_t)(uint8_t)s[n]) return 0;
    return n == b->len && !s[n] && !b->buf[b->len];
}

int main(void) {
    ExtSnapshot snap = {0};
    const unsigned langs[] = {EXT_LANG_EN, EXT_LANG_ZH_CN, EXT_LANG_ZH_TW, EXT_LANG_JA};
    unsigned char used[H_COUNT] = {0};
    for (unsigned safe = 0; safe <= 2; ++safe) {
        snap.safe_bypass = !!safe;
        for (unsigned view = 0; view <= VIEW_LIVE_FORMAT; ++view) {
            for (unsigned n = 0; n <= Z8_ENROLL_MAX_UI_PERSONS; ++n) {
                snap.fp_person_count = n;
                snap.c64_used_slots = n;
                unsigned count = view_row_count(view, &snap);
                assert(count <= EXT_CHILD_ROWS);
                for (unsigned i = 0; i < count; ++i) {
                    const ExtLabel4 *tip = help_for_row(view, i, safe, !n);
                    assert(tip != &k_help);
                    assert((tip == &help_labels[H_back]) == (view == VIEW_ROOT ? i == count-1 : i == 0));
                    used[tip - help_labels] = 1;
                }
            }
        }
    }
    assert(help_for_row(VIEW_AF_OPT, 1, 0, 0) == &help_labels[H_bird]);
    assert(help_for_row(VIEW_AF_OPT, 3, 0, 0) == &help_labels[H_follow]);
    assert(help_for_row(VIEW_AF_OPT, 4, 0, 0) == &help_labels[H_scene]);
    assert(help_for_row(VIEW_AF_OPT, 5, 0, 0) == &help_labels[H_style]);
    assert(help_for_row(VIEW_AF_MORE, 1, 0, 0) == &help_labels[H_lock]);
    for (unsigned l = 0; l < 4; ++l) {
        for (unsigned id = 0x1f54; id <= 0x1f5a; ++id) {
            const uint16_t *text;
            uint32_t bytes;
            assert(v71nf_ext_menu_lookup_text(langs[l], id, &text, &bytes));
            assert(bytes && !text[bytes / 2]);
            for (unsigned j = 0; j < H_COUNT; ++j)
                if (pick4(&help_labels[j], langs[l]) == text) used[j] = 1;
        }
        for (unsigned j = 0; j < H_COUNT; ++j)
            assert(used[j] && *pick4(&help_labels[j], langs[l]));
    }
    /* Gray: the scene with linking on; scene, style, stability and the eye row for birds */
    for (unsigned birds = 0; birds < 2; ++birds) {
        for (unsigned link = 0; link < 2; ++link) {
            unsigned main_gray = 0, more_gray = 0;
            snap.af_birds = birds;
            snap.af_follow_subject = link;
            for (unsigned i = 0; i < view_row_count(VIEW_AF_OPT, &snap); ++i)
                main_gray |= (unsigned)af_gray(&snap, af_row(VIEW_AF_OPT, i)) << i;
            for (unsigned i = 0; i < view_row_count(VIEW_AF_MORE, &snap); ++i)
                more_gray |= (unsigned)af_gray(&snap, af_row(VIEW_AF_MORE, i)) << i;
            assert(main_gray == (birds ? 0xf0u : link ? 0x10u : 0u));
            assert(more_gray == (birds ? 0xeu : 0u));
        }
    }
    /* Root: row 5 is the DX-lens FX switch, rows 6..10 move down by one */
    memset(&snap, 0, sizeof snap);
    assert(view_row_count(VIEW_ROOT, &snap) == 11u);
    assert(help_for_row(VIEW_ROOT, 4u, 0, 0) == &help_labels[H_vertical]);
    assert(help_for_row(VIEW_ROOT, 5u, 0, 0) == &help_labels[H_dx_fx]);
    assert(help_for_row(VIEW_ROOT, 6u, 0, 0) == &help_labels[H_sq]);
    assert(help_for_row(VIEW_ROOT, 9u, 0, 0) == &help_labels[H_diag]);
    assert(help_for_row(VIEW_ROOT, 10u, 0, 0) == &help_labels[H_back]);
    snap.safe_bypass = 1u;
    assert(view_row_count(VIEW_ROOT, &snap) == 4u);
    snap.safe_bypass = 0u;
    ExtUiCtx u;
    memset(&u, 0, sizeof u);
    WBuf b;
    format_row(&u, &snap, 4u, EXT_LANG_EN, &b);
    assert(wb_is_ascii(&b, "Portrait Video: Off"));
    format_row(&u, &snap, 5u, EXT_LANG_EN, &b);
    assert(wb_is_ascii(&b, "FX Area with DX Lens: Off"));
    snap.dx_fx_on = 1u;
    format_row(&u, &snap, 5u, EXT_LANG_EN, &b);
    assert(wb_is_ascii(&b, "FX Area with DX Lens: On"));
    format_row(&u, &snap, 6u, EXT_LANG_EN, &b);
    assert(wb_is_ascii(&b, "Slow & Quick (S&Q): Off"));
    format_row(&u, &snap, 9u, EXT_LANG_EN, &b);
    assert(wb_is_ascii(&b, "Diagnostics & Reset"));
    format_row(&u, &snap, 10u, EXT_LANG_EN, &b);
    assert(wb_is_ascii(&b, "Back"));
    return 0;
}
