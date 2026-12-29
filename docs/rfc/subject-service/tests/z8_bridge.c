/* SPDX-License-Identifier: GPL-3.0-only
 * Optional host adapter exercise against the existing z8-extended source tree.
 * Synthetic observations only. No live hardware or firmware linkage. */
#include <assert.h>
#include <stdio.h>
#include <math.h>
#include "e7_af_extensions_v0.h"
#include "bird.h"
#include "p0_reid_fsm.h"
#include "z8_hd_crop.h"

/* Adapter-owned observations. E7Event.observation is slot+1 plus a use count,
 * so a reused slot cannot be read through an old event. */
enum { FINDER=0, EXAMINER=1, FACE=2, HD=3 };
struct seen {
    uint64_t use;
    struct bird_hit hits[3];
    p0_tick_in_t faces;
    int cells[CELLS];
    unsigned char ranks[CELLS];
    int lens;
};
static struct seen pool[4];
static unsigned next_slot;
static struct seen *put(E7Event *e) {
    unsigned i=next_slot++%4;
    uint64_t use=pool[i].use+1;
    pool[i]=(struct seen){.use=use};
    e->observation=use<<8|(i+1);
    return &pool[i];
}
static struct seen *get(const E7Event *e) {
    uint64_t i=(e->observation&255)-1;
    return i<4 && pool[i].use==e->observation>>8 ? &pool[i] : NULL;
}

struct bridge {
    struct bird birds;
    p0_reid_fsm_ctx_t vip;
    p0_tick_out_t out;
    unsigned examined, aim;
    struct bird_focus focus;
    int measured;
    double forecast[4];
};

static int32_t dispatch(void *ctx, const E7Event *e, const E7Apply *to, E7Advice *a) {
    struct bridge *b=ctx;
    struct seen *o=get(e);
    unsigned ms=(unsigned)(e->sampled_us/1000);
    if (!o) return E7_STALE;
    a->stamp=e->stamp;
    a->source_frame=e->frame;
    a->frame=to->frame;
    a->expires_us=e->expires_us;
    if (e->kind==E7_EVENT_RESULT && e->role==FINDER) {
        bird_window(&b->birds);
        bird_step(&b->birds,(struct bird_view){0,0,1},o->hits,3,ms);
        b->aim=bird_aim(&b->birds);
        return E7_OK;
    }
    if (e->kind==E7_EVENT_RESULT && e->role==EXAMINER) {
        bird_answer(&b->birds,o->hits,3,ms);
        ++b->examined;
        return E7_OK;
    }
    if (e->kind==E7_EVENT_RESULT && e->role==FACE) {
        p0_reid_fsm_step(&b->vip,&o->faces,&b->out);
        if (b->out.blue_box_authorized) {
            a->fields=E7_IDENTITY;
            a->identity=1; /* synthetic token to a checked decision */
        }
        return E7_OK;
    }
    if (e->kind==E7_EVENT_IMAGE && e->role==HD) {
        z8_bhc_src_roi_t r;
        z8_bhc_compute_src_roi(96,64,192,128,1024,682,&r);
        a->fields=E7_CROP;
        a->crop=(E7Crop){E7_IN_LAYER0,r.src_x0,r.src_y0,r.src_w,r.src_h,
                         480,320,HD,to->frame+1,to->frame+2};
        return E7_OK;
    }
    if (e->kind==E7_EVENT_PHASE) {
        struct bird_box body={.40,.40,.60,.60}, head={.46,.44,.54,.52};
        b->measured=bird_read(&b->focus,ms,1,BIRD_HEAD,&body,&head,o->cells,o->ranks,o->lens);
        if (b->measured==BIRD_INVALID) return E7_REJECT;
        bird_follow(&b->focus,ms,0,b->measured,1e12,b->forecast);
        a->fields=E7_DISTANCE|E7_FORECAST;
        a->distance=2; a->prediction=3; /* fixture-local result tokens */
        return E7_OK;
    }
    return E7_REJECT;
}
static const E7Extension ext={E7_EXT_REV,sizeof(E7Extension),
                             E7_OBSERVE|E7_IDENTITY|E7_CROP|E7_PHASE|E7_DISTANCE|E7_FORECAST,0,dispatch};
