/* SPDX-License-Identifier: GPL-3.0-only */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "z8_present_menu.h"
#include "z8_present_scene.h"

static unsigned calls, position;
static int accepts(const ZpView *v) { ++calls; return v->page == VIEW_LIVE_FORMAT; }
static uint16_t linear(uint16_t t) { position = t; return t; }

static int layout(const ZpView *v, ZpFrame *f, uint16_t t) {
    position = t;
    zp_draw(f, ZP_FILL, (ZpRect){0,0,720,480}, 0x112233, 0, 0, 0);
    for (unsigned i = 0; i < v->count; ++i) {
        ZpRect box = {260 + t / 32, 80 + 56*i, 390, 52};
        zp_draw(f, ZP_FILL, box, i, 0, 16, 0);
        zp_draw(f, ZP_WIDGET, box, 0, v->items[i].id, 0, 0);
        zp_hit(f, v->items[i].id, box);
    }
    return 1;
}

static int accent(const ZpView *v, const ZpItem *r, unsigned role, uint32_t *rgb) {
    if (role != ZP_HIGHLIGHT || r->id != v->focus) return 0;
    *rgb = 0xaabbcc;
    return 1;
}

static ZpReply dial(const ZpView *v, ZpEvent e, uint16_t id) {
    (void)v;
    if (e.kind == ZP_DIAL) return (ZpReply){ZP_MOVE, id, -e.steps};
    if (e.kind == ZP_PRESS && e.x < 10) return (ZpReply){ZP_CONSUMED, 0, 0};
    if (e.kind == ZP_LEFT) return (ZpReply){ZP_ACTIVATE, 999, 0};
    return (ZpReply){ZP_DEFAULT, 0, 0};
}

static int raster(void *host, const ZpCommand *c, uint8_t *pixels) {
    ZpMenu *m = host;
    assert(c->kind == ZP_WIDGET && zp_menu_row(m, c->key));
    assert(!pixels[0]);
    pixels[0] = 0xff;
    return 1;
}
static int bad(const ZpView *v, ZpFrame *f, uint16_t t) {
    (void)v; (void)t;
    for (unsigned i = 0; i <= ZP_COMMANDS; ++i)
        zp_draw(f, ZP_FILL, (ZpRect){0,0,1,1}, 0, 0, 0, 0);
    return 1;
}
static int orphan(const ZpView *v, ZpFrame *f, uint16_t t) {
    layout(v, f, t);
    zp_hit(f, 999, (ZpRect){0,0,2,2});
    return 1;
}

