/* SPDX-License-Identifier: GPL-3.0-only
 * Reference order for one switch. Illustrative, single-threaded, not a camera
 * implementation. It shows which call may follow which, and who cleans up. */
#ifndef E7_SWITCH_REF_H
#define E7_SWITCH_REF_H
#include "e7_subject_port_v0.h"
typedef struct { const E7Runtime *rt; void *ctx; E7Plan plan; } E7Owner; /* rt NULL: factory */
typedef struct { uint64_t change, recover, refresh; } E7Deadlines;       /* absolute, ascending */
typedef struct { uint32_t target, state; int32_t error; } E7Outcome;     /* target 0: nothing changed */

/* The worker owns a synchronized snapshot. A queued job carries only the stamp.
 * The Port rechecks it before publication. Discard E7_STALE without changing
 * the replacement owner's state. Never retry the whole switch for a redraw. */
static inline int32_t e7_refresh_ref(const E7SubjectPortV0 *p, const E7Owner *live,
                                     E7Stamp job, uint64_t deadline) {
    if (!live || !e7_same_stamp(live->plan.stamp,job)) return E7_STALE;
    return p->refresh(p->ctx,job,deadline);
}

static inline E7Outcome e7_switch_ref(const E7SubjectPortV0 *p, E7Owner *live,
                                     const E7Runtime *rt, E7Plan plan, E7Deadlines t) {
    E7Outcome out={E7_NO_TARGET,live->rt?E7_STAGE_RUNNING:E7_STAGE_READY,E7_OK};
    E7Claims use={0};
    E7Prepared *dev=NULL;
    E7Drain d={0};
    void *ctx=NULL;
    uint64_t health=0;
    uint32_t match=E7_UNPROVEN;
    int changed=0, started=0, drained=0;
    E7Plan back;
    /* Gate open. Card reads, allocation and hashing belong here. */
    if (rt && ((out.error=rt->claims(plan.mode,&use))!=E7_OK)) return out;
    if (rt && (!e7_claims_ok(&use) || !e7_port_allows(p,&use))) { out.error=E7_UNSUPPORTED; return out; }
    if ((out.error=p->reserve(p->ctx,&plan))!=E7_OK) return out;
    if ((out.error=p->prepare(p->ctx,&plan,&dev))!=E7_OK) goto unreserve;
    if (rt && (out.error=rt->prepare(&plan,&ctx))!=E7_OK) goto release;
    if ((out.error=p->close_gate(p->ctx,dev,t.change,&health))!=E7_OK) goto stop;
    /* Gate closed. No file access and no allocation until commit. */
    if (live->rt && (out.error=live->rt->suspend(live->ctx,plan.reason,t.change))!=E7_OK) goto recover;
    if ((out.error=p->drain(p->ctx,dev,t.change,&d))!=E7_OK) goto recover;
    if (!e7_drained(&d,health)) { out.error=E7_TIMEOUT; goto recover; }
    drained=1;
    if ((out.error=p->compare(p->ctx,dev,t.change,&match))!=E7_OK) goto recover;
    if (match!=E7_MATCH) {
        changed=1;
        if ((out.error=p->apply(p->ctx,dev,t.change))!=E7_OK) goto recover;
    }
    if ((out.error=p->verify(p->ctx,dev,plan.target,t.change))!=E7_OK) goto recover;
    changed=1; /* bind changes the route even when the weights matched */
    if ((out.error=p->bind(p->ctx,dev,plan.target,t.change))!=E7_OK) goto recover;
    if (rt) {
        started=1;
        if ((out.error=rt->activate(ctx,plan.stamp,t.change))!=E7_OK) goto recover;
    }
    if ((out.error=p->commit(p->ctx,dev,&plan,health,plan.target,t.change))!=E7_OK) goto recover;
    if (live->rt) live->rt->deactivate(live->ctx);
    *live=(E7Owner){rt,ctx,plan};
    ctx=NULL;
    out.target=plan.target;
    goto refresh;

recover:
    back=plan;
    ++back.stamp.activation;     /* results of the failed target become stale */
    if (started) (void)rt->suspend(ctx,plan.reason,t.recover);
    if (!changed) {
        back.target=E7_PREVIOUS;
        back.package=live->plan.package;
        if (!live->rt || live->rt->resume(live->ctx,back.stamp,t.recover)==E7_OK) {
            int32_t e=p->commit(p->ctx,dev,&back,health,E7_PREVIOUS,t.recover);
            if (e==E7_OK) {
                live->plan=back;
                out.target=E7_PREVIOUS;
                goto stop;
            }
            /* The card left before anything was written. The old owner may not come
             * back, but a quiet device can still return to factory. */
            if (e==E7_STALE &&
                (!live->rt || live->rt->suspend(live->ctx,E7_EJECT,t.recover)==E7_OK) &&
                (drained || (p->drain(p->ctx,dev,t.recover,&d)==E7_OK && e7_drained(&d,health)))) {
                ++back.stamp.activation;
                changed=1;
            }
        }
    }
    if (changed) {
        back.target=E7_FACTORY;
        back.package=NULL;
        if (p->restore_factory(p->ctx,dev,t.recover)==E7_OK &&
            p->verify(p->ctx,dev,E7_FACTORY,t.recover)==E7_OK &&
            p->bind(p->ctx,dev,E7_FACTORY,t.recover)==E7_OK &&
            p->commit(p->ctx,dev,&back,health,E7_FACTORY,t.recover)==E7_OK) {
            if (live->rt) live->rt->deactivate(live->ctx);
            *live=(E7Owner){.plan=back};
            out.target=E7_FACTORY;
            goto refresh;
        }
    }
    p->isolate(p->ctx,plan.resources);
    if (live->rt) live->rt->deactivate(live->ctx);
    *live=(E7Owner){.plan=back};
    out.target=E7_ISOLATED;
    out.state=E7_STAGE_FAILED;
    goto stop;

refresh:
    out.state=live->rt?E7_STAGE_RUNNING:E7_STAGE_READY;
    /* STALE cancels this job. Only a pending refresh should be retried. */
    {
        int32_t result=e7_refresh_ref(p,live,live->plan.stamp,t.refresh);
        if (result!=E7_OK && result!=E7_STALE) out.state=E7_STAGE_ATTACHED;
    }
stop:
    if (ctx) rt->deactivate(ctx);
release:
    p->release(p->ctx,dev);
unreserve:
    if (out.target!=E7_ISOLATED) p->unreserve(p->ctx,plan.resources);
    return out;
}

/* Internal storage may be remounted while files are read, for example after
 * standby. That is not a card change: the owner keeps running and only the
 * unfinished reads start again. */
static inline E7Outcome e7_switch_retry_ref(const E7SubjectPortV0 *p, E7Owner *live,
                                            const E7Runtime *rt, E7Plan plan, E7Deadlines t,
                                            unsigned tries) {
    E7Outcome o;
    do o=e7_switch_ref(p,live,rt,plan,t);
    while (o.target==E7_NO_TARGET && o.error==E7_BUSY && tries && --tries);
    return o;
}
#endif