/* late: frames between sampling and use, 33 ms each */
static int deliver(struct bridge *ctx,E7Stamp live,E7Event e,unsigned late,E7Advice *a) {
    E7Apply to={e.frame+late,e.sampled_us+33000u*late,e.sampled_us+33000u*late+5000};
    *a=(E7Advice){0};
    if (!e7_event_current(&e,live,to.now_us)) return E7_STALE;
    int rc=ext.handle(ctx,&e,&to,a);
    if (rc==E7_OK && !e7_advice_current(a,live,to.frame,to.now_us,ext.offered)) return E7_STALE;
    return rc;
}
int main(void) {
    assert(e7_extension_ok(&ext,E7_EXT_KNOWN));
    struct bridge b={0};
    struct bird_net net={.tag=BIRD_NET_TAG,.version=BIRD_NET_VERSION,
                         .finder_says={-250,300,80,20},.examiner_says={-150,280,150,80}};
    for (int i=0;i<6;i++) {
        net.keep[0][i]=450; net.keep[1][i]=350; net.first[i]=400;
    }
    bird_start(&b.birds,&net,BIRD_AUTO,2);
    b.birds.held=1;
    E7Stamp live={1,1,1,1};
    E7Advice a;
    E7Event e={.stamp=live,.kind=E7_EVENT_RESULT,.transform=1};
    for (int i=0;i<12;i++) {
        e.frame=e.sequence=(uint64_t)i+1;
        e.sampled_us=1000000u+100000u*i;
        e.expires_us=e.sampled_us+80000;
        e.role=FINDER;
        struct seen *o=put(&e);
        o->hits[0]=(struct bird_hit){.cls=4,.score=720,.b={.35,.35,.55,.65}};
        o->hits[1]=(struct bird_hit){.cls=1,.score=860,.b={.42,.36,.50,.46}};
        o->hits[2]=(struct bird_hit){.cls=2,.score=880,.b={.45,.39,.47,.42}};
        assert(deliver(&b,live,e,0,&a)==E7_OK);
        if (b.aim) {
            struct bird_hit same[3]={o->hits[0],o->hits[1],o->hits[2]};
            e.role=EXAMINER; o=put(&e);
            for (int j=0;j<3;j++) o->hits[j]=same[j];
            o->hits[0].score=920;
            assert(deliver(&b,live,e,2,&a)==E7_OK);
            assert(a.source_frame==e.frame && a.frame==e.frame+2);
        }
    }
    assert(b.examined && bird_proven(&b.birds));
    bird_focus_start(&b.focus);
    e.kind=E7_EVENT_PHASE;
    struct seen *phase=put(&e);
    phase->lens=2000*256;
    for (int i=0;i<CELLS;i++) {
        int x=i%CELLS_X, y=i/CELLS_X;
        phase->cells[i]=(x>=11 && x<=17 && y>=6 && y<=10 ? 1000 : 4000)*256;
    }
    assert(deliver(&b,live,e,1,&a)==E7_OK);
    assert(a.distance && a.prediction && b.measured>900*256 && b.measured<1100*256);
    assert(isfinite(b.forecast[0]) && isfinite(b.forecast[1]));
    e.kind=E7_EVENT_RESULT;
    unsigned before=b.examined;
    e.role=EXAMINER; put(&e);
    assert(deliver(&b,live,e,3,&a)==E7_STALE); /* past its expiry */
    E7Event reused=e;
    for (int i=0;i<4;i++) put(&e);
    assert(deliver(&b,live,reused,0,&a)==E7_STALE); /* slot now holds another observation */
    live.activation++; live.lease++;
    assert(deliver(&b,live,e,0,&a)==E7_STALE && before==b.examined);

    p0_reid_cfg_t cfg;
    p0_reid_cfg_default(&cfg);
    p0_reid_fsm_init(&b.vip,&cfg);
    p0_face_obs_t face={.gid=1,.gen16=10,.cv_cx=192,.cv_cy=128,.cv_w=36,.cv_h=36,
        .lv_w=96,.lv_h=96,.iod_lv_px=32,.has_probe=1,.top_person=0,.fn_sim_q15=24000,
        .a1a_sim_q15=25000,.fused_sim_q15=24500,.second_sim_q15=P0_REID_SIM_INVALID,
        .a1a_checked=1,.has_5pt_align=1};
    e.stamp=live; e.role=FACE;
    for (unsigned i=0;i<3;i++) {
        e.sequence=e.frame=face.probe_fid=101+i;
        e.sampled_us=face.probe_ts_us=3000000+33333*i;
        e.expires_us=e.sampled_us+50000;
        put(&e)->faces=(p0_tick_in_t){.now_us=e.sampled_us,.frame_id=face.probe_fid,
            .lv_frame_w=1024,.cv_frame_w=384,.face_count=i<2,.faces=i<2?&face:NULL};
        assert(deliver(&b,live,e,0,&a)==E7_OK);
        if (i==1) assert(a.identity && b.out.state==P0_STATE_LOCKED && b.out.active_person==0);
    }
    assert(!a.identity && b.out.state==P0_STATE_COASTING && !b.out.blue_box_authorized);
    live.activation++; live.lease++;
    e.stamp=live; e.role=HD; e.kind=E7_EVENT_IMAGE; put(&e);
    assert(deliver(&b,live,e,1,&a)==E7_OK);
    assert(z8_bhc_validate_dims(384,256,8) && z8_bhc_validate_dims(a.crop.dst_w,a.crop.dst_h,8));
    assert(a.crop.w==512 && a.crop.h==341 && e7_crop_fits(&a.crop,1024,682,a.frame+1));
    assert(!e7_crop_fits(&a.crop,1024,682,a.frame) && !e7_crop_fits(&a.crop,1024,682,a.frame+3));
    printf("PASS: Bird proof (%u examiner deliveries), two frames late, phase and forecast, stale drop, VIP lock/coast, Layer 0 crop\n",before);
    return 0;
}
