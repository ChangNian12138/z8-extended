/* SPDX-License-Identifier: GPL-3.0-only
 * EXPEED 7 Subject Service | RFC v0.2, source revision 5.
 * Runtimes are registered at build time. Loading one later is exploratory,
 * see e7_runtime_registry_v0.h. */
#ifndef E7_SUBJECT_SERVICE_V0_H
#define E7_SUBJECT_SERVICE_V0_H
#include "e7_subject_package_v0.h"
#define E7_SERVICE_REV 5u
enum { E7_OK=0, E7_BUSY=1, E7_UNSUPPORTED=2, E7_TIMEOUT=3, E7_REJECT=4,
       E7_UNCERTAIN=5, E7_STALE=6 };
enum { E7_NO_TARGET=0, E7_FACTORY=1, E7_BASE=2, E7_SELECTED=3, E7_PREVIOUS=4, E7_ISOLATED=5 };
enum { E7_CHANGE=1, E7_AREA=2, E7_MODE=3, E7_EJECT=4, E7_BYPASS=5,
       E7_SHUTDOWN=6, E7_DEVICE_FAULT=7, E7_FORMAT=8,
       E7_REMOUNT=9 }; /* internal storage was mounted again, the card did not change */
/* ATTACHED means committed with detection or HUD refresh pending.
 * Detection can already be active while the old icon is still visible. */
enum { E7_STAGE_READY=1, E7_STAGE_RUNNING=2, E7_STAGE_PAUSED=3, E7_STAGE_FAILED=4,
       E7_STAGE_ATTACHED=5 };
typedef struct {
    uint64_t activation, mode, media, lease;  /* generations, not menu row numbers */
} E7Stamp; /* media counts card changes only, never a remount of internal storage */

/* What an owner uses. unit is a physical resource number issued by the Port,
 * so two logical slots on one engine carry the same unit. */
enum { E7_USE_ENGINE=1, E7_USE_MODEL=2, E7_USE_COPROC_CODE=3, E7_USE_IMAGE=4,
       E7_USE_MEMORY=5, E7_USE_HOOK=6, E7_USE_OUTPUT=7 };
enum { E7_READ=1, E7_TIMESHARED=2, E7_EXCLUSIVE=3 };
typedef struct {
    uint32_t kind, unit, access;
    uint32_t amount;                          /* bytes for E7_USE_MEMORY, else 0 */
} E7Claim;
typedef struct {
    const E7Claim *items;                     /* immutable while the runtime is registered */
    uint32_t count;
    uint32_t running;                         /* 1 if already started outside this service */
} E7Claims;

typedef struct {
    uint64_t request;
    E7Stamp stamp;
    uint32_t mode, target, reason;
    const E7Package *package;                /* NULL only for factory */
    uint64_t resources;                      /* trusted Port plan handle */
} E7Plan;
typedef struct {
    E7Stamp stamp;
    uint32_t state, error;
    uint64_t last_result_us, dropped;
} E7Status;
typedef struct {
    uint32_t revision, bytes;
    const char *key;
    int32_t (*claims)(uint32_t mode, E7Claims *); /* no side effects, valid before prepare */
    int32_t (*prepare)(const E7Plan *, void **); /* private, unpublished */
    /* Optional. Take over an instance that is already running, without restarting it.
     * NULL: a running instance stays with its owner and its claims count as taken. */
    int32_t (*adopt)(const E7Plan *, void **);
    int32_t (*activate)(void *, E7Stamp, uint64_t deadline_us);
    int32_t (*suspend)(void *, uint32_t reason, uint64_t deadline_us);
    int32_t (*resume)(void *, E7Stamp, uint64_t deadline_us); /* also after a failed suspend */
    void (*deactivate)(void *);                /* once per successful prepare or adopt */
    int32_t (*get_status)(const void *, E7Status *);
} E7Runtime;
/* Compare a pending refresh with a coherent snapshot of the current owner.
 * The caller must synchronize the final check with publication. */
static inline int e7_same_stamp(E7Stamp a, E7Stamp b) {
    return a.activation && a.lease && a.activation==b.activation &&
           a.mode==b.mode && a.media==b.media && a.lease==b.lease;
}
static inline int e7_runtime_ok(const E7Runtime *r) {
    return r && r->revision==E7_SERVICE_REV && r->bytes==sizeof(*r) && r->key &&
           *r->key && r->claims && r->prepare && r->activate && r->suspend && r->resume &&
           r->deactivate && r->get_status;
}
static inline int e7_claims_ok(const E7Claims *c) {
    if (!c || c->running>1 || (c->count && !c->items)) return 0;
    for (uint32_t i=0; i<c->count; ++i) {
        const E7Claim *a=&c->items[i];
        if (a->kind<E7_USE_ENGINE || a->kind>E7_USE_OUTPUT ||
            a->access<E7_READ || a->access>E7_EXCLUSIVE ||
            (a->kind==E7_USE_MEMORY)!=(a->amount!=0) ||
            (a->kind==E7_USE_OUTPUT && a->access==E7_TIMESHARED)) return 0;
    }
    return 1;
}
/* 1 if both owners cannot be active together. TIMESHARED needs a scheduler the
 * Port has qualified. Memory is a budget and is summed by Port.reserve instead. */
static inline int e7_claims_conflict(const E7Claims *a, const E7Claims *b) {
    for (uint32_t i=0; i<a->count; ++i)
        for (uint32_t j=0; j<b->count; ++j) {
            const E7Claim *x=&a->items[i], *y=&b->items[j];
            if (x->kind==E7_USE_MEMORY || x->kind!=y->kind || x->unit!=y->unit) continue;
            if (x->access==E7_READ && y->access==E7_READ) continue;
            if (x->access==E7_TIMESHARED && y->access==E7_TIMESHARED) continue;
            return 1;
        }
    return 0;
}
static inline int e7_uses(const E7Claims *c, uint32_t kind) {
    for (uint32_t i=0; i<c->count; ++i) if (c->items[i].kind==kind) return 1;
    return 0;
}
/* Return from a selected package. Selection of a different package uses
 * E7_SELECTED. E7_AREA suspends writes, E7_FORMAT rescans the catalog and
 * E7_REMOUNT only restarts unfinished reads. None of them changes the owner, so
 * all give E7_NO_TARGET, as does an unknown reason. */
static inline uint32_t e7_return_target(uint32_t reason, int verified_base) {
    if (reason==E7_DEVICE_FAULT) return E7_ISOLATED;
    if (reason==E7_BYPASS || reason==E7_EJECT || reason==E7_SHUTDOWN)
        return E7_FACTORY;
    if (reason==E7_CHANGE || reason==E7_MODE)
        return verified_base ? E7_BASE : E7_FACTORY;
    return E7_NO_TARGET;
}
#endif
