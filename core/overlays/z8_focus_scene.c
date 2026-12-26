/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_focus_scene.h"

static int contains(ZpRect r, ZpRect b) {
    return b.w > 0 && b.h > 0 && b.x >= r.x && b.y >= r.y &&
           b.x + b.w <= r.x + r.w && b.y + b.h <= r.y + r.h;
}

int zf_scene(const ZpOutput *o, const ZfView *v, const ZpFrame *f, ZpRect region, FxScene *s) {
    if (!s) return 0;
    s->count = s->data_bytes = 0;
    if (!zp_output_valid(o) || !v || !f || v->bypass || f->failed || f->targets ||
        v->output != o->target || v->generation != o->epoch || f->generation != o->epoch ||
        f->revision != v->frame_id || v->width != o->width || v->height != o->height ||
        f->width != o->width || f->height != o->height ||
        !contains((ZpRect){0,0,o->width,o->height}, region) ||
        !contains(region, o->viewport) || !contains(o->viewport, v->viewport) ||
        !contains(v->viewport, o->viewport) || !f->used || f->used > ZP_COMMANDS ||
        !s->commands || s->capacity <= f->used || s->capacity > FX_SCENE_COMMANDS) return 0;
    s->width = region.w;
    s->height = region.h;
    s->commands[0] = (FxSceneCommand){.kind=FX_SCENE_CLEAR, .x=FX_SCENE_KEEP};
    for (unsigned i=0; i<f->used; ++i) {
        const ZpCommand *c = &f->commands[i];
        ZpRect b = c->box;
        if (c->kind != ZP_FILL || c->size || !contains(o->viewport, b)) return 0;
        s->commands[i+1] = (FxSceneCommand){FX_SCENE_RECT, b.x-region.x, b.y-region.y,
                                             b.w, b.h, c->rgb};
    }
    s->count = f->used + 1;
    if (fx_scene_validate(s) == FX_OK) return 1;
    s->count = 0;
    return 0;
}
