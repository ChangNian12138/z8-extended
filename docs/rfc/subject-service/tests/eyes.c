/* SPDX-License-Identifier: GPL-3.0-only
 * Illustrative host checks only. No camera access or BH-02d implementation. */
#include "e7_af_strategy_v0.h"
#include <assert.h>
#include <stdio.h>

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

/* Illustrative consumer of staged results, not a tracker implementation.
 * Cases from ye602a, S1/S2/S3/S8 in issue #13, comment 8191173192.
 * The ranking is the one retained for ordinary fallback. */
typedef struct { E7Pick picked; unsigned guard; } EyeState;
static int consume(const E7Frame *f, const E7Ranking *r, int result,
                   EyeState staged, EyeState *live) {
    if (f->count > E7_AF_MAX_CANDIDATES) return E7_AF_FAULT;
    if (result == E7_AF_PASS) {
        uint16_t best = f->default_index;
        if (!kept(f,r,best)) {
            best = E7_AF_NO_INDEX;
            for (uint16_t i=0; i<f->count; ++i)
                if (kept(f,r,i) && (best==E7_AF_NO_INDEX || r->score[i]>r->score[best]))
                    best = i;
        }
        live->picked = (E7Pick){best, E7_AF_NO_INDEX};
        return E7_AF_PASS;
    }
    if (result != E7_AF_OK || !pair_valid(f,r,staged.picked)) return E7_AF_FAULT;
    *live = staged;
    return E7_AF_OK;
}

static void ordinary_fallback(void) {
    const uint16_t none = E7_AF_NO_INDEX;
    E7Frame f = {.count=4, .default_index=0};
    E7Ranking r = {.keep=15u, .score={1,5,8,8}};
    EyeState live = {{none,none},2}, staged = {{1,2},3};
    const uint16_t expected[] = {0,2,3,none};
    const uint32_t masks[] = {15u,14u,10u,0u};
    for (unsigned i=0; i<4; ++i) {
        r.keep = masks[i];
        if (i==2) f.default_index = none;
        assert(consume(&f,&r,E7_AF_PASS,staged,&live)==E7_AF_PASS);
        assert(live.picked.primary==expected[i] && live.picked.secondary==none && live.guard==2);
    }
}

/* Negotiated, positive threshold only. The Port has already mapped and
 * trimmed the box. A zero request keeps the original detector filter. */
static int extent_ok(unsigned w, unsigned h, unsigned extent) {
    assert(extent>0);
    return w && h && (w>=extent || h>=extent);
}

static void guard_frames(void) {
    const uint16_t none = E7_AF_NO_INDEX;
    const E7Candidate c[] = {
        {.part=E7_PART_HEAD, .parent_index=E7_AF_NO_PARENT},
        {.part=E7_PART_EYE_LEFT, .parent_index=0},
        {.part=E7_PART_HEAD, .parent_index=E7_AF_NO_PARENT},
        {.part=E7_PART_EYE_LEFT, .parent_index=2},
        {.part=E7_PART_EYE_LEFT, .parent_index=2}
    };
    const unsigned lengths[] = {3,3,1}; /* S2 recovery, S3 flip, S8 two heads */
    unsigned guarded = 0;
    for (unsigned i=0; i<3; ++i) {
        E7Frame f = {.count=i==2 ? 5 : 2, .candidates=c, .default_index=1};
        E7Ranking r = {.keep=i==2 ? 31u : 3u};
        EyeState live = {{1,2},0};
        for (unsigned n=1; n<=lengths[i]; ++n) {
            EyeState hold = {{none,none}, live.guard+1};
            assert(pair_valid(&f,&r,(E7Pick){1,none})); /* legal but suppressed */
            assert(consume(&f,&r,E7_AF_OK,hold,&live)==E7_AF_OK);
            assert(live.picked.primary==none && live.picked.secondary==none && live.guard==n);
            ++guarded;
        }
        /* Counterfactual: PASS discards the staged count and allows fallback. */
        EyeState alternative = live;
        assert(consume(&f,&r,E7_AF_PASS,(EyeState){{none,none},0},&alternative)==E7_AF_PASS);
        assert(alternative.picked.primary==1 && alternative.picked.secondary==none);
        assert(alternative.guard==lengths[i]);
        if (i==2) {
            assert((r.keep & 24u)==24u);
            assert(consume(&f,&r,E7_AF_OK,(EyeState){{1,3},0},&live)==E7_AF_FAULT);
            assert(live.guard==1 && live.picked.primary==none);
        }
        if (i==1) {
            assert(consume(&f,&r,E7_AF_OK,(EyeState){{1,1},0},&live)==E7_AF_FAULT);
            assert(live.guard==3 && live.picked.primary==none);
            assert(consume(&f,&r,E7_AF_OK,(EyeState){{1,none},0},&live)==E7_AF_OK);
            assert(live.picked.primary==1 && live.picked.secondary==none && !live.guard);
        }
        if (i!=2) {
            E7Candidate both[] = {c[0],c[1],c[1]};
            both[2].bank=1;
            f=(E7Frame){.count=3, .candidates=both, .default_index=1};
            r.keep=7;
            E7Pick pair = i==0 ? (E7Pick){1,2} : (E7Pick){2,1};
            assert(consume(&f,&r,E7_AF_OK,(EyeState){pair,0},&live)==E7_AF_OK);
            assert(live.picked.primary==pair.primary && live.picked.secondary==pair.secondary);
            assert(!live.guard);
        }
    }
    assert(guarded==7);
}

int main(void) {
    _Static_assert(E7_AF_REVISION==3u,"explicit empty picks require eye revision 3");
    guard_frames();
    ordinary_fallback();
    assert(extent_ok(7,8,8) && extent_ok(8,7,8));
    assert(!extent_ok(6,6,8) && extent_ok(6,6,2));
    assert(!extent_ok(1,1,2) && extent_ok(1,2,2));
    assert(!extent_ok(0,8,2));
    puts("PASS: mapped extents, 7 staged guards, PASS fallback, pair rejection and recovery");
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
    assert(e7_af_revision_ok(&example));
    E7AfStrategyV0 old = example;
    old.revision = 2;
    assert(!e7_af_revision_ok(&old));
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
