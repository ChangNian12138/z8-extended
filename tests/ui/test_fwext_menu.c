// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#define main fwext_menu_sim_main
#include "menu_sim.c"
#undef main

static unsigned request, source, status, internal;
int fx_internal(void) { return internal; }
uint32_t fx_maintenance(void) { return request >= FX_COLLECT && request <= FX_INSPECT; }
uint32_t fx_source(void) { return source; }
uint32_t fx_status(void) { return status; }
void fx_request(uint32_t a) { request = a; }

static void choose(unsigned row, unsigned page) {
    ExtUiCtx *u = ui_ctx_get(0);
    assert(u && u->active && row < u->row_count);
    ExtMenuAction a = {(uint8_t *)&g_page, 0x286u, UI_STAY};
    select_row(row);
    ext_menu_activate(&a);
    assert(a.target == UI_STAY && u->view == page);
}
int main(void) {
    for (unsigned lang = 0; lang < 4; ++lang) {
        settings_default();
        ExtUiCtx *slots = open_page(VIEW_C64, k_langs[lang].id);
        for (internal = 0; internal < 2; ++internal) {
            WBuf row, want;
            source = !internal;
            format_row(slots, &g_snap, 5, slots->language, &row);
            wb_init(&want);
            wb_cat_w(&want, pick4(internal ? &k_c64_body_sync : &k_c64_sync, slots->language));
            assert(row.len == want.len && !memcmp(row.buf, want.buf, row.len * sizeof(row.buf[0])));
            if (internal) {
                format_row(slots, &g_snap, 7, slots->language, &row);
                wb_init(&want);
                wb_kv_lbl(&want, &k_c64_store, &k_body_src, slots->language);
                assert(row.len == want.len && !memcmp(row.buf, want.buf, row.len * sizeof(row.buf[0])));
            }
        }
        internal = 0;
        ExtUiCtx *u = open_page(VIEW_DIAG, k_langs[lang].id);
        assert(u->row_count == 14 && u->keys[4] == 12 && u->keys[5] == 13);
        request = source = 0;
        for (status = 0; status < FX_STATES; ++status) {
            WBuf actual, expected;
            format_row(u, &g_snap, 13, u->language, &actual);
            wb_init(&expected);
            if (status)
                wb_kv_lbl(&expected, &k_import, &k_progress[status], u->language);
            else
                wb_cat_w(&expected, pick4(&k_import, u->language));
            assert(actual.arrow && actual.len == expected.len &&
                   !memcmp(actual.buf, expected.buf, actual.len * sizeof(actual.buf[0])));
        }
        status = FX_IDLE;
        choose(5, VIEW_OPTIONS);
        choose(0, VIEW_DIAG);
        assert(!request);
        choose(5, VIEW_OPTIONS);
        choose(1, VIEW_DIAG);
        assert(request == FX_IMPORT);
        choose(5, VIEW_OPTIONS);
        choose(2, VIEW_DIAG);
        assert(request == FX_IMPORT_FACES);
        choose(5, VIEW_OPTIONS);
        choose(3, VIEW_DIAG);
        assert(request == FX_IMPORT_APPS);
        choose(5, VIEW_OPTIONS);
        choose(4, VIEW_DIAG);
        assert(request == FX_IMPORT_ALL);
        choose(4, VIEW_OPTIONS);
        choose(1, VIEW_DIAG);
        assert(request == FX_USE_BODY);
        source = 1;
        choose(4, VIEW_OPTIONS);
        choose(0, VIEW_DIAG);
        assert(request == FX_USE_CARD);
        request = 0;
        choose(6, VIEW_OPTIONS);
        choose(2, VIEW_OPTIONS);
        assert(!request && u->options.selected == 0 && u->options.count == 2);
        choose(0, VIEW_DIAG);
        assert(!request);
        choose(6, VIEW_OPTIONS);
        choose(2, VIEW_OPTIONS);
        choose(1, VIEW_DIAG);
        assert(request == FX_PURGE);
        choose(6, VIEW_OPTIONS);
        choose(1, VIEW_DIAG);
        assert(request == FX_COLLECT);
        choose(6, VIEW_OPTIONS);
        choose(3, VIEW_DIAG);
        assert(request == FX_RESUME);
        choose(6, VIEW_OPTIONS);
        choose(4, VIEW_DIAG);
        assert(request == FX_INSPECT);
        g_snap.safe_bypass = 1;
        g_snap.bypass_reason = Z8_NF_BYPASS_SAFE_FLAG;
        assert(open_page(VIEW_DIAG, k_langs[lang].id)->row_count == 4);
    }
    puts("FWEXT menu: four languages, cancel, consent, source and SAFE.FLAG OK");
}
