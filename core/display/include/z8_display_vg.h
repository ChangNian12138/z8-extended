/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 YCX81 (z8-extended)
 *
 * Nikon Z8 C3.11 native OpenVG/GUI overlay attachment and presentation API.
 */
#ifndef Z8_DISPLAY_VG_H
#define Z8_DISPLAY_VG_H

#include "z8_display_menu.h"
#include "z8_display_scene.h"
#include <stddef.h>
#include <stdatomic.h>

/* Target-pinned Nikon Z8 C3.11 GUI / OpenVG ROM & DRAM entry-point table. */
typedef struct {
    uintptr_t compound_draw;
    uintptr_t current_view_pointer;
    uintptr_t ram_begin;
    uintptr_t ram_end;
    uintptr_t native_menu_progress;
    uintptr_t gui_base_initialize;
    uintptr_t gui_bind_target;
    uintptr_t gui_draw_body;
    uintptr_t gui_extended_draw_body;
    uintptr_t gui_get_visible;
    uintptr_t gui_mark_object_dirty;
    uintptr_t gui_mutex;
    uintptr_t gui_object_insert;
    uintptr_t gui_object_remove;
    uintptr_t gui_set_visible;
    uintptr_t gui_target_dimensions;
    uintptr_t native_constant_paint_rectangle;
    uintptr_t native_current_page;
    uintptr_t native_global_surface;
    uintptr_t global_surface_index;
    uintptr_t shooting_view_id;
    uintptr_t native_global_target;
    uintptr_t gui_surface_initialize;
    uintptr_t native_graphics_current_device;
    uintptr_t native_graphics_target_enabled;
    uintptr_t native_graphics_target_enable;
    uintptr_t native_graphics_acquire;
    uintptr_t native_graphics_backing_rectangle;
    uintptr_t native_graphics_release;
    uintptr_t native_list_begin;
    uintptr_t native_list_count;
    uintptr_t native_list_next;
    uintptr_t native_menu_compositor_submit;
    uintptr_t native_menu_find_row_by_id;
    uintptr_t native_mutex_acquire;
    uintptr_t native_mutex_release;
    uintptr_t native_object_dispatch;
    uintptr_t native_rgba_float_conversion;
    uintptr_t native_transparent_clear_rectangle;
    uintptr_t native_view_id;
    uintptr_t native_view_state;
    uintptr_t row_draw;
    uintptr_t row_children_offset;
    uintptr_t second_compound_draw;
    uintptr_t vgAppendPathData;
    uintptr_t vgClear;
    uintptr_t vgClearPath;
    uintptr_t vgCreatePaint;
    uintptr_t vgCreatePath;
    uintptr_t vgDestroyPaint;
    uintptr_t vgDestroyPath;
    uintptr_t vgDrawPath;
    uintptr_t vgGetError;
    uintptr_t vgGetPaint;
    uintptr_t vgGetfv;
    uintptr_t vgGeti;
    uintptr_t vgSetPaint;
    uintptr_t vgSetParameterfv;
    uintptr_t vgSetParameteri;
    uintptr_t vgSetfv;
    uintptr_t vgSeti;
    uintptr_t vgCreateImage;
    uintptr_t vgDestroyImage;
    uintptr_t vgImageSubData;
    uintptr_t vgDrawImage;
    uintptr_t vgLoadMatrix;
    uintptr_t vgGetMatrix;
    uintptr_t vgGetPixels;
    uintptr_t vgSetPixels;
    /* Append only. The builder relocates several slots in the prefix. */
    uintptr_t vgSetiv;
    uintptr_t vgGetiv;
    uintptr_t vgGetVectorSize;
    uintptr_t vgChildImage;
} FxNativeDisplayProfile;

extern const FxNativeDisplayProfile fx_native_display_profile;

#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
/* Synchronous page draw. GUI, graphics and VG RPC are already held.
 * Borrow the VG context for this call only. The host finishes the frame. */
typedef FxResult (*FxNativePaint)(void *context, const FxNativeDisplayProfile *vg);
#endif

/* Retained overlay state embedded inside caller-owned DRAM structs.
 * The 0xC0-byte Nikon GUI base object MUST remain at byte offset 0. */
