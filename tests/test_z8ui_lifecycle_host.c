/* SPDX-License-Identifier: GPL-3.0-only
 * Host ASan+UBSan regression tests for Z8UI LVGL lifecycle:
 *  - icon32_z8ui_finish_hide(): preserves z8ui_release_pending when LiveView exits
 *    without a valid VG context, when erase fails or is occluded, or when pending
 *    release flush fails.
 *  - z8_z8ui_shared_host_get(): retries font registration on subsequent calls when
 *    initial host_set_fonts() fails, and updates font_lang on language change.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define Z8_UI_LVGL 1
#define V71R7_HOST_TEST 1

#include "z8_nf_shared.h"
#include "z8_font.h"
#include "z8ui_entry_abi.h"
#include "z8ui_shared_host.h"
#include "z8_face_lvgl_bridge.h"
#include "icon32_alpha.h"

Z8NfControlState z8_nf_host_ctrl;
Z8UiSharedState z8_z8ui_host_state;

static uint32_t g_test_lang = 1u;
static void *g_allocs[16];
static size_t g_alloc_count = 0u;

uint32_t z8_face_bridge_test_lang(void) { return g_test_lang; }
void *z8_face_bridge_test_alloc(uint32_t sz, uint32_t fl) {
    (void)fl;
    void *p = calloc(1u, sz);
    assert(p != NULL && g_alloc_count < 16u);
    g_allocs[g_alloc_count++] = p;
    return p;
}

static int g_chain_init_calls = 0;
static int g_set_fonts_calls = 0;
static uint32_t g_set_fonts_rc = 0u;

static bool mock_chain_init_stock(z8_font_chain_t *out, uint32_t lang, uint16_t px) {
    (void)lang;
    ++g_chain_init_calls;
    memset(out, 0, sizeof(*out));
    out->line_height = px;
    out->base_line = (uint16_t)(px - 4u);
    return true;
}

static bool mock_get_metrics(const z8_font_chain_t *c, uint32_t cp, z8_font_metrics_t *out) {
    (void)c; (void)cp; (void)out;
    return false;
}

static bool mock_rasterize_a8(const z8_font_chain_t *c, z8_font_scratch_t *s,
                              uint32_t cp, uint8_t *dst, uint32_t stride,
                              uint16_t bw, uint16_t bh) {
    (void)c; (void)s; (void)cp; (void)dst; (void)stride; (void)bw; (void)bh;
    return false;
}

const z8_font_entry_table_t z8_font_entry_table = {
    .magic = Z8_FONT_ENTRY_MAGIC,
    .version = Z8_FONT_ENTRY_VERSION,
    .struct_size = (uint32_t)sizeof(z8_font_entry_table_t),
    .chain_init_stock = mock_chain_init_stock,
    .get_metrics = mock_get_metrics,
    .rasterize_a8 = mock_rasterize_a8,
};

static int mock_prepare_face(void *h, uint32_t s, uint32_t w, uint32_t ht, uint16_t r, uint8_t *c) {
    (void)h; (void)s; (void)w; (void)ht; (void)r; (void)c;
    return 1;
}
static uint32_t mock_paint_face(void *h, const void *p, int32_t x, int32_t y, int32_t w, int32_t ht, int32_t sh, uint8_t c) {
    (void)h; (void)p; (void)x; (void)y; (void)w; (void)ht; (void)sh; (void)c;
    return 0u;
}
static uint32_t mock_release_face(void *h, const void *p) { (void)h; (void)p; return 0u; }
static uint32_t mock_set_fonts(void *h,
                               const Z8UiAbiFontProvider *p0, int32_t lh0, int32_t bl0,
                               const Z8UiAbiFontProvider *p1, int32_t lh1, int32_t bl1,
                               const Z8UiAbiFontProvider *p2, int32_t lh2, int32_t bl2) {
    (void)h; (void)p0; (void)lh0; (void)bl0; (void)p1; (void)lh1; (void)bl1;
    (void)p2; (void)lh2; (void)bl2;
    ++g_set_fonts_calls;
    return g_set_fonts_rc;
}

const Z8UiEntryTableAbi z8ui_entry_table = {
    .magic = Z8UI_ENTRY_ABI_MAGIC,
    .version = Z8UI_ENTRY_ABI_VERSION,
    .struct_size = (uint32_t)sizeof(Z8UiEntryTableAbi),
    .host_bytes = 64u,
    .host_set_fonts = mock_set_fonts,
    .host_prepare_face_overlay = mock_prepare_face,
    .host_paint_face_overlay = mock_paint_face,
    .host_release_face_overlay = mock_release_face,
};

static void test_icon32_z8ui_finish_hide(void) {
    uint8_t face_mode, release_pending;

    /* 1. Active face overlay exiting without valid VG context -> must arm release_pending */
    face_mode = 1u; release_pending = 0u;
    icon32_z8ui_finish_hide(&face_mode, &release_pending, 0u, 0u, 0u);
    assert(face_mode == 0u && release_pending == 1u);

    /* 2. Active face overlay with valid VG context but erase failed/occluded -> arm release_pending */
    face_mode = 1u; release_pending = 0u;
    icon32_z8ui_finish_hide(&face_mode, &release_pending, 1u, 0u, 0u);
    assert(face_mode == 0u && release_pending == 1u);

    /* 3. Active face overlay cleanly erased & released -> clear release_pending */
    face_mode = 1u; release_pending = 1u;
    icon32_z8ui_finish_hide(&face_mode, &release_pending, 1u, 1u, 0u);
    assert(face_mode == 0u && release_pending == 0u);

    /* 4. Non-face mode with pending release where flush failed -> preserve release_pending */
    face_mode = 0u; release_pending = 1u;
    icon32_z8ui_finish_hide(&face_mode, &release_pending, 1u, 0u, 0u);
    assert(face_mode == 0u && release_pending == 1u);

    /* 5. Non-face mode with pending release where flush succeeded -> clear release_pending */
    face_mode = 0u; release_pending = 1u;
    icon32_z8ui_finish_hide(&face_mode, &release_pending, 1u, 0u, 1u);
    assert(face_mode == 0u && release_pending == 0u);

    /* 6. Non-face mode with pending release and no valid VG context -> preserve release_pending */
    face_mode = 0u; release_pending = 1u;
    icon32_z8ui_finish_hide(&face_mode, &release_pending, 0u, 0u, 0u);
    assert(face_mode == 0u && release_pending == 1u);
}

