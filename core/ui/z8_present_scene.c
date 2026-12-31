/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_present_scene.h"
#include "z8_display_mem.h"

typedef struct {
    FxScene *out;
    ZpRaster raster;
    void *host;
} Builder;

static int supports(void *ctx, const ZpCommand *c) {
    Builder *b = ctx;
    return c->kind == ZP_FILL || (b->raster && c->kind >= ZP_TEXT && c->kind <= ZP_WIDGET);
}

static int append(FxScene *s, int kind, int x, int y, int w, int h, uint32_t value) {
    if (s->count >= s->capacity) return 0;
    s->commands[s->count++] = (FxSceneCommand){kind, x, y, w, h, value};
    return 1;
}

/* Integer circle at pixel centers. Coalesce adjacent scanlines of equal width. */
static int fill(FxScene *s, ZpRect r, int radius, uint32_t rgb) {
    if (radius > r.w / 2) radius = r.w / 2;
    if (radius > r.h / 2) radius = r.h / 2;
    int x = 0, start = 0, prev = 0;
    for (int y = 0; y < radius; ++y) {
        int dy = 2 * (radius - y) - 1;
        while (x < radius && (2*x+1)*(2*x+1) + dy*dy <= 4*radius*radius) ++x;
        int inset = radius - x;
        if (prev != inset) {
            if (y > start && (!append(s, FX_SCENE_RECT, r.x+prev, r.y+start, r.w-2*prev, y-start, rgb) ||
                              !append(s, FX_SCENE_RECT, r.x+prev, r.y+r.h-y, r.w-2*prev, y-start, rgb)))
                return 0;
            prev = inset;
            start = y;
        }
    }
    return append(s, FX_SCENE_RECT, r.x, r.y+start, r.w, r.h-2*start, rgb);
}

static int emit(void *ctx, const ZpCommand *c) {
    Builder *b = ctx;
    FxScene *s = b->out;
    ZpRect r = c->box;
    if (c->kind == ZP_FILL) return fill(s, r, c->size, c->rgb);
    uint32_t offset = s->data_bytes;
    uint32_t bytes = (uint32_t)r.w * r.h * 4u;
    if (!s->data || sizeof(FxSceneImage) + bytes > s->data_capacity - offset) return 0;
    FxSceneImage image = {r.w, r.h, r.w * 4u, FX_SCENE_RGBA8, offset + sizeof(image), 0};
    fx_memcpy(s->data + offset, &image, sizeof(image));
    uint8_t *pixels = s->data + image.pixels;
    fx_memset(pixels, 0, bytes);
    if (!b->raster(b->host, c, pixels)) return 0;
    s->data_bytes = image.pixels + bytes;
    return append(s, FX_SCENE_IMAGE, r.x, r.y, r.w, r.h, offset);
}

int zp_scene(ZpSession *session, const ZpView *v, const ZpFrame *f, FxScene *s,
             ZpRaster raster, void *host) {
    if (!s || !v) return 0;
    s->count = s->data_bytes = 0;
    s->width = v->width;
    s->height = v->height;
    Builder builder = {s, raster, host};
    ZpPainter painter = {&builder, supports, emit};
    if (!s->commands || !s->capacity || s->capacity > FX_SCENE_COMMANDS ||
        s->data_capacity > FX_SCENE_DATA_BYTES) {
        zp_fallback(session);
        return 0;
    }
    append(s, FX_SCENE_CLEAR, 0, 0, 0, 0, 0);
    if (zp_paint(session, v, f, &painter)) {
        if (fx_scene_validate(s) == FX_OK) return 1;
        zp_fallback(session);
    }
    s->count = s->data_bytes = 0;
    return 0;
}
