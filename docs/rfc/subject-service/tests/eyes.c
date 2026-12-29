/* SPDX-License-Identifier: GPL-3.0-only
 * Illustrative host checks only. No camera access or BH-02d implementation. */
#include "e7_af_strategy_v0.h"
#include <assert.h>

static int eye(const E7Candidate *v) {
    return v->part == E7_PART_EYE_LEFT || v->part == E7_PART_EYE_RIGHT;
}

static int kept(const E7Frame *f, const E7Ranking *r, uint16_t i) {
    return i < f->count && (r->keep & (UINT32_C(1) << i)) != 0;
}

/* Conservative subset for a fixture with known parent indices. */
static int pair_valid(const E7Frame *f, const E7Ranking *r, E7Pick p) {
    if (f->count > E7_AF_MAX_CANDIDATES) return 0;
    if (p.primary == E7_AF_NO_INDEX) return p.secondary == E7_AF_NO_INDEX;
    if (!kept(f, r, p.primary)) return 0;
    if (p.secondary == E7_AF_NO_INDEX) return 1;
    if (p.primary == p.secondary || !kept(f, r, p.secondary)) return 0;
    const E7Candidate *a = &f->candidates[p.primary], *b = &f->candidates[p.secondary];
    return eye(a) && eye(b) && a->parent_index == b->parent_index &&
           a->parent_index < f->count && f->candidates[a->parent_index].part == E7_PART_HEAD;
}

static int32_t sample_pick(void *ctx, const E7Frame *f, const E7Ranking *r, E7Pick *out) {
    (void)ctx;
    *out = (E7Pick){1,2};
    return pair_valid(f, r, *out) ? E7_AF_OK : E7_AF_PASS;
}

int main(void) {
    const E7Candidate c[] = {
        {.part=E7_PART_HEAD, .parent_index=E7_AF_NO_PARENT},
        {.part=E7_PART_EYE_LEFT, .bank=0, .parent_index=0},
        {.part=E7_PART_EYE_LEFT, .bank=1, .parent_index=0},
        {.part=E7_PART_HEAD, .parent_index=E7_AF_NO_PARENT},
        {.part=E7_PART_EYE_LEFT, .bank=1, .parent_index=3}
    };
    const E7Frame frame = {.count=5, .candidates=c};
    E7Ranking rank = {.keep=31};
    E7Pick p = {E7_AF_NO_INDEX, E7_AF_NO_INDEX};
    const E7AfStrategyV0 example = {.api=E7_AF_API_V0, .bytes=sizeof(E7AfStrategyV0),
                                    .revision=E7_AF_REVISION, .pick=sample_pick};
    assert(!(E7_AF_SUPPORTED_MASK & E7_AF_DETECT_CROP));
    assert(example.pick(0, &frame, &rank, &p) == E7_AF_OK);
    assert(p.primary == 1 && p.secondary == 2);
    assert(pair_valid(&frame, &rank, (E7Pick){2,1}));
    assert(pair_valid(&frame, &rank, (E7Pick){1,E7_AF_NO_INDEX}));
    assert(!pair_valid(&frame, &rank, (E7Pick){1,1}));
    assert(!pair_valid(&frame, &rank, (E7Pick){1,4}));
    assert(!pair_valid(&frame, &rank, (E7Pick){E7_AF_NO_INDEX,1}));
    assert(!pair_valid(&frame, &rank, (E7Pick){1,32}));
    rank.keep &= ~4u;
    assert(example.pick(0, &frame, &rank, &p) == E7_AF_PASS);
    return 0;
}