typedef struct {
    _Alignas(8) uint8_t object[0xc0];
    void *page;
    void *surface;
    const FxDemoScene *scene;
    uint32_t width;
    uint32_t height;
    _Atomic uint32_t attached;
    uint32_t frames;
    uint32_t callbacks;
    uint32_t rectangles;
    uint32_t error;
    uint32_t restores;
    uint8_t segments[128u * 5u];
#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
    /* Reserve the final quad's 32 bytes for the painter. The two regions
     * never overlap, even when a scene reuses a previously bound display.
     * Live Photo and playback embed this struct in their cross-bank ABI. */
    uint32_t coordinates[127u * 8u];
    FxNativePaint paint;
    void *paint_context;
    _Atomic uint32_t repaint;   /* Owner consumes with atomic_exchange. */
    _Atomic uint32_t painting;
    _Atomic uint32_t paint_stage;
    FxResult paint_result;
#else
    uint32_t coordinates[128u * 8u];
#endif
    uint64_t original_objects[32][4];
    uint32_t original_object_count;
    uintptr_t application;
    uint32_t global_overlay;
    uint32_t original_visible;
    uint16_t viewport[4];
    _Atomic uint64_t *gate;
    _Atomic uint32_t readers;
    uint32_t exact_colors;
    uint32_t target[3];
    uint32_t target_was_enabled;
} FxNativeDisplay;

_Static_assert(offsetof(FxNativeDisplay, object) == 0u &&
               offsetof(FxNativeDisplay, coordinates) == 888u &&
               offsetof(FxNativeDisplay, original_objects) == 4984u &&
               sizeof(FxNativeDisplay) == 6072u, "native display ABI");

typedef struct {
    uintptr_t address;
    uint32_t id;
    uint32_t state;
} FxNativeView;

FxNativeView fx_native_current_view(void);
uint32_t fx_native_display_capabilities(void);
uint32_t fx_native_display_global_ready(void);
uint32_t fx_native_display_is_current(const FxNativeDisplay *disp);
uint32_t fx_native_display_is_current_locked(const FxNativeDisplay *disp);
FxResult fx_native_display_attach_global(FxNativeDisplay *disp, const FxDemoScene *scene);
FxResult fx_native_display_attach(FxNativeDisplay *disp, void *page, const FxDemoScene *scene);
FxResult fx_native_display_present(FxNativeDisplay *disp, const FxDemoScene *scene);
#define FX_NATIVE_EXACT_COLORS 1u
#define FX_NATIVE_QUIET_DETACH 2u

#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
#define FX_NATIVE_PAINT_IDLE  0u
#define FX_NATIVE_PAINT_ARMED 2u

/* Owner serializes attach, present and detach. Zero-initialize before attach. */
FxResult fx_native_display_attach_painter(FxNativeDisplay *disp, void *page,
                                          FxNativePaint paint, void *context);
FxResult fx_native_display_present_painter(FxNativeDisplay *disp);

/* Disarm a deferred direct-paint transition when releasing the display. */
static inline void fx_native_display_disarm_defer(FxNativeDisplay *disp)
{
    if (!disp) {
        return;
    }
    uint32_t exp = FX_NATIVE_PAINT_ARMED;
    (void)atomic_compare_exchange_strong(&disp->paint_stage, &exp, FX_NATIVE_PAINT_IDLE);
}

/* Quiet page-exit detach: remove painter object under gui_mutex without
 * clearing the native target, repainting the exiting page, or submitting
 * a blank frame right before Nikon transitions to the next menu page.
 * Kept inline so Stage 0 z8_display_lib stays within its ROM budget. */
static inline void fx_native_display_detach_quiet(FxNativeDisplay *disp)
{
    if (!disp || !disp->attached || disp->paint_stage != FX_NATIVE_PAINT_IDLE) {
        return;
    }
    const FxNativeDisplayProfile *p = &fx_native_display_profile;
    void (*acq)(void *) = (void (*)(void *))(uintptr_t)p->native_mutex_acquire;
    void (*rel)(void *) = (void (*)(void *))(uintptr_t)p->native_mutex_release;
    uint32_t (*rem)(void *, void *) =
        (uint32_t (*)(void *, void *))(uintptr_t)p->gui_object_remove;
    void *mtx = (void *)(uintptr_t)p->gui_mutex;
    if (acq) {
        acq(mtx);
    }
    if (disp->attached) {
        uint32_t removed = rem ? rem(disp->surface, disp->object) : 1u;
        if (!disp->paint || (removed & 1u)) {
            disp->paint = 0;
            disp->paint_context = 0;
            disp->attached = 0u;
            ++disp->restores;
        }
    }
    if (rel) {
        rel(mtx);
    }
}
#endif
void fx_native_display_detach(FxNativeDisplay *disp);
void *fx_native_display_current_page(uint32_t expected_id);

uint32_t fx_native_vg_create_path(uintptr_t vg_create_path_fn);

#endif /* Z8_DISPLAY_VG_H */
