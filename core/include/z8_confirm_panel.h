/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_CONFIRM_PANEL_H
#define Z8_CONFIRM_PANEL_H

/* Logical metrics for the playback and registration compositors. Keep the
 * shared geometry independent of the display buffer format and input API. */
#define Z8_PANEL_TITLE_H 54
#define Z8_PANEL_FOOT_H 46
#define Z8_PANEL_FRAME 2
#define Z8_PANEL_EDGE 120u
#define Z8_PANEL_BAR 43u
#define Z8_PANEL_ROW 34u
#define Z8_PANEL_YELLOW_R 251u
#define Z8_PANEL_YELLOW_G 214u
#define Z8_PANEL_YELLOW_B 36u
#define Z8_PANEL_BUTTON_W(w) ((w) >= 410 ? 188 : 164)
#define Z8_PANEL_BUTTON_H 52
#define Z8_PANEL_BUTTON_GAP 10
#define Z8_PANEL_BUTTON_TOP(bottom) ((bottom) - 120)
#define Z8_PANEL_INSET 4
#define Z8_PANEL_STROKE 2
#endif
