/* SPDX-License-Identifier: GPL-3.0-only
 * Isolated examples for the proposed contract, with mock rather than device resources. */
#include "e7_subject_port_v0.h"
#include "e7_af_extensions_v0.h"
#include "e7_runtime_registry_v0.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static int32_t role(void *ctx,const E7Model *m) {
    (void)ctx;
    if (m->engine==E7_ENGINE_IPU) return strcmp(m->format,"Z8M1");
    if (m->engine==E7_ENGINE_CORE2) return strcmp(m->format,"BC2U");
    return E7_REJECT;
}
static int32_t pair(void *ctx,const E7Package *p,uint32_t mode) {
    (void)ctx;
    if (p->model_count!=2 || mode!=E7_PHOTO || strcmp(p->runtime,"bird-af-v1")) return E7_REJECT;
    const E7Model *a=p->models,*b=a+1;
    return strcmp(a->role,"finder") || strcmp(b->role,"examiner") ||
           a->engine!=E7_ENGINE_IPU || b->engine!=E7_ENGINE_CORE2 ||
           a->asset!=11 || b->asset!=12 || !a->required || !b->required;
}
/* unit numbers are made up. 1 IPU, 2 Core 2 */
static const E7Claim bird_use[]={{E7_USE_ENGINE,1,E7_TIMESHARED,0},{E7_USE_ENGINE,2,E7_TIMESHARED,0},
    {E7_USE_MODEL,744,E7_EXCLUSIVE,0},{E7_USE_MEMORY,0,E7_READ,3335808},{E7_USE_OUTPUT,1,E7_EXCLUSIVE,0}};
