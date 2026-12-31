/* SPDX-License-Identifier: GPL-3.0-only
 * Every single and double failure of a switch, against a mock device.
 * The mock models gate, model bytes, route, session and owner. No camera.
 * Card removal and a remount of internal storage are also tried at every step. */
#include "switch_ref.h"
#include <assert.h>
#include <stdio.h>
struct E7Prepared { int used; };
enum { STOCK=1, OLD=2, NEW=3 };
static struct {
    int gate, model, route, owner, session, isolated, wrote, inflight;
    int to_stock, late_fault, reserved, device, contexts, writing[4], closed_prepare;
    unsigned step, bad1, bad2, eject_at, remount_at;
    uint64_t media, mount;
    uint32_t match;
    E7Prepared prepared;
    E7Stamp published;
    int ready, early_af, delay_icon, icon, changes, redraws;
} w;
static int ctx_id[4]={0,1,2,3};
static int fails(void) {
    ++w.step;
    if (w.step==w.bad1) w.late_fault=w.wrote; /* had writing begun? */
    if (w.step==w.eject_at) ++w.media;
    if (w.step==w.remount_at) ++w.mount;
    return w.step==w.bad1 || w.step==w.bad2;
}
#define STEP if (fails()) return E7_UNCERTAIN
static int32_t p_reserve(void *c,E7Plan *p) { (void)c; STEP; ++w.reserved; p->resources=42; ++p->stamp.lease; return 0; }
static void p_unreserve(void *c,uint64_t r) { (void)c; assert(r==42); --w.reserved; }
static int32_t p_prepare(void *c,const E7Plan *p,E7Prepared **o) {
    uint64_t m=w.mount;       /* a file opened now belongs to this mount */
    (void)c; (void)p; STEP; assert(w.gate);
    if (m!=w.mount) return E7_BUSY;
    ++w.device; *o=&w.prepared; return 0;
}
static void p_release(void *c,E7Prepared *o) { (void)c; assert(o); --w.device; }
static int32_t p_close(void *c,E7Prepared *o,uint64_t d,uint64_t *h) { (void)c; (void)o; (void)d; STEP; w.gate=0; *h=7; return 0; }
static int32_t p_drain(void *c,E7Prepared *o,uint64_t d,E7Drain *s) {
    (void)c; (void)o; (void)d; assert(!w.gate);
    *s=(E7Drain){.health=7,.submitted=9,.completed=9};
    if (fails()) { s->completed=8; w.inflight=1; } /* a job has not come back yet */
    else w.inflight=0;
    return 0;
}
static int32_t p_compare(void *c,E7Prepared *o,uint64_t d,uint32_t *m) { (void)c; (void)o; (void)d; STEP; *m=w.match; return 0; }
static int32_t p_apply(void *c,E7Prepared *o,uint64_t d) {
    (void)c; (void)o; (void)d; assert(!w.gate && !w.writing[OLD] && !w.inflight);
    w.wrote=1; w.model=0; /* half written if it fails */
    w.ready=0;
    STEP; w.model=w.to_stock?STOCK:NEW;
    w.ready=1; /* internal handshake alone must not publish this owner */
    assert(!w.gate);
    return 0;
}
static int32_t p_restore(void *c,E7Prepared *o,uint64_t d) {
    (void)c; (void)o; (void)d;
    assert(!w.gate && !w.writing[NEW] && !w.writing[OLD] && !w.inflight);
    w.wrote=1; w.ready=0; w.model=0;
    STEP; w.model=STOCK; w.ready=1;
    assert(!w.gate);
    return 0;
}
static int32_t p_verify(void *c,E7Prepared *o,uint32_t t,uint64_t d) {
    (void)c; (void)o; (void)d; STEP;
    assert(w.ready && !w.gate);
    return w.model==(t==E7_FACTORY?STOCK:NEW)?0:E7_REJECT;
}
static int32_t p_bind(void *c,E7Prepared *o,uint32_t t,uint64_t d) { (void)c; (void)o; (void)d; assert(!w.gate && !w.inflight); w.wrote=1; w.route=0; STEP; w.route=t==E7_FACTORY?STOCK:NEW; return 0; }
static int32_t p_commit(void *c,E7Prepared *o,const E7Plan *p,uint64_t h,uint32_t t,uint64_t d) {
    (void)c; (void)o; (void)d; assert(!w.gate && h==7 && p->target==t);
    assert(t!=E7_PREVIOUS || !w.wrote);
    STEP;
    if (t!=E7_FACTORY && p->stamp.media!=w.media) return E7_STALE;
    w.owner=t==E7_FACTORY?STOCK:t==E7_PREVIOUS?w.owner:NEW;
    assert(w.ready);
    w.published=p->stamp;
    if (w.early_af) w.session=w.owner;
    w.gate=1; return 0;
}
static int32_t p_refresh(void *c,E7Stamp s,uint64_t d) {
    (void)c; (void)d; assert(w.gate); STEP;
    /* Model the Port's synchronized check and update. */
    if (!e7_same_stamp(w.published,s) || w.media!=s.media) return E7_STALE;
    if (w.session!=w.owner) { w.session=w.owner; ++w.changes; }
    if (w.delay_icon) return E7_BUSY;
    if (w.icon!=w.owner) { w.icon=w.owner; ++w.redraws; }
    return 0;
}
static void p_isolate(void *c,uint64_t r) { (void)c; (void)r; w.gate=0; w.isolated=1; }
static const E7SubjectPortV0 port={E7_PORT_REVISION,sizeof(port),E7_PORT_STATIC,NULL,p_reserve,p_unreserve,
    p_prepare,p_release,p_close,p_drain,p_compare,p_apply,p_restore,p_verify,p_bind,p_commit,p_refresh,p_isolate};
