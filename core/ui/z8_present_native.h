/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_PRESENT_NATIVE_H
#define Z8_PRESENT_NATIVE_H
#include "z8_present_scene.h"
#include "z8_display_vg.h"

/* One zero-initialized instance per page lifetime. Supply two independent
 * command/data buffers. Only write to the back buffer while attached.
 * Call on the owner thread outside the native GUI lock. Keep the instance,
 * gate (if supplied) and storage alive until release succeeds. */
typedef struct {
    FxNativeDisplay display;
    FxScene buffers[2];
    ZpFrame frame;
    ZpRaster raster;
    void *host;
    uint32_t generation;
} ZpNative;

FxResult zp_native_present(ZpNative *, void *page, ZpSession *, const ZpView *, uint32_t now_ms);
FxResult zp_native_release(ZpNative *);
#endif
