/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_PRESENT_SCENE_H
#define Z8_PRESENT_SCENE_H
#include "z8_present.h"
#include "z8_display_scene.h"

/* Host resource resolver writes top-down RGBA8 into a tightly packed box.
 * The buffer is cleared first. Return zero if a resource cannot be drawn. */
typedef int (*ZpRaster)(void *host, const ZpCommand *, uint8_t *pixels);
int zp_scene(ZpSession *, const ZpView *, const ZpFrame *, FxScene *scratch,
             ZpRaster raster, void *host);
#endif
