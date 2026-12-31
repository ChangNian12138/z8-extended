/* SPDX-License-Identifier: GPL-3.0-only
 * LiveView Face Overlay entry thunks to the shared Z8UI LVGL host.
 * Heavy 5-scene model building lives in modules/face-priority/ui/z8_face_lvgl_adapter.c.
 */
#include "z8_face_lvgl_bridge.h"

#include <stddef.h>
#include <stdint.h>

#include "z8ui_entry_abi.h"
#include "z8ui_shared_host.h"

#ifndef V71R7_HOST_TEST
#define Z8_ROM_LANGUAGE() (((uint32_t (*)(void))(uintptr_t)UINT64_C(0x4032db54))())
#else
extern uint32_t z8_face_bridge_test_lang(void);
#define Z8_ROM_LANGUAGE() z8_face_bridge_test_lang()
#endif

extern const Z8UiEntryTableAbi z8ui_entry_table;

static const Z8UiEntryTableAbi *z8_face_entry_get(void) {
    const Z8UiEntryTableAbi *tbl = &z8ui_entry_table;
    if (tbl->magic != Z8UI_ENTRY_ABI_MAGIC || tbl->version != Z8UI_ENTRY_ABI_VERSION ||
        tbl->struct_size < sizeof(Z8UiEntryTableAbi) ||
        !tbl->host_paint_face_overlay || !tbl->host_release_face_overlay || !tbl->host_prepare_face_overlay) {
        return NULL;
    }
    return tbl;
}

int z8_face_lvgl_prepare(uint32_t status, uint32_t vw, uint32_t vh,
                         uint16_t rot_deg, uint8_t *out_clear_transp) {
    const Z8UiEntryTableAbi *tbl = z8_face_entry_get();
    if (!tbl) return 0;
    void *host = z8_z8ui_shared_host_get(Z8_ROM_LANGUAGE());
    if (!host) return 0;
    return tbl->host_prepare_face_overlay(host, status, vw, vh, rot_deg, out_clear_transp);
}

uint32_t z8_face_lvgl_paint_locked(int32_t vx, int32_t vy,
                                   int32_t vw, int32_t vh,
                                   int32_t surf_h, uint8_t clear_transp) {
    const Z8UiEntryTableAbi *tbl = z8_face_entry_get();
    if (!tbl) return 3u;
    void *host = z8_z8ui_shared_host_peek();
    if (!host) return 3u;
    return tbl->host_paint_face_overlay(host, NULL, vx, vy, vw, vh, surf_h, clear_transp);
}

uint32_t z8_face_lvgl_release_locked(void) {
    const Z8UiEntryTableAbi *tbl = z8_face_entry_get();
    if (!tbl) return 0u;
    void *host = z8_z8ui_shared_host_peek();
    if (!host) return 0u;
    return tbl->host_release_face_overlay(host, NULL);
}
