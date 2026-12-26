/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#define Z8_BIRD_AF
#include "ext_menu_ui.c"

int sq_native_lookup_text(int32_t lang, uint32_t id, const uint16_t **text, uint32_t *bytes) {
    return 0;
}

int main(void) {
    ExtSnapshot snap = {0};
    const unsigned langs[] = {EXT_LANG_EN, EXT_LANG_ZH_CN, EXT_LANG_ZH_TW, EXT_LANG_JA};
    unsigned char used[H_COUNT] = {0};
    for (unsigned safe = 0; safe <= 2; ++safe) {
        snap.safe_bypass = !!safe;
        for (unsigned view = 0; view <= VIEW_VIDEO_DUAL; ++view) {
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
    snap.safe_bypass = 0;
#if Z8_VIDEO_DUAL
    assert(view_row_count(VIEW_ROOT, &snap) == 11u);
    assert(view_row_count(VIEW_VIDEO_DUAL, &snap) == 3u);
#else
    assert(view_row_count(VIEW_ROOT, &snap) == 10u);
#endif
    snap.safe_bypass = 1;
    assert(view_row_count(VIEW_ROOT, &snap) == 4u);
    snap.safe_bypass = 0;
#if Z8_VIDEO_DUAL
    assert(help_for_row(VIEW_ROOT, 8, 0, 0) == &help_labels[H_vdc]);
    assert(help_for_row(VIEW_ROOT, 9, 0, 0) == &help_labels[H_diag]);
    assert(help_for_row(VIEW_ROOT, 10, 0, 0) == &help_labels[H_back]);
    assert(help_for_row(VIEW_VIDEO_DUAL, 0, 0, 0) == &help_labels[H_back]);
    assert(help_for_row(VIEW_VIDEO_DUAL, 1, 0, 0) == &help_labels[H_vdc_raw]);
    assert(help_for_row(VIEW_VIDEO_DUAL, 2, 0, 0) == &help_labels[H_vdc_std]);
#else
    assert(help_for_row(VIEW_ROOT, 8, 0, 0) == &help_labels[H_diag]);
    assert(help_for_row(VIEW_ROOT, 9, 0, 0) == &help_labels[H_back]);
    for (unsigned r = 0; r < view_row_count(VIEW_ROOT, &snap); ++r) {
        assert(help_for_row(VIEW_ROOT, r, 0, 0) != &help_labels[H_vdc]);
    }
#endif
    {
        const unsigned vdc_helps[] = {H_vdc, H_vdc_raw, H_vdc_std};
        for (unsigned i = 0; i < 3; ++i) {
            for (unsigned l = 0; l < 4; ++l) {
                const uint16_t *s = pick4(&help_labels[vdc_helps[i]], langs[l]);
                unsigned len = 0, lines = 1;
                while (s[len]) {
                    if (s[len] == (uint16_t)'\n') ++lines;
                    ++len;
                }
                assert(len > 0 && len <= 256);
                assert(lines <= 6);
            }
        }
    }
    for (unsigned l = 0; l < 4; ++l) {
        for (unsigned id = 0x1f54; id <= 0x1f5a; ++id) {
            const uint16_t *text;
            uint32_t bytes;
            assert(v71nf_ext_menu_lookup_text(langs[l], id, &text, &bytes));
            assert(bytes && !text[bytes / 2]);
            for (unsigned j = 0; j < H_COUNT; ++j)
                if (pick4(&help_labels[j], langs[l]) == text) used[j] = 1;
        }
        for (unsigned j = 0; j < H_COUNT; ++j) {
#if !Z8_VIDEO_DUAL
            if (j == H_vdc) {
                assert(!used[j] && *pick4(&help_labels[j], langs[l]));
                continue;
            }
#endif
            assert(used[j] && *pick4(&help_labels[j], langs[l]));
        }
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
    return 0;
}
