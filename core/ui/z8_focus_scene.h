/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_FOCUS_SCENE_H
#define Z8_FOCUS_SCENE_H
#include "z8_output.h"
#include "z8_display_scene.h"

/* Build in inactive storage. The global layer must support FX_SCENE_CAP_KEEP
 * and exact_colors. Region is the area covered by its native viewport in
 * output pixels (full panel or active image). Repaint/erase previous damage
 * separately. No live view background or stock AF state is owned here. */
int zf_scene(const ZpOutput *, const ZfView *, const ZpFrame *, ZpRect region, FxScene *);
#endif
