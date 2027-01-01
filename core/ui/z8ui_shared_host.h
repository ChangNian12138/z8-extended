/* SPDX-License-Identifier: GPL-3.0-only
 * Shared Z8UI LVGL host singleton & 3-tier z8_font registration.
 */
#ifndef Z8UI_SHARED_HOST_H
#define Z8UI_SHARED_HOST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns the shared heap-allocated z8ui_overlay_host_t * (syncing 3-tier z8_font
 * to lang), or NULL if Z8UI entry table is absent or allocation fails. */
void *z8_z8ui_shared_host_get(uint32_t lang);

/* Returns the already-allocated shared host without allocating or touching fonts,
 * or NULL if not yet initialized. */
void *z8_z8ui_shared_host_peek(void);

#ifdef __cplusplus
}
#endif

#endif /* Z8UI_SHARED_HOST_H */