static void test_shared_host_font_init_retries_after_failure(void) {
    memset(&z8_z8ui_host_state, 0, sizeof(z8_z8ui_host_state));
    g_chain_init_calls = 0;
    g_set_fonts_calls = 0;

    /* First call: host_set_fonts fails (rc != 0) -> must NOT mark fonts ready */
    g_set_fonts_rc = 1u;
    void *h1 = z8_z8ui_shared_host_get(1u);
    assert(h1 != NULL);
    assert(g_set_fonts_calls == 1);
    assert(z8_z8ui_host_state.font_lang == 0u);

    /* Second call with same lang=1: must retry because initial registration failed */
    g_set_fonts_rc = 0u;
    void *h2 = z8_z8ui_shared_host_get(1u);
    assert(h2 == h1);
    assert(g_set_fonts_calls == 2);
    assert(z8_z8ui_host_state.font_lang == 1u);

    /* Third call with same lang=1: already ready, must not re-register */
    void *h3 = z8_z8ui_shared_host_get(1u);
    assert(h3 == h1);
    assert(g_set_fonts_calls == 2);

    /* Fourth call with lang=2: must re-register for the new language */
    void *h4 = z8_z8ui_shared_host_get(2u);
    assert(h4 == h1);
    assert(g_set_fonts_calls == 3);
    assert(z8_z8ui_host_state.font_lang == 2u);

    for (size_t i = 0u; i < g_alloc_count; ++i) free(g_allocs[i]);
    g_alloc_count = 0u;
}

int main(void) {
    test_icon32_z8ui_finish_hide();
    test_shared_host_font_init_retries_after_failure();
    printf("test_z8ui_lifecycle_host: ALL PASSED\n");
    return 0;
}
