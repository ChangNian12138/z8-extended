/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_IMENU_H
#define Z8_IMENU_H
#include <stdint.h>

/* The shooting menu can temporarily use native indices for other actions.
 * GUI, key and redraw tasks must agree about which slots still belong to
 * f1/g1. Each window uses native indices 0..11. */
enum { Z8_IMENU_ORIGINAL, Z8_IMENU_NATIVE, Z8_IMENU_MODULE };
void z8_imenu_set_overlay(uint32_t mask, uint32_t modules);
void z8_imenu_set_video_icon(unsigned index, uintptr_t icon);
uintptr_t z8_imenu_video_icon(unsigned index);
int z8_imenu_overlay(uint32_t index);
void z8_imenu_set_editing(int kind);
int z8_imenu_editing(void);
#endif
