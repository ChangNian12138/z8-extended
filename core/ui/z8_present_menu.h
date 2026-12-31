/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_PRESENT_MENU_H
#define Z8_PRESENT_MENU_H
#include "z8_ui.h"
#include "z8_present.h"

/* Caller supplies one stable nonzero ID per declared row, including hidden rows.
 * The key table and the model are local to this build. */
typedef struct {
    ZpView view;
    ZpItem items[EXT_CHILD_ROWS];
    uint8_t shown[EXT_CHILD_ROWS];
} ZpMenu;
int zp_menu_bind(ZpMenu *, uint32_t generation, uint16_t page, const ExtSnapshot *,
                 const uint16_t *keys, unsigned key_count, uint16_t focus);
const Z8UiRow *zp_menu_row(const ZpMenu *, uint16_t id);
uint32_t zp_menu_press(const ZpMenu *, uint32_t generation, ZpReply, ExtSnapshot *);
#endif
