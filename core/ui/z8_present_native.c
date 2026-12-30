/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_present_native.h"

#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
#if !__STDC_HOSTED__
uint32_t zp_clock_ms(void) {
    uint64_t ticks, hz;
    __asm__ volatile("isb; mrs %0, cntpct_el0; mrs %1, cntfrq_el0"
                     : "=r"(ticks), "=r"(hz) :: "memory");
    return zp_clock_from_ticks(ticks, (uint32_t)hz);
}
#endif

static uint32_t create_path(void) {
    return fx_native_vg_create_path(fx_native_display_profile.vgCreatePath);
}

/* Resolve only drawing functions once per binding. The native GUI profile
 * and the platform-specific float argument trampoline stay in the host. */
static void bind_graphics(ZpVg *out) {
    const FxNativeDisplayProfile *vg = &fx_native_display_profile;
#define BIND(name) out->name = (__typeof__(out->name))vg->name
    BIND(vgGetError);
    BIND(vgGeti);
    BIND(vgSeti);
    BIND(vgGetfv);
    BIND(vgSetfv);
    BIND(vgGetMatrix);
    BIND(vgLoadMatrix);
    BIND(vgClear);
    BIND(vgCreatePaint);
    BIND(vgDestroyPaint);
    BIND(vgGetPaint);
    BIND(vgSetPaint);
    BIND(vgSetParameterfv);
    BIND(vgSetParameteri);
    BIND(vgDestroyPath);
    BIND(vgClearPath);
    BIND(vgAppendPathData);
    BIND(vgDrawPath);
    BIND(vgCreateImage);
    BIND(vgDestroyImage);
    BIND(vgImageSubData);
    BIND(vgDrawImage);
    BIND(vgGetPixels);
    BIND(vgSetPixels);
    BIND(vgSetiv);
    BIND(vgGetiv);
    BIND(vgGetVectorSize);
    BIND(vgChildImage);
#undef BIND
    out->create_path = vg->vgCreatePath ? create_path : NULL;
}

void zp_native_request(ZpNative *n) {
    if (n) atomic_store_explicit(&n->display.repaint, 1, memory_order_release);
}

uint32_t zp_native_wait(const ZpNative *n, uint32_t now, uint32_t stock) {
    if (!n || !n->backend) return stock;
    int pending = atomic_load_explicit(&n->display.repaint, memory_order_acquire) != 0;
    return zp_refresh_wait(now, n->target.now_ms, n->delay_ms, stock, pending);
}

int zp_native_due(const ZpNative *n, uint32_t now) {
    return zp_native_wait(n, now, UINT32_MAX) == 0;
}

static int in_frame(const ZpNative *n) {
    return n->busy || atomic_load_explicit(&n->display.painting, memory_order_acquire);
}

FxResult zp_native_set_backend(ZpNative *n, const ZpBackend *b, void *context) {
    if (!n || !b || !b->paint) return FX_ARGUMENT;
    if (in_frame(n) || n->display.attached || n->backend) return FX_BUSY;
    if (!zp_output_valid(&n->output)) return FX_ARGUMENT;
    bind_graphics(&n->vg);
    n->backend = b;
    n->backend_context = context;
    n->delay_ms = UINT32_MAX;
    zp_native_request(n);
    return FX_OK;
}
#endif

#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
/* Quiet page-exit detach: remove painter object under gui_mutex without
 * clearing a1b441800, repainting the exiting page, or submitting a blank
 * frame right before Nikon transitions to the next menu page. */
static void quiet_detach_painter(FxNativeDisplay *d) {
    if (!d || !d->attached || d->paint_stage != 0u) return;
    const FxNativeDisplayProfile *p = &fx_native_display_profile;
    void (*acq)(void *) = (void (*)(void *))(uintptr_t)p->native_mutex_acquire;
    void (*rel)(void *) = (void (*)(void *))(uintptr_t)p->native_mutex_release;
    uint32_t (*rem)(void *, void *) =
        (uint32_t (*)(void *, void *))(uintptr_t)p->gui_object_remove;
    void *mtx = (void *)(uintptr_t)p->gui_mutex;
    if (acq) acq(mtx);
    if (d->attached) {
        uint32_t removed = rem ? rem(d->surface, d->object) : 1u;
        if (!d->paint || (removed & 1u)) {
            d->paint = 0;
            d->paint_context = 0;
            d->attached = 0u;
            ++d->restores;
        }
    }
    if (rel) rel(mtx);
}
#endif

