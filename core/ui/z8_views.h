/* SPDX-License-Identifier: GPL-3.0-only */
/* Shared IDs for the native menu and optional presenters. */
#ifndef Z8_VIEWS_H
#define Z8_VIEWS_H
enum Z8UiView {
#define Z8UI_PAGE(id, number, name, source) VIEW_##id = number,
#define Z8UI_LEGACY(id, number) VIEW_##id = number,
#include "pages.def"
#undef Z8UI_PAGE
#undef Z8UI_LEGACY
};
enum {
    Z8UI_VIEW_COUNT = 0
#define Z8UI_PAGE(id, number, name, source) + 1
#define Z8UI_LEGACY(id, number) + 1
#include "pages.def"
#undef Z8UI_PAGE
#undef Z8UI_LEGACY
};

#endif
