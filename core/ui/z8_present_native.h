/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_PRESENT_NATIVE_H
#define Z8_PRESENT_NATIVE_H
#include "z8_present_scene.h"
#include "z8_output.h"
#include "z8_display_vg.h"

#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
#include "z8_backend.h"
#endif

/* One zero-initialized instance per page lifetime. The scene route requires
 * two independent command/data buffers. Only write to the back buffer.
 * Call on the owner thread outside the native GUI lock. Keep the instance,
 * gate (if supplied) and storage alive until release succeeds. */
typedef struct {
    FxNativeDisplay display;
    FxScene buffers[2];
    ZpFrame frame;
    ZpRaster raster;
    void *host;
    uint32_t generation;
    ZpOutput output; /* epoch zero selects the full surface for scenes only */
#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
    const ZpBackend *backend;
    void *backend_context;
    ZpVg vg;
    ZpPaintTarget target;
    uint32_t delay_ms;
    uint8_t busy;
    uint8_t defer_present;
    uint8_t defer_armed;
#endif
} ZpNative;

#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
/* Set a valid output before binding. Keep the table and context alive through
 * successful release. Binding requests the first frame. Present forces one. */
FxResult zp_native_set_backend(ZpNative *, const ZpBackend *, void *context);
/* Only request is safe outside the owner. It latches work without waking a
 * sleeping task. Use the owner's event queue for cross-task notifications. */
void zp_native_request(ZpNative *);
int zp_native_due(const ZpNative *, uint32_t now_ms);
uint32_t zp_native_wait(const ZpNative *, uint32_t now_ms, uint32_t stock_ms);
#endif

/* Call with the outgoing view still alive. On success open a new session
 * using the controller's retained focus. On FX_BUSY keep storage and retry. */
FxResult zp_native_retarget(ZpNative *, ZpSession *, const ZpView *old, const ZpOutput *next);
FxResult zp_native_present(ZpNative *, void *page, ZpSession *, const ZpView *, uint32_t now_ms);
FxResult zp_native_release(ZpNative *);
#endif