static FxResult release_display(ZpNative *n) {
#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
    if (n->defer_armed) {
        uint32_t exp = 2u; /* PAINT_ARMED */
        (void)atomic_compare_exchange_strong(&n->display.paint_stage, &exp, 0u);
        n->defer_armed = 0;
    }
#endif
    if (n->display.attached) {
#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
        if (!n->display.global_overlay && (n->display.exact_colors & 2u)) {
            quiet_detach_painter(&n->display);
        } else
#endif
        fx_native_display_detach(&n->display);
    }
    if (n->display.attached) return FX_BUSY;
#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
    n->backend = NULL;
    n->backend_context = NULL;
    atomic_store_explicit(&n->display.repaint, 0, memory_order_release);
#endif
    return FX_OK;
}

FxResult zp_native_release(ZpNative *n) {
    if (!n) return FX_ARGUMENT;
#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
    if (in_frame(n)) return FX_BUSY;
    n->busy = 1;
    FxResult rc = release_display(n);
    n->busy = 0;
    return rc;
#else
    return release_display(n);
#endif
}

static FxResult restore(ZpNative *n, ZpSession *s, FxResult why) {
    if (why != FX_EMPTY) zp_fallback(s);
#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
    /* The direct backend can be unwinding an active owner submission. */
    return release_display(n) == FX_OK ? why : FX_BUSY;
#else
    return zp_native_release(n) == FX_OK ? why : FX_BUSY;
#endif
}

FxResult zp_native_retarget(ZpNative *n, ZpSession *s, const ZpView *old, const ZpOutput *next) {
    if (!n || !s || !zp_output_valid(next)) return FX_ARGUMENT;
#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
    if (in_frame(n)) return FX_BUSY;
#endif
    if (n->output.epoch && (int32_t)(next->epoch - n->output.epoch) <= 0) return FX_STALE;
    if (s->captured) (void)zp_input(s, old, &n->frame, (ZpEvent){.kind=ZP_ABORT});
    if (zp_native_release(n) != FX_OK) return FX_BUSY;
    zp_close(s);
    n->frame = (ZpFrame){0};
    n->generation = 0;
    n->output = *next;
    return FX_OK;
}

#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
static FxResult paint_backend(void *context, const FxNativeDisplayProfile *vg) {
    ZpNative *n = context;
    ZpPaintTarget target = n->target;
    if (vg != &fx_native_display_profile) return FX_STALE;
    target.vg = &n->vg;
    FxResult rc = n->backend->paint(n->backend_context, &target);
    if (rc == FX_OK && n->defer_armed) {
        n->defer_armed = 0;
        ++n->display.frames;
        if (n->display.page && n->display.surface && !n->display.global_overlay) {
            void *content = *(void **)((uint8_t *)n->display.page + 32u);
            uintptr_t a = (uintptr_t)content;
            if (content && content != n->display.surface &&
                a >= vg->ram_begin && a + 0x118u <= vg->ram_end) {
                void (*vis_fn)(void *, uint32_t) =
                    (void (*)(void *, uint32_t))(uintptr_t)vg->gui_set_visible;
                void (*en_fn)(uint32_t, uint32_t, uint32_t, uint32_t) =
                    (void (*)(uint32_t, uint32_t, uint32_t, uint32_t))(uintptr_t)vg->native_graphics_target_enable;
                const uint32_t *tuple = (const uint32_t *)((const uint8_t *)content + 0x108u);
                if (vis_fn) vis_fn(content, 0u);
                if (en_fn) en_fn(tuple[0], tuple[1], tuple[2], 0u);
            }
        }
    }
    return rc;
}

