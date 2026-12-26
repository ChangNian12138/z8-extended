/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_output.h"
#include "z8_focus_scene.h"
#include <assert.h>
#include <stdio.h>

static int compose(const ZpView *v, ZpFrame *f, uint16_t position) {
    (void)v; (void)position;
    zp_draw(f, ZP_FILL, (ZpRect){0,0,720,480}, 0, 0, 0, 0);
    zp_hit(f, 1, (ZpRect){0,0,103,480});
    zp_hit(f, 2, (ZpRect){103,0,617,480});
    return 1;
}
static ZpReply input(const ZpView *v, ZpEvent e, uint16_t id) {
    (void)v;
    if (e.kind == ZP_DIAL) return (ZpReply){ZP_MOVE, id, e.steps};
    return (ZpReply){0};
}
static void menu(void) {
    ZpItem items[] = {{.id=1}, {.id=2}};
    ZpView v = {.generation=8, .page=25, .width=720, .height=480,
                .focus=1, .items=items, .count=2};
    ZpPlugin p = {.abi=ZP_ABI, .compose=compose, .event=input};
    ZpSession s;
    ZpFrame f;
    ZpRect r;
    ZpOutput o;
    assert(zp_output_menu(&o, 1, ZP_LCD));
    assert(zp_open(&s, &p, &v) && zp_compose(&s, &v, &f, 0));
    assert(zp_output_fit(&o, &v, &r) && r.w == 1024 && r.h == 682);
    for (int x=0; x<r.w; ++x) {
        ZpEvent e = {ZP_PRESS,x,681,0};
        (void)zp_output_input(&o, 1, &s, &v, &f, e);
        e.kind = ZP_RELEASE;
        ZpReply a = zp_output_input(&o, 1, &s, &v, &f, e);
        assert(a.kind == ZP_ACTIVATE && a.id == (x < 103*r.w/720 ? 1 : 2));
    }
    ZpEvent e = {ZP_PRESS,200,90,0};
    (void)zp_output_input(&o, 1, &s, &v, &f, e);
    assert(s.captured);
    assert(zp_output_input(&o, 1, &s, &v, &f, (ZpEvent){ZP_DRAG,1024,90,0}).kind == ZP_CONSUMED);
    assert(!s.captured);
    o = (ZpOutput){2, ZP_EVF, 1280, 960, {0,0,1280,960}};
    assert(zp_output_fit(&o, &v, &r) && r.w == 1280 && r.h == 853 && r.y == 53);
    assert(zp_output_menu(&o, 2, ZP_EVF));
    assert(zp_output_fit(&o, &v, &r) && r.x == 160 && r.y == 160 && r.w == 960 && r.h == 640);
    assert(zp_output_input(&o, 2, &s, &v, &f, e).kind == ZP_CONSUMED && !s.captured);
    e = (ZpEvent){ZP_DIAL,0,0,1};
    assert(zp_output_input(&o, 1, &s, &v, &f, e).kind == ZP_CONSUMED);
    assert(zp_output_input(&o, 2, &s, &v, &f, e).kind == ZP_MOVE);
    o.viewport.y = -1;
    assert(!zp_output_fit(&o, &v, &r));
}
static void live(void) {
    const ZpRect areas[] = {{0,0,1024,682}, {0,54,1280,852}, {0,54,1024,576}, {0,120,1280,720}};
    const ZfTarget t = {.id=3, .species=ZF_ANIMAL, .head={60,30,80,60}, .eye={98,58,4,4}};
    ZfView v = {.source_width=200,.source_height=120,.targets=&t,.count=1,.selected_id=3};
    ZfHistory hist = {0};
    ZfDamage d;
    ZpFrame f;
    ZpOutput o;
    for (unsigned i=0; i<4; ++i) {
        assert(zp_output_live(&o, i+1, i%2, i/2) && zp_output_focus(&o, &v));
        ZpRect r = areas[i];
        assert(v.viewport.x == r.x && v.viewport.y == r.y && v.viewport.w == r.w && v.viewport.h == r.h);
        assert(zf_render(&hist, &v, &zf_crosshair, &f, &d) && f.used == 6);
        assert(f.commands[4].box.y + f.commands[4].box.h/2 == r.y + r.h/2);
        FxSceneCommand commands[7];
        FxScene scene = {.commands=commands, .capacity=7};
        assert(zf_scene(&o, &v, &f, r, &scene) && scene.count == 7);
        assert(commands[0].kind == FX_SCENE_CLEAR && commands[0].x == FX_SCENE_KEEP);
        assert(commands[5].kind == FX_SCENE_RECT && commands[5].y == f.commands[4].box.y-r.y);
        assert(zf_scene(&o, &v, &f, (ZpRect){0,0,o.width,o.height}, &scene));
        assert(commands[5].y == f.commands[4].box.y);
        ++v.frame_id;
        assert(!zf_scene(&o, &v, &f, r, &scene) && !scene.count);
        --v.frame_id;
        scene.capacity = 6;
        assert(!zf_scene(&o, &v, &f, r, &scene) && !scene.count);
        scene.capacity = 7;
        f.commands[0].box.y = -1;
        assert(!zf_scene(&o, &v, &f, r, &scene) && !scene.count);
        if (i) assert(d.generation == i && d.output == (i-1)%2 && d.clear.w > 0);
    }
    assert(!zp_output_live(&o,5,2,ZP_PHOTO) && !zp_output_focus(&o,&v));
    assert(!zf_render(&hist, &v, &zf_crosshair, &f, &d) && d.generation == 4 && d.clear.w);
}
int main(void) {
    menu(); live();
    puts("LCD/EVF output, input and AF handoff ok");
    return 0;
}
