/* SPDX-License-Identifier: GPL-3.0-only
 * EXPEED 7 AF Extensions | EXPLORATORY, RFC v0.2, source revision 4.
 * Optional adapter for trusted native producers. No shipping runtime needs it,
 * and Subject Service never requires a generic frame loop. */
#ifndef E7_AF_EXTENSIONS_V0_H
#define E7_AF_EXTENSIONS_V0_H
#include "e7_subject_service_v0.h"
#define E7_EXT_REV 4u
enum {
    E7_OBSERVE=1u, E7_CROP=2u, E7_TRACK=4u, E7_PARTS=8u, E7_IDENTITY=16u,
    E7_PHASE=32u, E7_DISTANCE=64u, E7_FORECAST=128u, E7_CONTROL=256u, E7_WINDOW=512u
};
#define E7_EXT_KNOWN 1023u
enum { E7_EVENT_IMAGE=1, E7_EVENT_RESULT, E7_EVENT_PHASE, E7_EVENT_INPUT, E7_EVENT_TICK };
typedef struct {
    E7Stamp stamp;
    uint64_t frame, sampled_us, expires_us; /* frame the data was sampled on */
    uint32_t role, kind;             /* role index for a model result */
    uint64_t sequence, transform;    /* per producer, source-to-common mapping */
    uint64_t observation;            /* bounded native handle, borrowed during dispatch */
} E7Event;
/* Where the Port will consume the advice. It can be later than the sampled frame. */
typedef struct {
    uint64_t frame, now_us, deadline_us;
} E7Apply;
typedef struct {
    uint32_t plane, x, y, w, h;      /* source pixels, half-open */
    uint32_t dst_w, dst_h, role;
    uint64_t earliest_frame, latest_frame;
} E7Crop;
typedef struct {
    E7Stamp stamp;
    uint64_t source_frame, frame;    /* sampled on, applied on */
    uint64_t expires_us;
    uint32_t fields;
    E7Crop crop;                     /* E7_CROP, a later detection */
    uint64_t track, parts, focus_window, distance, prediction, identity;
    /* Local references to typed, checked advice. Identity is read-only. */
} E7Advice;
typedef struct {
    uint32_t revision, bytes, offered, required;
    int32_t (*handle)(void *ctx, const E7Event *, const E7Apply *, E7Advice *);
} E7Extension;
static inline int e7_extension_ok(const E7Extension *ext, uint32_t available) {
    return ext && ext->revision==E7_EXT_REV && ext->bytes==sizeof(*ext) && ext->handle &&
           !(ext->offered & ~E7_EXT_KNOWN) && !(ext->required & ~(ext->offered & available));
}
static inline int e7_event_current(const E7Event *e, E7Stamp s, uint64_t now) {
    return e && e7_same_stamp(e->stamp,s) &&
           e->sampled_us<=now && now<=e->expires_us;
}
static inline int e7_advice_current(const E7Advice *a, E7Stamp live, uint64_t frame,
                                    uint64_t now, uint32_t granted) {
    const uint32_t outputs=E7_CROP|E7_TRACK|E7_PARTS|E7_IDENTITY|E7_DISTANCE|E7_FORECAST|E7_WINDOW;
    return a && e7_same_stamp(a->stamp,live) && a->frame==frame &&
           a->source_frame<=a->frame && now<=a->expires_us &&
           !(a->fields & ~(outputs & granted)) &&
           (!(a->fields & E7_CROP) || (a->crop.earliest_frame>a->frame &&
                                      a->crop.earliest_frame<=a->crop.latest_frame));
}
/* Coarse eligibility only. Check the source extent independently of destination shape. */
static inline int e7_crop_fits(const E7Crop *c, uint32_t w, uint32_t h, uint64_t frame) {
    return c && c->w && c->h && c->dst_w && c->dst_h &&
           c->x<w && c->y<h && c->w<=w-c->x && c->h<=h-c->y &&
           c->earliest_frame<=frame && frame<=c->latest_frame;
}
#endif