int main(void) {
    const uint16_t keys[] = {28, 13, 46, 99};
    ExtSnapshot snapshot = {0};
    ZpMenu m;
    snapshot.safe_bypass = 1;
    assert(!zp_menu_bind(&m, 1, VIEW_LIVE_FORMAT, &snapshot, keys, 4, 13));
    snapshot.safe_bypass = 0;
    assert(!zp_menu_bind(&m, 1, VIEW_SQ, &snapshot, keys, 4, 13));
    assert(!zp_menu_bind(&m, 1, VIEW_LIVE_FORMAT, &snapshot, keys, 3, 13));
    assert(zp_menu_bind(&m, 1, VIEW_LIVE_FORMAT, &snapshot, keys, 4, 13));
    ZpSession s;
    ZpFrame f;
    ZpView *v = &m.view;
    assert(v->focus == 13 && zp_item(v, 13)->flags == ZP_CHECKED);
    ZpPlugin plugin = {.abi=ZP_ABI, .accept=accepts};
    v->bypass = 1;
    assert(!zp_open(&s, &plugin, v) && !calls);
    v->bypass = 0;
    assert(!zp_open(&s, NULL, v));
    assert(zp_open(&s, &plugin, v) && !zp_compose(&s, v, &f, 0));
    assert(zp_input(&s, v, &f, (ZpEvent){.kind=ZP_OK}).kind == ZP_DEFAULT);
    plugin.color = accent;
    assert(zp_open(&s, &plugin, v));
    assert(zp_color(&s, v, 13, ZP_HIGHLIGHT, 0) == 0xaabbcc);
    assert(zp_color(&s, v, 13, ZP_INK, 7) == 7);
    assert(zp_color(&s, v, 999, ZP_HIGHLIGHT, 7) == 7);
    assert(zp_color(&s, v, 46, ZP_HIGHLIGHT, 7) == 7);
    plugin.color = NULL;
    plugin.event = dial;
    assert(zp_open(&s, &plugin, v));
    assert(zp_input(&s, v, &f, (ZpEvent){.kind=ZP_DIAL,.steps=2}).steps == -2);
    assert(zp_input(&s, v, &f, (ZpEvent){.kind=ZP_LEFT}).kind == ZP_CONSUMED);
    assert(zp_input(&s, v, &f, (ZpEvent){.kind=ZP_PRESS, .x=15}).kind == ZP_DEFAULT);
    assert(zp_input(&s, v, &f, (ZpEvent){.kind=ZP_RELEASE}).kind == ZP_DEFAULT);
    assert(zp_input(&s, v, &f, (ZpEvent){.kind=ZP_PRESS}).kind == ZP_CONSUMED);
    assert(zp_input(&s, v, &f, (ZpEvent){.kind=ZP_RELEASE}).kind == ZP_CONSUMED);
    plugin.event = NULL;
    plugin.duration_ms = 160;
    plugin.ease = linear;
    assert(zp_open(&s, &plugin, v));
    zp_transition(&s, ZP_ENTERING, 0);
    assert(zp_progress(&s, v, 80) == 512 && position == 512);
    assert(!zp_compose(&s, v, &f, 160) && position == ZP_ONE);
    assert(zp_input(&s, v, &f, (ZpEvent){.kind=ZP_OK}).kind == ZP_DEFAULT);
    plugin.compose = layout;
    assert(zp_open(&s, &plugin, v));
    zp_transition(&s, ZP_ENTERING, UINT32_MAX - 39);
    assert(zp_compose(&s, v, &f, 40) && position == 512);
    assert(zp_target(&f, 276, 192) == 46 && !zp_target(&f, 275, 192));
    zp_transition(&s, ZP_LEAVING, 40);
    assert(zp_compose(&s, v, &f, 120) && position == 0 && s.direction == ZP_IDLE);
    assert(snapshot.live_format == EXT_LP_FMT_APPLE);
    zp_transition(&s, ZP_ENTERING, 120);
    ZpFrame old = f;
    assert(zp_compose(&s, v, &f, 500) && position == ZP_ONE);
    static uint8_t data[400000];
    static FxSceneCommand ops[512];
    FxScene scene = {.commands=ops, .capacity=512, .data=data, .data_capacity=sizeof(data)};
    assert(!zp_scene(&s, v, &old, &scene, raster, &m));
    assert(zp_scene(&s, v, &f, &scene, raster, &m) && fx_scene_validate(&scene) == FX_OK);
    assert(scene.count >= 10 && scene.data_bytes == 4*(390*52*4+sizeof(FxSceneImage)));
    ZpEvent down = {ZP_PRESS, 330, 211, 0}, up = {ZP_RELEASE, 330, 211, 0};
    assert(zp_input(&s, v, &f, down).kind == ZP_CONSUMED);
    assert(zp_input(&s, v, &f, (ZpEvent){ZP_DRAG,330,230,0}).kind == ZP_CONSUMED);
    assert(zp_input(&s, v, &f, up).kind == ZP_CONSUMED);
    zp_input(&s, v, &f, down);
    ZpReply reply = zp_input(&s, v, &f, up);
    assert(reply.kind == ZP_ACTIVATE && reply.id == 46);
    assert(zp_menu_press(&m, 2, reply, &snapshot) == Z8UI_STAY);
    assert(zp_menu_press(&m, 1, reply, &snapshot) == Z8UI_LEAVE);
    assert(snapshot.live_format == EXT_LP_FMT_ANDROID);
    assert(zp_input(&s, v, &f, up).kind == ZP_CONSUMED);
    m.items[2].flags = ZP_DISABLED;
    zp_input(&s, v, &f, down);
    assert(zp_input(&s, v, &f, up).kind == ZP_CONSUMED);
    zp_input(&s, v, &f, down);
    scene.data_capacity = 4;
    assert(!zp_scene(&s, v, &f, &scene, raster, &m) && !scene.count && !scene.data_bytes);
    assert(zp_input(&s, v, &f, up).kind == ZP_CONSUMED);
    assert(zp_input(&s, v, &f, down).kind == ZP_DEFAULT);
    assert(!zp_compose(&s, v, &f, 510));
    plugin.compose = bad;
    assert(zp_open(&s, &plugin, v) && !zp_compose(&s, v, &f, 0) && !f.used);
    plugin.compose = orphan;
    assert(zp_open(&s, &plugin, v) && !zp_compose(&s, v, &f, 0) && !f.targets);
    m.items[2].id = 13;
    assert(!zp_open(&s, &plugin, v));
    puts("presentation, native scene and table bridge ok");
    return 0;
}
