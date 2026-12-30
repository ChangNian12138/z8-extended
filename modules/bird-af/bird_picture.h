/* SPDX-License-Identifier: GPL-3.0-only */

#ifndef BIRD_PICTURE_H
#define BIRD_PICTURE_H

#include <stdint.h>
#include "rules/bird.h"

enum { BIRD_OWN_W = 576, BIRD_OWN_H = 384 };
enum { FIELD_W = 384, FIELD_H = 256 };
struct bird_frame { int32_t w, h; };

enum { BIRD_PAIRS = CROP / 2 };
struct bird_colour { int32_t u, v, u0, v0; uint16_t pair[BIRD_PAIRS * BIRD_PAIRS]; };
struct bird_field { int32_t w, h, left, top; };
struct bird_tap { uint32_t seq, ms; uint64_t y, uv; uint16_t w, h, y_row, uv_row; struct bird_field field; };

int bird_tap(struct bird_tap *t, struct bird_frame frame);
struct bird_field bird_field_of(int w, int h, struct bird_frame frame);
int bird_copy(const struct bird_tap *t, const struct bird_area *a, uint8_t *plane);
int bird_take(const struct bird_tap *t, struct bird_crop *c, uint8_t *to, struct bird_point at, int pitch, struct bird_colour *q);
int bird_colours(struct bird_colour *q, const struct bird_crop *c, uint8_t *grey, struct bird_point at);
int bird_crop(const struct bird_tap *t, int x, int y, int w, int h, int to_w, int to_h, int16_t *out);

#endif