static const E7Claim vip_use[]={{E7_USE_ENGINE,2,E7_TIMESHARED,0},{E7_USE_OUTPUT,1,E7_EXCLUSIVE,0}};
static const E7Claim hd_use[]={{E7_USE_ENGINE,2,E7_TIMESHARED,0},{E7_USE_OUTPUT,2,E7_EXCLUSIVE,0}};
static const E7Claim ba2_use[]={{E7_USE_COPROC_CODE,1,E7_EXCLUSIVE,0}};
static int32_t claims(uint32_t mode,E7Claims *o) {
    *o=(E7Claims){bird_use,mode==E7_PHOTO?5:0,1}; return E7_OK;
}
typedef struct { int running; E7Stamp stamp; } Mock;
static Mock s;
static int32_t prep(const E7Plan *p,void **out) {
    if (!p->resources) return E7_BUSY;
    *out=&s; return E7_OK;
}
static int32_t start(void *ctx,E7Stamp t,uint64_t deadline) {
    Mock *m=ctx;
    if (!deadline || m->running) return E7_BUSY;
    m->running=1; m->stamp=t; return E7_OK;
}
static int32_t pause_run(void *ctx,uint32_t reason,uint64_t deadline) {
    if (!deadline || reason!=E7_AREA) return E7_REJECT;
    ((Mock *)ctx)->running=0; return E7_OK;
}
static void stop(void *ctx) { *(Mock *)ctx=(Mock){0}; }
static int32_t status(const void *ctx,E7Status *o) {
    const Mock *m=ctx;
    *o=(E7Status){.stamp=m->stamp,.state=m->running?E7_STAGE_RUNNING:E7_STAGE_PAUSED};
    return E7_OK;
}
int main(void) {
    E7Model models[]={
        {"finder","Z8M1","pcnnp744-v1","bird-find",E7_ENGINE_IPU,E7_IN_GLOBAL,384,256,E7_SOURCE_CARD,1,11,1543790},
        {"examiner","BC2U","bird-exam-v1","bird-exam",E7_ENGINE_CORE2,E7_IN_CROP,384,256,E7_SOURCE_CARD,1,12,1455408}};
    E7Package p={"example.birds","1","birds","bird-af-v1",7,8,E7_ENHANCE,E7_PHOTO,2,models,0,0,4};
    E7Validator v={E7_PACKAGE_REV,sizeof(v),4,role,pair,NULL};
    assert(e7_package_ok(&p,E7_PHOTO,&v) && !e7_package_ok(&p,E7_MOVIE,&v));
    models[0].source=E7_SOURCE_INTERNAL;     /* one role from the body, one from the card */
    assert(e7_package_ok(&p,E7_PHOTO,&v));
    models[0].source=E7_SOURCE_INTERNAL+1; assert(!e7_package_ok(&p,E7_PHOTO,&v));
    models[0].source=0; assert(!e7_package_ok(&p,E7_PHOTO,&v));
    models[0].source=E7_SOURCE_CARD;
    models[1].asset=0; assert(!e7_package_ok(&p,E7_PHOTO,&v));
    models[1].asset=13; assert(!e7_package_ok(&p,E7_PHOTO,&v));
    models[1].asset=12; models[1].format="Z8M1"; assert(!e7_package_ok(&p,E7_PHOTO,&v));
    models[1].format="BC2U"; p.model_count=1; assert(!e7_package_ok(&p,E7_PHOTO,&v));
    p.model_count=2;
    /* Optional pure-data RANK table (0x0 E7_IN_NATIVE) and multi-entry container sub-handles. */
    E7Model rank_opt={"rank","rank-table-v1","rank754-v1","score-lut",E7_ENGINE_IPU,E7_IN_NATIVE,0,0,E7_SOURCE_CARD,0,0,0};
    assert(e7_model_ok(&rank_opt));
    rank_opt.asset=14; rank_opt.bytes=49152; assert(e7_model_ok(&rank_opt));
    rank_opt.height=1; assert(!e7_model_ok(&rank_opt));
    E7Model sub_a={"face","BC2U","face-c2-v1","face-eye",E7_ENGINE_CORE2,E7_IN_CROP,384,256,E7_SOURCE_CARD,1,0x2001,2500000};
    E7Model sub_b={"pose-aux","BC2X","pose-c2-v1","head-aux",E7_ENGINE_CORE2,E7_IN_CROP,384,256,E7_SOURCE_CARD,0,0x2002,1120032};
    assert(e7_model_ok(&sub_a) && e7_model_ok(&sub_b));
    E7Runtime r={E7_SERVICE_REV,sizeof(r),"bird-af-v1",claims,prep,NULL,start,pause_run,start,stop,status};
    assert(e7_runtime_ok(&r)); /* no mandatory per-frame callback */
    /* A runtime loaded after boot: listed, held, retired, then freed. */
    E7Runtime late=r; late.key="late-v1";
    E7Registered table[2]={0}, *h;
    uint64_t image=0;
    assert(!e7_registry_add(table,2,&r,0) && e7_registry_add(table,2,&r,5)==E7_REJECT);
    assert(!e7_registry_add(table,2,&late,5));
    late.revision--; assert(e7_registry_add(table,2,&late,6)==E7_REJECT); late.revision++;
    h=e7_registry_hold(table,2,"late-v1");
    assert(h==&table[1] && e7_registry_remove(h,&image)==E7_BUSY);
    assert(!e7_registry_retire(h) && !e7_registry_hold(table,2,"late-v1"));
    assert(e7_registry_remove(h,&image)==E7_BUSY && h->runtime==&late && !image);
    assert(e7_registry_add(table,2,&late,7)==E7_REJECT); /* old code still resident */
    e7_registry_drop(h); assert(!e7_registry_remove(h,&image) && image==5 && !h->runtime);
    assert(!e7_registry_hold(table,2,"late-v1") && !e7_registry_add(table,2,&late,7));
    assert(e7_registry_retire(&table[0])==E7_REJECT && e7_registry_remove(&table[0],&image)==E7_REJECT);
    E7Plan plan={1,{1,1,1,10},E7_PHOTO,E7_BASE,E7_CHANGE,&p,0};
    void *ctx=NULL; E7Status out;
    assert(r.prepare(&plan,&ctx)==E7_BUSY && !ctx);
    plan.resources=42;
    assert(!r.prepare(&plan,&ctx) && !r.activate(ctx,plan.stamp,300));
    E7Advice a={.stamp=plan.stamp,.source_frame=5,.frame=8,.expires_us=400,.fields=E7_DISTANCE,.distance=1};
    assert(e7_advice_current(&a,plan.stamp,8,300,E7_DISTANCE));
    assert(!e7_advice_current(&a,plan.stamp,8,300,E7_TRACK));
    assert(!e7_advice_current(&a,plan.stamp,8,401,E7_DISTANCE));
    /* Sampled on 5, consumed on 8. The sampled frame alone is not the target. */
    assert(!e7_advice_current(&a,plan.stamp,5,300,E7_DISTANCE));
    a.source_frame=9; assert(!e7_advice_current(&a,plan.stamp,8,300,E7_DISTANCE)); a.source_frame=5;
    E7Advice next=a;
    next.fields=E7_CROP; next.crop.earliest_frame=next.crop.latest_frame=8;
    assert(!e7_advice_current(&next,plan.stamp,8,300,E7_CROP));
    next.crop.earliest_frame=next.crop.latest_frame=9;
    assert(e7_advice_current(&next,plan.stamp,8,300,E7_CROP));
    E7Claims bird,vip={vip_use,2,1},hd={hd_use,2,1},ba2={ba2_use,1,0};
    assert(!r.claims(E7_PHOTO,&bird) && bird.running && e7_claims_ok(&bird) && e7_claims_ok(&vip));
    assert(e7_claims_conflict(&bird,&vip));  /* both write the focus result */
    assert(!e7_claims_conflict(&vip,&hd));   /* one scheduler, separate results */
    E7SubjectPortV0 port={.capabilities=E7_PORT_LIVE};
    assert(e7_port_allows(&port,&bird) && !e7_port_allows(&port,&ba2));
    port.capabilities|=E7_PORT_COPROC_RELOAD; assert(e7_port_allows(&port,&ba2));
    assert(!r.suspend(ctx,E7_AREA,400) && !r.get_status(ctx,&out) && out.state==E7_STAGE_PAUSED);
    ++plan.stamp.lease;
    assert(!r.resume(ctx,plan.stamp,500) && !r.get_status(ctx,&out));
    assert(!e7_advice_current(&a,out.stamp,8,300,E7_DISTANCE));
    r.deactivate(ctx);
    E7Drain dr={.health=2,.submitted=7,.completed=7,.active_jobs=1};
    assert(!e7_drained(&dr,2)); dr.active_jobs=0;
    assert(e7_drained(&dr,2) && !e7_drained(&dr,3));
    dr.callback_refs=1; assert(!e7_drained(&dr,2));
    dr.callback_refs=0; dr.gaps=1; assert(!e7_drained(&dr,2));
    assert(e7_return_target(E7_CHANGE,1)==E7_BASE);
    assert(e7_return_target(E7_CHANGE,0)==E7_FACTORY);
    assert(e7_return_target(E7_BYPASS,1)==E7_FACTORY);
    assert(e7_return_target(E7_EJECT,1)==E7_FACTORY);
    assert(e7_return_target(E7_DEVICE_FAULT,1)==E7_ISOLATED);
    assert(e7_return_target(E7_FORMAT,1)==E7_NO_TARGET && e7_return_target(E7_AREA,1)==E7_NO_TARGET);
    assert(e7_return_target(E7_REMOUNT,1)==E7_NO_TARGET && e7_return_target(99,1)==E7_NO_TARGET);
    E7Crop c={E7_IN_LAYER0,256,170,512,341,480,320,1,9,10};
    assert(e7_crop_fits(&c,1024,682,9) && !e7_crop_fits(&c,1024,682,8));
    c.w=UINT32_MAX; assert(!e7_crop_fits(&c,1024,682,9));
    puts("PASS: pair validation, lifecycle, lease, claims, frame timing, return targets, drain, crop bounds, sources and runtime loading");
    return 0;
}