static const E7Claim use[]={{E7_USE_ENGINE,1,E7_TIMESHARED,0},{E7_USE_MODEL,754,E7_EXCLUSIVE,0},{E7_USE_OUTPUT,1,E7_EXCLUSIVE,0}};
static int32_t r_claims(uint32_t m,E7Claims *o) { (void)m; *o=(E7Claims){use,3,0}; return 0; }
static int32_t r_prepare(const E7Plan *p,void **o) { uint64_t m=w.mount; (void)p; STEP; assert(w.gate); if (m!=w.mount) return E7_BUSY; ++w.contexts; *o=&ctx_id[NEW]; return 0; }
static int32_t r_activate(void *c,E7Stamp s,uint64_t d) { (void)s; (void)d; STEP; w.writing[*(int *)c]=1; return 0; }
static int32_t r_suspend(void *c,uint32_t r,uint64_t d) { (void)r; (void)d; w.writing[*(int *)c]=0; STEP; return 0; }
static void r_deactivate(void *c) { w.writing[*(int *)c]=0; --w.contexts; }
static int32_t r_status(const void *c,E7Status *o) { (void)c; *o=(E7Status){0}; return 0; }
static const E7Runtime rt={E7_SERVICE_REV,sizeof(rt),"mock",r_claims,r_prepare,NULL,r_activate,r_suspend,r_activate,r_deactivate,r_status};
static unsigned seen[6], attached, cases, ejects, remounts;

