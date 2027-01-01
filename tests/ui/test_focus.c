/* SPDX-License-Identifier: GPL-3.0-only */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "z8_crosshair.h"
#include "z8_focus_scene.h"

static ZfView make_view(const ZfTarget *t, uint16_t n) {
    return (ZfView){.generation=2, .frame_id=19, .selected_id=7, .output=ZF_LCD,
                    .width=1024, .height=682, .viewport={0,0,1024,682},
                    .source_width=1024, .source_height=682, .targets=t, .count=n};
}

static int same_box(ZpRect a, ZpRect b) {
    return a.x==b.x && a.y==b.y && a.w==b.w && a.h==b.h;
}

static void check_frame(const ZpFrame *f, const ZfView *v) {
    assert(!f->targets && !f->failed && f->used && f->used<=ZP_COMMANDS);
    assert(f->width==v->width && f->height==v->height);
    assert(f->generation==v->generation && f->revision==v->frame_id);
    for (unsigned i=0; i<f->used; ++i) {
        const ZpCommand *c = f->commands+i;
        ZpRect b = c->box;
        assert(c->kind==ZP_FILL && !c->size && c->rgb<=0xffffff);
        assert(b.w>0 && b.h>0 && b.x>=v->viewport.x && b.y>=v->viewport.y);
        assert(b.x+b.w<=v->viewport.x+v->viewport.w);
        assert(b.y+b.h<=v->viewport.y+v->viewport.h);
    }
}

static void test_strips(void) {
    ZfTarget t = {.id=7, .species=ZF_ANIMAL, .state=ZF_LOCKED,
                  .head={300,200,160,128}, .eye={348,228,8,8}};
    ZfTarget before=t;
    ZfView v=make_view(&t,1);
    ZfHistory h={0};
    ZfDamage d;
    ZpFrame f;
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d));
    ZpRect expected[]={{300,200,160,3},{300,200,3,128},{457,200,3,128},
                       {300,325,160,3},{303,231,154,2},{351,203,2,122}};
    assert(f.used==6 && !d.clear.w && d.handled==1);
    for (unsigned i=0;i<6;i++) {
        assert(same_box(f.commands[i].box,expected[i]));
        assert(f.commands[i].rgb==(i<4 ? 0x0000ffu : 0xffffffu));
    }
    assert(memcmp(&t,&before,sizeof(t))==0);
    t.species=ZF_HUMAN;
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d));
    assert(same_box(d.clear,t.head));
    assert(same_box(h.bounds,(ZpRect){270,152,220,200}));
    assert(f.commands[4].box.y==231 && f.commands[5].box.x==351);
    t.eye_id=8; t.eye_frame=v.frame_id;
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d) && f.used==4);
    t.eye_id=7; --t.eye_frame;
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d) && f.used==4);
    ++t.eye_frame;
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d) && f.used==6);
    t.head=(ZpRect){0};
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d) && !d.handled && d.clear.w);
    t.body=(ZpRect){30,40,90,300};
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d) && f.used==4 && same_box(h.bounds,t.body));
}

static void test_matrix(void) {
    ZfCrosshair config=zf_crosshair_defaults;
    config.style.animal_margin_pct=100;
    ZfPlugin wide=zf_crosshair;
    wide.context=&config;
    unsigned shrunk=0,unchanged=0;
    for (int species=0;species<4;species++) for (int part=0;part<5;part++)
    for (int output=0;output<3;output++) for (int movie=0;movie<2;movie++)
    for (int state=0;state<2;state++) {
        ZfTarget t={.id=7,.species=species?ZF_ANIMAL:ZF_HUMAN,.state=(uint8_t)state};
        ZpRect b={(int16_t)(240+species*20),180,168,120};
        if (part==4) t.body=b;
        else if (part==3) t.head=b;
        else t.face=b;
        if (part<2) t.eye=(ZpRect){(int16_t)(b.x+40+part*70),210,20,20};
        ZfView v=make_view(&t,1);
        if (output==1) {
            v.width=1280; v.height=960; v.output=ZF_EVF;
            v.viewport=movie?(ZpRect){0,120,1280,720}:(ZpRect){0,54,1280,852};
        } else if (output==2) {
            v.width=800; v.height=600;
            v.viewport=movie?(ZpRect){0,75,800,450}:(ZpRect){0,34,800,532};
        } else if (movie) v.viewport=(ZpRect){0,53,1024,576};
        ZpFrame normal,small;
        ZfHistory h={0};
        ZfDamage d;
        assert(zf_render(&h,&v,&wide,&normal,&d));
        assert(zf_render(&h,&v,&zf_crosshair,&small,&d));
        check_frame(&normal,&v);
        check_frame(&small,&v);
        assert(normal.used==small.used && normal.used==(part<2 ? 6 : 4));
        for (unsigned i=0;i<small.used;++i)
            assert(small.commands[i].rgb==(i>=4 ? 0xffffffu : state ? 0x0000ffu : 0xffff00u));
        if (part<2 && species) {
            assert(d.clear.w>h.bounds.w && d.clear.h>h.bounds.h);
            assert(normal.commands[4].box.y==small.commands[4].box.y);
            assert(normal.commands[5].box.x==small.commands[5].box.x);
            ++shrunk;
        } else {
            for (unsigned i=0;i<normal.used;i++)
                assert(same_box(normal.commands[i].box,small.commands[i].box));
            ++unchanged;
        }
    }
    assert(shrunk==72 && unchanged==168);
}

static int select_style(const ZfView *v,const ZfTarget *t,ZfStyle *s,const void *ctx) {
    assert(v->frame_id==19);
    if (t->id!=*(const uint32_t *)ctx) return 0;
    s->idle_rgb=0x123456;
    s->locked_rgb=0x112233;
    s->border=5;
    s->stroke=0;
    return 1;
}

