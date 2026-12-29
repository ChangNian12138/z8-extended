/* SPDX-License-Identifier: GPL-3.0-only
 * EXPEED 7 Subject Service | Port transaction, RFC v0.2, source revision 5.
 * Every call covers the entire affected resource set. */
#ifndef E7_SUBJECT_PORT_V0_H
#define E7_SUBJECT_PORT_V0_H
#include "e7_subject_service_v0.h"
#define E7_PORT_REVISION 5u
/* COPROC_RELOAD: the Port can reset, rewrite and cold-start the coprocessor
 * inside apply and restore_factory. Without it no plan may change its code. */
enum { E7_PORT_STATIC=1u, E7_PORT_LIVE=2u, E7_PORT_COPROC_RELOAD=4u };
enum { E7_MATCH=1, E7_DIFFERENT=2, E7_UNPROVEN=3 };
typedef struct E7Prepared E7Prepared;
typedef struct {
    uint64_t health, submitted, completed;
    uint32_t pending, reservations, reentries, active_jobs, callback_refs, gaps;
} E7Drain;
typedef struct {
    uint32_t revision, bytes, capabilities;
    void *ctx;
    /* Resolve the full resource set, including old owners and recovery buffers.
     * Sets resources and next lease only. A recovery plan reuses both, with
     * activation advanced by one. */
    int32_t (*reserve)(void *, E7Plan *);
    void (*unreserve)(void *, uint64_t resources);
    /* Reads every file it needs. E7_BUSY: internal storage was remounted during a
     * read. Nothing is kept and the worker may try again from the first byte. */
    int32_t (*prepare)(void *, const E7Plan *, E7Prepared **);
    void (*release)(void *, E7Prepared *);
    /* All times below are absolute monotonic deadlines in microseconds.
     * A failed close_gate leaves the gate open and the state unchanged. */
    int32_t (*close_gate)(void *, E7Prepared *, uint64_t deadline, uint64_t *health);
    int32_t (*drain)(void *, E7Prepared *, uint64_t deadline, E7Drain *);
    int32_t (*compare)(void *, E7Prepared *, uint64_t deadline, uint32_t *match);
    int32_t (*apply)(void *, E7Prepared *, uint64_t deadline);
    int32_t (*restore_factory)(void *, E7Prepared *, uint64_t deadline);
    int32_t (*verify)(void *, E7Prepared *, uint32_t target, uint64_t deadline);
    int32_t (*bind)(void *, E7Prepared *, uint32_t target, uint64_t deadline);
    /* Validate health plus request, publish the staged owner and reopen atomically.
     * PREVIOUS is allowed only before mutation. Failure leaves submissions closed.
     * E7_STALE: the request, mode or card generation moved on. FACTORY is never
     * stale, because recovery does not depend on the request or the card. */
    int32_t (*commit)(void *, E7Prepared *, const E7Plan *, uint64_t health,
                      uint32_t target, uint64_t deadline);
    /* After commit, gate open. Make a session that started earlier pick up the
     * committed owner and icon. Idempotent, never by synthetic shutter or AF-ON
     * input. Failure keeps the commit and is retried from the service worker. */
    int32_t (*refresh)(void *, E7Stamp, uint64_t deadline);
    void (*isolate)(void *, uint64_t resources); /* idempotent, also after commit */
} E7SubjectPortV0;
static inline int e7_port_ok(const E7SubjectPortV0 *p) {
    return p && p->revision==E7_PORT_REVISION && p->bytes==sizeof(*p) &&
           (p->capabilities & (E7_PORT_STATIC|E7_PORT_LIVE)) &&
           !(p->capabilities & ~(E7_PORT_STATIC|E7_PORT_LIVE|E7_PORT_COPROC_RELOAD)) &&
           p->reserve && p->unreserve && p->prepare && p->release && p->close_gate &&
           p->drain && p->compare && p->apply && p->restore_factory && p->verify &&
           p->bind && p->commit && p->refresh && p->isolate;
}
static inline int e7_port_allows(const E7SubjectPortV0 *p, const E7Claims *c) {
    return !e7_uses(c,E7_USE_COPROC_CODE) || (p->capabilities & E7_PORT_COPROC_RELOAD);
}
static inline int e7_drained(const E7Drain *s, uint64_t epoch) {
    return s && epoch && s->health==epoch && !s->gaps &&
           s->submitted==s->completed && !s->pending && !s->reservations &&
           !s->reentries && !s->active_jobs && !s->callback_refs;
}
#endif