static E7Owner begin(int from_old,int to_new,uint32_t match) {
    int start=from_old?OLD:STOCK;
    w=(__typeof__(w)){.gate=1,.ready=1,.icon=start,.model=start,.route=start,.owner=start,.session=start,.match=match,.media=1,.mount=1};
    if (match==E7_MATCH) w.model=to_new?NEW:STOCK; /* same bytes already resident */
    E7Owner live={0};
    live.plan.stamp=(E7Stamp){5,1,1,5};
    if (from_old) { live.rt=&rt; live.ctx=&ctx_id[OLD]; w.contexts=1; w.writing[OLD]=1; }
    return live;
}
static const E7Deadlines when={100,200,300};
/* The card leaves at one step, with or without one other failure. */
static void eject(int from_old,int to_new,uint32_t match,unsigned at,unsigned bad) {
    E7Owner live=begin(from_old,to_new,match);
    w.eject_at=at; w.bad1=bad;
    E7Plan plan={2,{6,1,1,5},E7_PHOTO,to_new?E7_SELECTED:E7_FACTORY,E7_CHANGE,NULL,0};
    E7Outcome o=e7_switch_ref(&port,&live,to_new?&rt:NULL,plan,when);
    ++ejects;
    assert(w.gate==(o.target!=E7_ISOLATED));
    if (!bad) assert(o.target!=E7_ISOLATED && o.target!=E7_PREVIOUS); /* removal alone is recoverable */
    if (!w.late_fault) assert(o.target!=E7_ISOLATED); /* one fault before writing: factory is still reachable */
    if (o.target!=E7_ISOLATED && live.rt) {
        /* Committed, or left alone, before the card went. The queued eject comes next, with no card read. */
        w.bad1=0; w.match=E7_DIFFERENT;
        plan=(E7Plan){3,live.plan.stamp,E7_PHOTO,e7_return_target(E7_EJECT,1),E7_EJECT,NULL,0};
        ++plan.stamp.activation; plan.stamp.media=w.media;
        /* apply() writes NEW in this mock, so ask it for the stock image instead */
        w.to_stock=1;
        o=e7_switch_ref(&port,&live,NULL,plan,when);
        assert(o.target==E7_FACTORY && !o.error);
    }
    if (o.target==E7_FACTORY) assert(w.model==STOCK && w.route==STOCK && w.owner==STOCK && !live.rt);
    assert(!w.writing[OLD] && !w.writing[NEW] && !w.device && !w.contexts &&
           w.reserved==(o.target==E7_ISOLATED));
}
/* Internal storage is remounted at one step. The owner never changes because of it. */
static void remount(int from_old,uint32_t match,unsigned at) {
    int start=from_old?OLD:STOCK;
    E7Owner live=begin(from_old,1,match), copy=live;
    E7Plan plan={2,{6,1,1,5},E7_PHOTO,E7_SELECTED,E7_CHANGE,NULL,0};
    w.remount_at=at;
    E7Outcome o=e7_switch_ref(&port,&live,&rt,plan,when);
    ++remounts;
    if (o.error) {
        assert(o.error==E7_BUSY && o.target==E7_NO_TARGET && w.gate && !w.wrote && w.owner==start);
        assert(live.rt==copy.rt && live.ctx==copy.ctx && live.plan.stamp.activation==copy.plan.stamp.activation);
        assert(w.writing[OLD]==from_old && !w.device && !w.reserved && w.contexts==from_old);
    }
    live=begin(from_old,1,match);
    w.remount_at=at;
    o=e7_switch_retry_ref(&port,&live,&rt,plan,when,2);
    assert(o.target==E7_SELECTED && !o.error && o.state==E7_STAGE_RUNNING && w.owner==NEW && w.media==1);
    /* Already running: a remount asks for nothing at all. */
    ++w.mount;
    assert(e7_return_target(E7_REMOUNT,1)==E7_NO_TARGET && w.owner==NEW && w.writing[NEW]);
}

static unsigned run(int from_old,int to_new,uint32_t match,unsigned a,unsigned b) {
    int start=from_old?OLD:STOCK;
    E7Owner live=begin(from_old,to_new,match);
    w.bad1=a; w.bad2=b;
    E7Plan plan={2,{6,1,1,5},E7_PHOTO,to_new?E7_SELECTED:E7_FACTORY,E7_CHANGE,NULL,0};
    E7Outcome o=e7_switch_ref(&port,&live,to_new?&rt:NULL,plan,when);
    ++cases;
    ++seen[o.target];
    attached+=o.state==E7_STAGE_ATTACHED;
    /* Submissions run unless isolated, and never on a half-written model. */
    assert(w.gate==(o.target!=E7_ISOLATED) && w.isolated==(o.target==E7_ISOLATED));
    if (w.gate) assert(w.model && w.route && (match==E7_MATCH || w.model==w.route) && w.owner==w.route);
    /* At most one owner writes, and only the published one. */
    assert(w.writing[NEW]==(w.gate && w.owner==NEW) && w.writing[OLD]==(w.gate && w.owner==OLD));
    if (o.target==E7_NO_TARGET || o.target==E7_PREVIOUS) assert(!w.wrote && w.owner==start);
    if (o.target==E7_FACTORY && to_new) assert(o.error && w.model==STOCK && !live.rt);
    if (o.target==E7_SELECTED) assert(!o.error && w.owner==NEW && live.ctx==&ctx_id[NEW]);
    if (o.state==E7_STAGE_RUNNING && o.target==E7_SELECTED) assert(w.session==NEW);
    if (o.state==E7_STAGE_ATTACHED) assert(w.gate && w.session==start);
    /* Everything prepared was given back exactly once. */
    assert(!w.device && w.contexts==(live.rt!=NULL) && w.reserved==(o.target==E7_ISOLATED));
    return w.step;
}
/* Reproduce the observed split between detection and the HUD on a mock.
 * Each changed generation is injected first before dispatch and then
 * between dispatch and publication. No stale request may reach the HUD. */
