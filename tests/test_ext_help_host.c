/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#define Z8_BIRD_AF
#include "ext_menu_ui.c"

/* Table pages carry their own help: tests/ui/test_z8_ui.c checks those, here they are empty. */
#define Z8UI_PAGE(id, number, name, source) const Z8UiPage z8ui_page_##name = { 0 };
#define Z8UI_LEGACY(id, number)
#include "pages.def"
#undef Z8UI_PAGE
#undef Z8UI_LEGACY

int sq_native_lookup_text(int32_t lang, uint32_t id, const uint16_t **text, uint32_t *bytes) {
    return 0;
}

int main(void) {
    ExtSnapshot snap = {0};
    const unsigned langs[] = {EXT_LANG_EN, EXT_LANG_ZH_CN, EXT_LANG_ZH_TW, EXT_LANG_JA};
    unsigned char used[H_COUNT] = {0};
    for (unsigned safe = 0; safe <= 2; ++safe) {
        snap.safe_bypass = !!safe;
        for (unsigned view = 0; view < Z8UI_VIEW_COUNT; ++view) {
            if (z8ui_page(view)) continue;
            for (unsigned n = 0; n <= Z8_ENROLL_MAX_UI_PERSONS; ++n) {
                snap.fp_person_count = n;
                snap.c64_used_slots = n;
                unsigned count = view_row_count(view, &snap);
                assert(count <= EXT_CHILD_ROWS);
                for (unsigned i = 0; i < count; ++i) {
                    const ExtLabel4 *tip = help_for_row(view, i, !n);
                    assert(tip != &k_help);
                    assert((tip == &help_labels[H_back]) == (i == 0));
                    used[tip - help_labels] = 1;
                }
            }
        }
    }
    assert(help_for_row(VIEW_AF_OPT, 1, 0) == &help_labels[H_bird]);
    assert(help_for_row(VIEW_AF_OPT, 3, 0) == &help_labels[H_follow]);
    assert(help_for_row(VIEW_AF_OPT, 4, 0) == &help_labels[H_scene]);
    assert(help_for_row(VIEW_AF_OPT, 5, 0) == &help_labels[H_style]);
    assert(help_for_row(VIEW_AF_MORE, 1, 0) == &help_labels[H_lock]);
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
    return 0;
}
