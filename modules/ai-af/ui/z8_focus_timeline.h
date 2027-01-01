/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_FOCUS_TIMELINE_H
#define Z8_FOCUS_TIMELINE_H
#include "z8_focus_subject.h"

/* The caller serializes access, supplies the source image token at capture
 * and the token of the image being presented at draw. Store value copies
 * only. Never inherit a focus verdict from an older display submission. */
enum { ZF_TIMELINE_DEPTH = 12 };
typedef struct {
    uint64_t token;
    uint32_t acquisition;
    ZfSubjectSample sample;
} ZfExposure;
typedef struct {
    ZfExposure rows[ZF_TIMELINE_DEPTH];
    uint32_t epoch;
    unsigned cursor, used;
} ZfTimeline;

static inline void zf_timeline_reset(ZfTimeline *q) {
    q->used = q->cursor = q->epoch = 0;
}

/* A sensor frame number may repeat across distinct CV acquisitions.
 * A given acquisition must still describe one and only one image. */
static inline int zf_timeline_push(ZfTimeline *q, uint32_t epoch, uint64_t token,
                                  uint32_t acquisition,
                                  const ZfSubjectSample *s) {
    if (!q) return 0;
    if (!epoch || !token || !s || !s->target.id || s->generation_id < 0 ||
        !s->source_width || !s->source_height || s->target.eye_id != s->target.id ||
        s->target.eye_frame != s->frame_id) {
        zf_timeline_reset(q);
        return 0;
    }
    if (q->used) {
        const ZfSubjectSample *p = &q->rows[q->cursor].sample;
        if (q->epoch != epoch || p->target.id != s->target.id ||
            p->generation_id != s->generation_id || p->selected_part_cat != s->selected_part_cat ||
            p->source_width != s->source_width || p->source_height != s->source_height) {
            zf_timeline_reset(q);
        } else if (s->frame_id - p->frame_id >= UINT32_C(0x80000000) ||
                   acquisition - q->rows[q->cursor].acquisition >= UINT32_C(0x80000000)) {
            return 0;
        } else if (acquisition == q->rows[q->cursor].acquisition) {
            if (q->rows[q->cursor].token != token || s->frame_id != p->frame_id) {
                zf_timeline_reset(q);
                return 0;
            }
            q->rows[q->cursor].sample = *s;
            return 1;
        }
    }
    q->epoch = epoch;
    q->cursor = (q->cursor + 1) % ZF_TIMELINE_DEPTH;
    q->rows[q->cursor] = (ZfExposure){token, acquisition, *s};
    if (q->used < ZF_TIMELINE_DEPTH) ++q->used;
    return 1;
}

static inline int zf_timeline_publish(ZfTimeline *q, uint32_t epoch, uint64_t token,
                                      const ZfSubjectSample *s) {
    return zf_timeline_push(q, epoch, token, s ? s->frame_id : 0, s);
}

static inline int zf_timeline_resolve(const ZfTimeline *q, uint32_t epoch, uint64_t token,
                                      const ZfSubjectSelection *now, unsigned max_age,
                                      ZfSubjectSample *sample, ZfSubjectSelection *owner) {
    if (!sample || !owner || owner == now) return 0;
    *sample = (ZfSubjectSample){0};
    *owner = (ZfSubjectSelection){0};
    if (!q || !token || q->epoch != epoch || !epoch || !now || now->valid != 1 ||
        now->group_id < 0 || now->state > ZF_LOCKED || max_age >= UINT32_C(0x80000000))
        return 0;
    for (unsigned k=0; k<q->used; ++k) {
        const ZfExposure *v = &q->rows[(q->cursor+ZF_TIMELINE_DEPTH-k)%ZF_TIMELINE_DEPTH];
        const ZfSubjectSample *s = &v->sample;
        if (v->token != token) continue;
        if (now->frame_id - s->frame_id > max_age || s->target.id != (uint32_t)now->group_id+1u ||
            s->generation_id != now->generation_id || s->selected_part_cat != now->selected_part_cat ||
            s->source_width != now->source_width || s->source_height != now->source_height)
            return 0;
        *sample = *s;
        *owner = *now;
        owner->frame_id = s->frame_id;
        sample->target.state = now->state;
        return 1;
    }
    return 0;
}
#endif