static void delayed_icon(void) {
    E7Owner live=begin(0,1,E7_DIFFERENT);
    E7Plan plan={2,{6,1,1,5},E7_PHOTO,E7_SELECTED,E7_CHANGE,NULL,0};
    w.early_af=1;
    w.delay_icon=1;
    E7Outcome o=e7_switch_ref(&port,&live,&rt,plan,when);
    assert(!o.error && o.target==E7_SELECTED && o.state==E7_STAGE_ATTACHED);
    assert(w.gate && w.session==NEW && w.icon==STOCK && !w.changes && !w.redraws);
    E7Stamp job=live.plan.stamp;
    assert(e7_refresh_ref(&port,&live,job,400)==E7_BUSY);
    w.delay_icon=0;
    assert(e7_refresh_ref(&port,NULL,job,450)==E7_STALE);
    E7Stamp moved[4]={job,job,job,job};
    ++moved[0].activation; ++moved[1].mode; ++moved[2].media; ++moved[3].lease;
    for (unsigned i=0;i<4;i++) {
        unsigned step=w.step;
        E7Owner next=live;
        next.plan.stamp=moved[i];
        assert(e7_refresh_ref(&port,&next,job,500)==E7_STALE && w.step==step);
        w.published=moved[i];
        assert(e7_refresh_ref(&port,&live,job,500)==E7_STALE && w.step==step+1);
        assert(w.session==NEW && w.icon==STOCK && !w.changes && !w.redraws);
    }
    w.published=job;
    assert(e7_refresh_ref(&port,&live,job,600)==E7_OK);
    assert(e7_refresh_ref(&port,&live,job,700)==E7_OK);
    assert(w.session==NEW && w.icon==NEW && !w.changes && w.redraws==1);
    rt.deactivate(live.ctx);
    puts("PASS: independent gate, active AF with delayed HUD, four stale stamps at two boundaries, one redraw");
}

int main(void) {
    delayed_icon();
    assert(e7_port_ok(&port) && e7_runtime_ok(&rt));
    for (int from=0;from<2;from++) for (int to=0;to<2;to++)
        for (uint32_t match=E7_MATCH;match<=E7_UNPROVEN;match++) {
            if (!to && match!=E7_MATCH) continue; /* the way back to stock is below */
            run(from,to,match,0,0);
            assert(to?seen[E7_SELECTED]:seen[E7_FACTORY]);
            for (unsigned a=1;a<=24;a++) for (unsigned b=a;b<=24;b++) run(from,to,match,a,b);
        }
    for (int from=0;from<2;from++) for (uint32_t match=E7_MATCH;match<=E7_UNPROVEN;match++)
        for (unsigned at=1;at<=24;at++) {
            remount(from,match,at);
            for (unsigned bad=0;bad<=24;bad++) eject(from,1,match,at,bad);
            if (match==E7_MATCH) for (unsigned bad=0;bad<=24;bad++) eject(from,0,match,at,bad);
        }
    for (int i=E7_FACTORY;i<=E7_ISOLATED;i++) assert(i==E7_BASE || seen[i]);
    assert(seen[E7_NO_TARGET] && attached);
    printf("PASS: %u switches with up to two failures. unchanged %u, selected %u, previous %u, factory %u, isolated %u, waiting for refresh %u\n",
           cases,seen[0],seen[E7_SELECTED],seen[E7_PREVIOUS],seen[E7_FACTORY],seen[E7_ISOLATED],attached);
    printf("PASS: %u card removals end on factory or isolated, %u storage remounts never change the owner\n",ejects,remounts);
    return 0;
}
