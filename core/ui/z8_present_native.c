/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_present_native.h"

FxResult zp_native_release(ZpNative *n) {
    if (!n) return FX_ARGUMENT;
    if (n->display.attached) fx_native_display_detach(&n->display);
    return n->display.attached ? FX_BUSY : FX_OK;
}

static FxResult restore(ZpNative *n, ZpSession *s, FxResult why) {
    if (why != FX_EMPTY) zp_fallback(s);
    return zp_native_release(n) == FX_OK ? why : FX_BUSY;
}

FxResult zp_native_retarget(ZpNative *n, ZpSession *s, const ZpView *old, const ZpOutput *next) {
    if (!n || !s || !zp_output_valid(next)) return FX_ARGUMENT;
    if (n->output.epoch && (int32_t)(next->epoch - n->output.epoch) <= 0) return FX_STALE;
    if (s->captured) (void)zp_input(s, old, &n->frame, (ZpEvent){.kind=ZP_ABORT});
    if (zp_native_release(n) != FX_OK) return FX_BUSY;
    zp_close(s);
    n->frame = (ZpFrame){0};
    n->generation = 0;
    n->output = *next;
    return FX_OK;
}

FxResult zp_native_present(ZpNative *n, void *page, ZpSession *s, const ZpView *v, uint32_t now) {
    if (!n) return FX_ARGUMENT;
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
