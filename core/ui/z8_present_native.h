/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_PRESENT_NATIVE_H
#define Z8_PRESENT_NATIVE_H
#include "z8_present_scene.h"
#include "z8_output.h"
#include "z8_display_vg.h"

#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
/* Borrowed for paint() only. Coordinates refer to the attached GUI plane. */
typedef struct {
    const FxNativeDisplayProfile *vg;
    ZpOutput output;
    ZpRect viewport;
    uint32_t generation, now_ms;
} ZpPaintTarget;

typedef struct {
    /* Owner before GUI lock. Optional. Relative to now_ms. Zero schedules
     * the next millisecond, UINT32_MAX waits for an explicit request. */
    FxResult (*update)(void *, const ZpView *, uint32_t now_ms, uint32_t *next_ms);
    /* Synchronous native draw. No widget updates, blocking or recursive entry. */
    FxResult (*paint)(void *, const ZpPaintTarget *);
} ZpBackend;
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
    ZpPaintTarget target;
    uint32_t delay_ms;
    uint8_t busy;
#endif
} ZpNative;

#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
/* Set a valid output before binding. Keep the table and context alive through
 * successful release. Binding requests the first frame. Present forces one. */
FxResult zp_native_set_backend(ZpNative *, const ZpBackend *, void *context);
uint32_t zp_clock_from_ticks(uint64_t ticks, uint32_t hz);
uint32_t zp_clock_ms(void);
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