static void test_ids(void) {
    ZfTarget t[ZF_TARGETS];
    for(unsigned i=0;i<ZF_TARGETS;i++)
        t[i]=(ZfTarget){.id=i+1,.face={(int16_t)(12*i),132,80,90},
                         .eye={(int16_t)(12*i+10),160,8,8}};
    ZfView v=make_view(t,ZF_TARGETS);
    ZfHistory h={0};
    ZfDamage d;
    ZfCrosshair config=zf_crosshair_defaults;
    ZfPlugin p=zf_crosshair;
    p.context=&config;
    ZpFrame f;
    t[6].state=ZF_LOCKED;
    assert(zf_render(&h,&v,&p,&f,&d));
    assert(d.handled==(1u<<ZF_TARGETS)-1 && f.used==4*ZF_TARGETS+2);
    assert(f.commands[0].rgb==0xffff00 && f.commands[f.used-3].rgb==0x0000ff);
    assert(f.commands[f.used-1].rgb==0xffffff);
    p.mode=ZF_SELECTED;
    config.style.locked_rgb=0xd1d2d3;
    assert(zf_render(&h,&v,&p,&f,&d) && d.handled==(1u<<6) && f.used==6);
    assert(f.commands[3].rgb==0xd1d2d3 && f.commands[4].rgb==0xffffff);
    config.style.cross_rgb=0x426f17;
    ZpRect last=h.bounds;
    ZfTarget copy=t[6];t[6]=t[9];t[9]=copy;
    assert(zf_render(&h,&v,&p,&f,&d) && d.handled==(1u<<9) && same_box(last,h.bounds));
    assert(f.commands[3].rgb==0xd1d2d3 && f.commands[4].rgb==0x426f17);
    p.mode=ZF_ALL;config.style_for=select_style;config.context=&v.selected_id;
    assert(zf_render(&h,&v,&p,&f,&d) && d.handled==(1u<<9) && f.used==4);
    assert(f.commands[0].rgb==0x112233 && f.commands[0].box.h==5);
    v.selected_id=2;
    assert(zf_render(&h,&v,&p,&f,&d) && d.handled==2 && f.commands[0].rgb==0x123456);
    p.mode=ZF_NATIVE;
    assert(!zf_render(&h,&v,&p,&f,&d) && d.clear.w && !f.used && !d.handled);
    assert(!zf_render(&h,&v,NULL,&f,&d) && !d.clear.w);
    t[2].id=t[1].id;
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d));
    t[2].id=0;
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d));
    v.count=ZF_TARGETS+1;
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d));
}

static void test_crop_and_lifetime(void) {
    ZfTarget t={.id=7,.face={-20,-10,100,100},.eye={0,0,4,4}};
    ZfView v=make_view(&t,1);
    ZfHistory h={0};
    ZfDamage d;
    ZpFrame f;
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d) && f.used==4);
    assert(h.bounds.x==0 && h.bounds.y==0);
    t.eye=(ZpRect){2,2,4,4};
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d) && f.used==6);
    assert(f.commands[4].box.y==3 && f.commands[5].box.x==3);
    t.species=ZF_ANIMAL;
    t.face=(ZpRect){160,200,40,40};
    t.eye=(ZpRect){158,198,6,6};
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d) && f.used==6);
    assert(same_box(h.bounds,(ZpRect){157,197,43,43}));
    assert(f.commands[4].box.y==200 && f.commands[5].box.x==160);
    t.species=ZF_HUMAN;
    t.face=(ZpRect){-20,-10,100,100};
    t.eye=(ZpRect){2,2,4,4};
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d) && f.used==6);
    ZpRect lcd=h.bounds;
    v.output=ZF_EVF;v.width=1280;v.height=960;v.viewport=(ZpRect){0,54,1280,852};
    ++v.generation;
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d));
    check_frame(&f,&v);
    assert(d.output==ZF_LCD && d.generation==2 && same_box(d.clear,lcd));
    assert(d.width==1024 && d.height==682);
    assert(h.output==ZF_EVF && h.bounds.y==54);
    ZpRect evf=h.bounds;
    v.count=0;
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d));
    assert(d.output==ZF_EVF && d.generation==3 && same_box(d.clear,evf));
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d) && !d.clear.w);
    v.count=1;t.face=(ZpRect){1023,681,1,1};t.eye=(ZpRect){0};
    assert(zf_render(&h,&v,&zf_crosshair,&f,&d));
    assert(h.bounds.w==12 && h.bounds.h==12);
    check_frame(&f,&v);
    v.bypass=1;
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d) && d.clear.w==12);
    v.bypass=0;t.face.x=1024;
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d));
    t.face=(ZpRect){0,0,10,10};v.source_width=0;
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d));
    v.source_width=1024;v.viewport.w=1281;
    assert(!zf_render(&h,&v,&zf_crosshair,&f,&d));

    /* A partly visible, oversized box may have a huge projected width before clipping. */
    t.face=(ZpRect){-100,0,INT16_MAX,INT16_MAX};
    v.source_width=v.source_height=1;
    v.width=v.height=4096;
    v.viewport=(ZpRect){0,0,4096,4096};
    ZfCrosshair config=zf_crosshair_defaults;
    config.style.margin_16ths=16;
    ZfPlugin max_padding=zf_crosshair;
    max_padding.context=&config;
    assert(zf_render(&h,&v,&max_padding,&f,&d) && same_box(h.bounds,v.viewport));
    check_frame(&f,&v);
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
    live();
    test_strips();
    test_matrix();
    test_ids();
    test_crop_and_lifetime();
    puts("focus overlay: geometry, 240 view combinations, ID routing and damage OK");
    return 0;
}