static FxResult present_backend(ZpNative *n, void *page, ZpSession *s,
                                const ZpView *v, uint32_t now) {
    FxNativeDisplay *d = &n->display;
    if (!page || !v || !s || !s->active || s->failed ||
        s->page != v->page || s->generation != v->generation)
        return restore(n, s, FX_STALE);
    if (d->attached && (d->page != page || n->generation != v->generation ||
                        n->target.output.epoch != n->output.epoch))
        return restore(n, s, FX_STALE);
    if (v->bypass) return restore(n, s, FX_EMPTY);
    ZpRect fit;
    if (!zp_output_fit(&n->output, v, &fit) || v->count > 256 || (v->count && !v->items))
        return restore(n, s, FX_ARGUMENT);

    /* Consume before either callback so invalidations during this frame survive. */
    atomic_exchange_explicit(&d->repaint, 0, memory_order_acq_rel);
    uint32_t delay = UINT32_MAX;
    FxResult rc;
    if (n->backend->update) {
        rc = n->backend->update(n->backend_context, v, now, &delay);
        if (rc != FX_OK) return restore(n, s, rc);
    }
    n->target = (ZpPaintTarget){NULL, n->output, fit, v->generation, now};
    n->delay_ms = delay;
    if (!d->attached) {
        d->error = 0;
        n->generation = v->generation;
        rc = fx_native_display_attach_painter(d, page, paint_backend, n);
        if (rc != FX_OK) return restore(n, s, rc);
    }
    if (d->width != n->output.width || d->height != n->output.height)
        return restore(n, s, FX_STALE);
    if (n->defer_present) {
        n->defer_present = 0;
        uint32_t exp = 0u; /* PAINT_IDLE */
        if (atomic_compare_exchange_strong(&d->paint_stage, &exp, 2u /* PAINT_ARMED */)) {
            d->object[0x2Cu] = 1u; /* Z8_GUI_OFF_DIRTY: arm for Nikon's own page-open draw pass */
            n->defer_armed = 1;
            return FX_OK;
        }
    }
    if (n->defer_armed) {
        uint32_t exp = 2u; /* Cancel unused deferred arm before explicit present */
        (void)atomic_compare_exchange_strong(&d->paint_stage, &exp, 0u);
        n->defer_armed = 0;
    }
    rc = fx_native_display_present_painter(d);
    return rc == FX_OK ? rc : restore(n, s, rc);
}
#endif

FxResult zp_native_present(ZpNative *n, void *page, ZpSession *s, const ZpView *v, uint32_t now) {
    if (!n) return FX_ARGUMENT;
#if defined(Z8_UI_DIRECT_PAINT) && Z8_UI_DIRECT_PAINT
    if (in_frame(n)) return FX_BUSY;
    if (n->backend) {
        n->busy = 1;
        FxResult rc = present_backend(n, page, s, v, now);
        n->busy = 0;
        return rc;
    }
#endif
    FxNativeDisplay *d = &n->display;
    if (!page || !v || !s || (d->attached && (d->page != page || n->generation != v->generation)))
        return restore(n, s, FX_STALE);
    if (!zp_compose(s, v, &n->frame, now))
        return restore(n, s, s->failed ? FX_STATE : FX_EMPTY);

    FxScene *back = d->scene == &n->buffers[0] ? &n->buffers[1] : &n->buffers[0];
    if (d->attached && (back->commands == d->scene->commands ||
                        (back->data && back->data == d->scene->data)))
        return restore(n, s, FX_ARGUMENT);
    if (!zp_scene(s, v, &n->frame, back, n->raster, n->host))
        return restore(n, s, FX_INTEGRITY);
    if (!d->attached) {
        n->generation = v->generation;
        /* A previous lifetime may have ended in a driver error. */
        d->error = 0;
        d->exact_colors = 1;
        FxResult rc = fx_native_display_attach(d, page, back);
        if (rc != FX_OK) return restore(n, s, rc);
        if (n->output.epoch) {
            ZpRect r;
            if (d->width != n->output.width || d->height != n->output.height ||
                !zp_output_fit(&n->output, v, &r))
                return restore(n, s, FX_STALE);
            d->viewport[0] = r.x;
            d->viewport[1] = r.y;
            d->viewport[2] = r.x + r.w;
            d->viewport[3] = r.y + r.h;
        }
    }
    FxResult rc = fx_native_display_present(d, back);
    return rc == FX_OK ? rc : restore(n, s, rc);
}
