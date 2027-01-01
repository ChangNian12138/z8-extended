/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_people_keep.h"

/* Positions are 1/64 pixel of a picture 384 wide, ratios are 1/1024. Times were
 * tuned with one result every 50 ms and are kept in ms for other rates. */
enum { ONE = 1024, PX = 64, WIDE = 384, FAR = 9 * ONE, FRAME_MS = 50, Q15_ONE = 32768 };
enum {
    LOW = 300, SURE = 500, CLEAR = 600, CERT_SCORE = 610, HANDED = 700,
    GATE = 922, GROW = 61, GATE_MOST = 2048, PAIRS = 1638,
    SPEED_MOST = 614, SPEED_FADES = 717,
    KEPT_MS = 2000, OTHERS_MS = 1500, GIVE_UP = 24, TRIES = 60,
    TORSO_NEW_MS = 150, TORSO_CARRIES_MS = 300, TORSO_GONE_MS = 350, TORSO_GONE_MOST_MS = 550,
    TORSO_NEAR = 461, TORSO_APART = 410, TORSO_TIES = 512, SITS = 4, SITS_LATE = 11,
    /* e5-R10 peer coexistence & session-only BODYNP constants */
    COEXIST_TICKS = 3,
    BODY_FRESH_MS = 1800,
    LONG_OCCL_MS  = 12 * FRAME_MS,
    LATE_COLD_SEEN = 14,
    COS_SAME_PRIOR_Q15 = 26214, /* 0.80 * 32768 */
    COS_SWAP_VOTE_Q15  = 26214, /* 0.80 * 32768 */
    COS_SWAP_MARG_Q15  =  3277, /* 0.10 * 32768 */
    COS_LONG_POS_Q15   = 24248, /* 0.74 * 32768 */
    COS_LONG_MARG_Q15  =  2621, /* 0.08 * 32768 */
    COS_ANCH_CONT_Q15  = 20316, /* 0.62 * 32768 */
    COS_VETO_LOW_Q15   = 13763, /* 0.42 * 32768 */
    COS_VETO_PEER_Q15  =  1966  /* 0.06 * 32768 */
};

static inline int32_t least(int32_t a, int32_t b) { return a < b ? a : b; }
static inline int32_t most(int32_t a, int32_t b) { return a > b ? a : b; }
static inline int32_t size_of(int32_t v) { return v < 0 ? -v : v; }
static inline int32_t part_of(int32_t v, int32_t k) { return (int32_t)((int64_t)v * k / ONE); }
static inline int32_t ratio(int32_t a, int32_t b) { return (int32_t)((int64_t)a * ONE / most(b, 1)); }

/* Camera pixels to the own unit, within four pictures whatever comes in. */
static inline int32_t scaled(int32_t v, int32_t width)
{
    const int32_t end = 4 * WIDE * PX;

    return most(least(most(least(v, INT16_MAX), INT16_MIN) * (WIDE * PX) / width, end), -end);
}

static uint32_t isqrt64(uint64_t v)
{
    uint64_t r = 0, bit = UINT64_C(1) << 62;

    while (bit > v)
        bit >>= 2;
    for (; bit; bit >>= 2) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
    }
    return (uint32_t)r;
}

static int32_t distance(int32_t x, int32_t y)
{
    return (int32_t)isqrt64((uint64_t)((int64_t)x * x + (int64_t)y * y));
}

/* |ln(a / b)| in ONE = 1024 units */
static int32_t apart(int32_t a, int32_t b)
{
    int32_t r = a > b ? ratio(a, b) : ratio(b, a), n = 0;

    while (r >= 2 * ONE) {
        r >>= 1;
        n++;
    }
    r -= ONE;
    return (n * ONE + r * (1379 - 355 * r / ONE) / ONE) * 710 / ONE;
}

static inline int same_size(int32_t a, int32_t b, int32_t from, int32_t to)
{
    const int32_t r = ratio(a, b);

    return r > from && r < to;
}

static inline const struct keep_hit *part(const struct keep_state *s, const struct keep_head *h, enum keep_part p)
{
    return h->part[p] < 0 ? 0 : &s->hits.hit[p][h->part[p]];
}

static inline int real(const struct keep_head *h) { return h->part[KEEP_HEAD] >= 0 || h->part[KEEP_FACE] >= 0; }
static inline int now(const struct keep_state *s, const struct keep_track *t) { return t->look == s->look; }
static inline uint32_t age(const struct keep_state *s, const struct keep_track *t) { return s->ms - t->ms; }
static inline uint32_t torso_age(const struct keep_state *s, const struct keep_track *t) { return s->ms - t->torso_ms; }

static inline int32_t rel_dist(int32_t x1, int32_t y1, int32_t z1, int32_t x2, int32_t y2, int32_t z2)
{
    return ratio(distance(x1 - x2, y1 - y2), most((z1 + z2) / 2, 6 * PX));
}

/* ============================================================================
 * Pure-Integer 64-D Q7 Cosine Similarity & Pre-Crossing Anchor Memory (e5-R10)
 * ============================================================================ */

static int keep_norm_q7(const int8_t in_q7[KEEP_BODY_DIM], int8_t out_q7[KEEP_BODY_DIM])
{
    uint64_t s2 = 0;

    for (int i = 0; i < KEEP_BODY_DIM; i++) {
        int32_t v = (int32_t)in_q7[i];
        s2 += (uint64_t)(v * v);
    }
    if (s2 < 64u)
        return 0;
    uint32_t nrm = isqrt64(s2 << 14); /* Q7 * 128 -> Q14 norm */
    if (nrm == 0u)
        return 0;
    for (int i = 0; i < KEEP_BODY_DIM; i++) {
        int32_t sc = ((int32_t)in_q7[i] * 16256 + (int32_t)(nrm >> 1)) / (int32_t)nrm; /* 127 * 128 */
        out_q7[i] = (int8_t)most(-127, least(127, sc));
    }
    return 1;
}

static int32_t keep_cos_q15(const int8_t a[KEEP_BODY_DIM], const int8_t b[KEEP_BODY_DIM])
{
    int64_t dot = 0;
    uint64_t na2 = 0, nb2 = 0;

    for (int i = 0; i < KEEP_BODY_DIM; i++) {
        int32_t va = (int32_t)a[i], vb = (int32_t)b[i];
        dot += (int64_t)va * (int64_t)vb;
        na2 += (uint64_t)(va * va);
        nb2 += (uint64_t)(vb * vb);
    }
    if (na2 < 64u || nb2 < 64u)
        return -2 * Q15_ONE;
    uint32_t denom = isqrt64(na2 * nb2);
    if (denom == 0u)
        return -2 * Q15_ONE;
    int64_t q15 = (dot * Q15_ONE) / (int64_t)denom;
    return (int32_t)most(-Q15_ONE, least(Q15_ONE, (int32_t)q15));
}

static void keep_blend_anchor_q7(int8_t anchor[KEEP_BODY_DIM], const int8_t obs[KEEP_BODY_DIM])
{
    int8_t mixed[KEEP_BODY_DIM];

    for (int i = 0; i < KEEP_BODY_DIM; i++) {
        int32_t v = (82 * (int32_t)anchor[i] + 18 * (int32_t)obs[i] + 50) / 100;
        mixed[i] = (int8_t)most(-127, least(127, v));
    }
    (void)keep_norm_q7(mixed, anchor);
}

static void release_body_slot(struct keep_state *s, struct keep_track *t)
{
    if (t->body_slot >= 0 && t->body_slot < KEEP_BODY_SLOTS) {
        s->body_pool[t->body_slot].in_use = 0;
        s->body_pool[t->body_slot].anchor_n = 0;
        s->body_pool[t->body_slot].live_n = 0;
    }
    t->body_slot = -1;
}

static struct keep_body_slot *body_of(struct keep_state *s, const struct keep_track *t)
{
    if (t->body_slot < 0 || t->body_slot >= KEEP_BODY_SLOTS)
        return 0;
    struct keep_body_slot *bs = &s->body_pool[t->body_slot];
    return bs->in_use ? bs : 0;
}

static const struct keep_body_slot *cbody_of(const struct keep_state *s, const struct keep_track *t)
{
    if (t->body_slot < 0 || t->body_slot >= KEEP_BODY_SLOTS)
        return 0;
    const struct keep_body_slot *bs = &s->body_pool[t->body_slot];
    return bs->in_use ? bs : 0;
}

static struct keep_body_slot *ensure_body_slot(struct keep_state *s, int track_idx)
{
    struct keep_track *t = &s->track[track_idx];
    struct keep_body_slot *bs = body_of(s, t);
    if (bs)
        return bs;

    int pick = -1;
    uint32_t oldest_age = 0;
    for (int i = 0; i < KEEP_BODY_SLOTS; i++) {
        if (!s->body_pool[i].in_use) {
            pick = i;
            break;
        }
    }
    if (pick < 0) {
        for (int i = 0; i < KEEP_BODY_SLOTS; i++) {
            int owner = -1;
            for (int a = 0; a < KEEP_TRACKS; a++) {
                if (s->track[a].on && s->track[a].body_slot == i) {
                    owner = a;
                    break;
                }
            }
            if (owner == s->me)
                continue;
            uint32_t a_ms = s->ms - s->body_pool[i].last_ms;
            if (owner < 0 || pick < 0 || a_ms >= oldest_age) {
                oldest_age = a_ms;
                pick = i;
                if (owner < 0)
                    break;
            }
        }
    }
    if (pick < 0)
        return 0;
    for (int a = 0; a < KEEP_TRACKS; a++) {
        if (s->track[a].body_slot == pick)
            s->track[a].body_slot = -1;
    }
    bs = &s->body_pool[pick];
    *bs = (struct keep_body_slot){ .in_use = 1, .last_ms = s->ms };
    t->body_slot = (int8_t)pick;
    return bs;
}

void z8_keep_forget(struct keep_state *s)
{
    for (int i = 0; i < KEEP_TRACKS; i++) {
        s->track[i].on = 0;
        s->track[i].body_slot = -1;
    }
    for (int i = 0; i < KEEP_BODY_SLOTS; i++)
        s->body_pool[i].in_use = 0;
    for (int i = 0; i < 3; i++)
        s->body_obs[i].valid = 0;
    s->me = -1;
    s->starts = s->running = s->heads = 0;
    s->look = s->ms = s->before_ms = s->numbers = s->tries = s->unseen = 0;
}

void z8_keep_start(struct keep_state *s, int32_t x, int32_t y, int32_t size, int32_t width)
{
    if (width <= 0)
        return;
    s->first_x = scaled(x, width);
    s->first_y = scaled(y, width);
    s->first_z = most(scaled(size, width), 4 * PX);
    s->tries = 0;
    s->starts = 1;
}

static int match_body_obs_for_head(const struct keep_state *s, const struct keep_head *h);
static void update_track_body_memory(struct keep_state *s, int a, int head_idx, int jumped);

void z8_keep_feed_body(struct keep_state *s, int32_t x, int32_t y, int32_t w, int32_t h,
                       const int8_t emb_q7[KEEP_BODY_DIM], int32_t width, uint32_t ms)
{
    int8_t norm[KEEP_BODY_DIM];
    int slot = 0;

    if (!s || !emb_q7 || width <= 0 || !keep_norm_q7(emb_q7, norm))
        return;
    for (int i = 0; i < 3; i++) {
        if (!s->body_obs[i].valid) {
            slot = i;
            break;
        }
        if ((uint32_t)(ms - s->body_obs[i].ms) >= (uint32_t)(ms - s->body_obs[slot].ms))
            slot = i;
    }
    int32_t sw = most(scaled(w, width), 6 * PX);
    int32_t sh = most(scaled(h, width), 6 * PX);
    s->body_obs[slot].x = scaled(x, width);
    s->body_obs[slot].y = scaled(y, width);
    /* Convert torso box width/height to head-scale z (~0.55 * torso_w) if torso-shaped */
    s->body_obs[slot].z = (sh > sw * 6 / 5) ? most(55 * sw / 100, 6 * PX) : most(sw, sh);
    s->body_obs[slot].ms = ms;
    s->body_obs[slot].valid = 1;
    for (int k = 0; k < KEEP_BODY_DIM; k++)
        s->body_obs[slot].emb_q7[k] = norm[k];

    if (s->running) {
        for (int a = 0; a < KEEP_TRACKS; a++) {
            const struct keep_track *t = &s->track[a];
            if (!t->on || !now(s, t) || t->head < 0)
                continue;
            if (match_body_obs_for_head(s, &s->head[t->head]) == slot) {
                update_track_body_memory(s, a, t->head, 0);
                break;
            }
        }
    }
}

static int match_body_obs_for_head(const struct keep_state *s, const struct keep_head *h)
{
    int best = -1;
    int32_t best_d = 870; /* 0.85 * ONE */

    for (int i = 0; i < 3; i++) {
        const struct keep_body_obs *bo = &s->body_obs[i];
        int32_t rx = h->x, ry = h->y, rz = h->z;

        if (!bo->valid || (uint32_t)(s->ms - bo->ms) > 3u * FRAME_MS)
            continue;
        if (h->part[KEEP_TORSO] >= 0) {
            const struct keep_hit *tb = &s->hits.hit[KEEP_TORSO][h->part[KEEP_TORSO]];
            rx = tb->x;
            ry = tb->y;
            rz = most(55 * tb->w / 100, 6 * PX);
        }
        int32_t d = rel_dist(rx, ry, rz, bo->x, bo->y, bo->z);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

static int head_is_crowded(const struct keep_state *s, int head_idx)
{
    const struct keep_head *h = &s->head[head_idx];

    for (int k = 0; k < s->heads; k++) {
        if (k == head_idx)
            continue;
        if (rel_dist(h->x, h->y, h->z, s->head[k].x, s->head[k].y, s->head[k].z) < 1434 /* 1.40 * ONE */)
            return 1;
    }
    return 0;
}

/* e5-R10 same_prior: ONLY compare pre-existing protected anchor_q7 templates of me / coexisted peers. */
static int same_prior_tracks(const struct keep_state *s, int a, int b)
{
    const struct keep_track *ta = &s->track[a], *tb = &s->track[b];
    const struct keep_body_slot *ba, *bb;

    if (a == b || !ta->on || !tb->on)
        return 0;
    if (!(a == s->me || ta->beside >= COEXIST_TICKS) ||
        !(b == s->me || tb->beside >= COEXIST_TICKS))
        return 0;
    ba = cbody_of(s, ta);
    bb = cbody_of(s, tb);
    if (!ba || !bb || ba->anchor_n == 0 || bb->anchor_n == 0)
        return 0;
    return keep_cos_q15(ba->anchor_q7, bb->anchor_q7) > COS_SAME_PRIOR_Q15;
}

static void refresh_risk_and_same(struct keep_state *s)
{
    for (int a = 0; a < KEEP_TRACKS; a++) {
        struct keep_track *t = &s->track[a];
        int risk = 0, same = 0;

        if (!t->on)
            continue;
        for (int b = 0; b < KEEP_TRACKS; b++) {
            const struct keep_track *u = &s->track[b];

            if (b == a || !u->on)
                continue;
            if (age(s, u) <= 3u * FRAME_MS && rel_dist(t->px, t->py, t->z, u->px, u->py, u->z) < 1536 /* 1.50 * ONE */)
                risk = 1;
            if (age(s, u) <= 4u * FRAME_MS && same_prior_tracks(s, a, b))
                same = 1;
        }
        t->risk = (uint8_t)risk;
        t->same = (uint8_t)same;
    }
}

static void update_track_body_memory(struct keep_state *s, int a, int head_idx, int jumped)
{
    struct keep_track *t = &s->track[a];
    const struct keep_head *h = &s->head[head_idx];
    const int crowded = head_is_crowded(s, head_idx);
    const int obs_i = match_body_obs_for_head(s, h);

    if (jumped) {
        struct keep_body_slot *bs = body_of(s, t);
        if (bs)
            bs->live_n = 0;
    }
    if (obs_i < 0 || crowded || h->score < 520)
        return;

    struct keep_body_slot *bs = ensure_body_slot(s, a);
    if (!bs)
        return;
    const struct keep_body_obs *bo = &s->body_obs[obs_i];
    s->body_obs[obs_i].valid = 0;
    bs->last_ms = s->ms;

    /* Avoid pushing duplicate single-exposure observation twice */
    if (bs->live_n == 0 || bs->live_ms[bs->live_n - 1] != bo->ms) {
        if (bs->live_n == 2 && (uint32_t)(s->ms - bs->live_ms[1]) <= BODY_FRESH_MS) {
            for (int k = 0; k < KEEP_BODY_DIM; k++)
                bs->live_q7[0][k] = bs->live_q7[1][k];
            bs->live_ms[0] = bs->live_ms[1];
            for (int k = 0; k < KEEP_BODY_DIM; k++)
                bs->live_q7[1][k] = bo->emb_q7[k];
            bs->live_ms[1] = bo->ms;
        } else if (bs->live_n == 1 && (uint32_t)(s->ms - bs->live_ms[0]) <= BODY_FRESH_MS) {
            for (int k = 0; k < KEEP_BODY_DIM; k++)
                bs->live_q7[1][k] = bo->emb_q7[k];
            bs->live_ms[1] = bo->ms;
            bs->live_n = 2;
        } else {
            for (int k = 0; k < KEEP_BODY_DIM; k++)
                bs->live_q7[0][k] = bo->emb_q7[k];
            bs->live_ms[0] = bo->ms;
            bs->live_n = 1;
        }
    }

    /* e5-R10 learn(): NEVER adapt anchor_q7 while uncertain, frozen, at crossing risk,
     * or (for peer tracks) while the protagonist is missing or uncertain! */
    if (!t->certain || t->freeze || t->risk || crowded || !real(h))
        return;
    if (s->me >= 0 && a != s->me) {
        const struct keep_track *me = &s->track[s->me];
        if (!now(s, me) || !me->certain)
            return;
    }
    t->anchor_z = t->anchor_z > 0 ? (86 * t->anchor_z + 14 * h->z) / 100 : h->z;
    if (bs->anchor_n == 0) {
        for (int k = 0; k < KEEP_BODY_DIM; k++)
            bs->anchor_q7[k] = bo->emb_q7[k];
        bs->anchor_n = 1;
    } else if (keep_cos_q15(bo->emb_q7, bs->anchor_q7) > COS_ANCH_CONT_Q15) {
        keep_blend_anchor_q7(bs->anchor_q7, bo->emb_q7);
        if (bs->anchor_n < 9999u)
            bs->anchor_n++;
    }
}

static void take_hits(struct keep_state *s, const struct keep_hits *in, int32_t width)
{
    for (int p = 0; p < KEEP_PARTS; p++) {
        s->hits.n[p] = (uint8_t)least(in->n[p], KEEP_HITS);
        for (int i = 0; i < s->hits.n[p]; i++) {
            const struct keep_hit *q = &in->hit[p][i];

            s->hits.hit[p][i] = (struct keep_hit){ scaled(q->x, width), scaled(q->y, width), most(scaled(q->w, width), PX), most(scaled(q->h, width), PX), q->score };
        }
    }
}

static struct keep_head *new_head(struct keep_state *s, int32_t x, int32_t y, int32_t z, int32_t score)
{
    struct keep_head *h;

    if (s->heads >= KEEP_HEADS)
        return 0;
    h = &s->head[s->heads++];
    *h = (struct keep_head){ x, y, z, score, { -1, -1, -1 } };
    return h;
}

/* Head, face and torso of one person belong together. */
static void find_heads(struct keep_state *s)
{
    const struct keep_hits *q = &s->hits;
    uint32_t faces = 0, torsos = 0;
    int from;

    s->heads = 0;
    for (int i = 0; i < q->n[KEEP_HEAD]; i++) {
        const struct keep_hit *b = &q->hit[KEEP_HEAD][i];
        struct keep_head *h = b->score >= LOW ? new_head(s, b->x, b->y, most(b->w, b->h), b->score) : 0;

        if (h)
            h->part[KEEP_HEAD] = (int8_t)i;
    }
    from = s->heads;
    for (;;) {
        const struct keep_hit *b;
        struct keep_head *of = 0;
        int32_t near = 461;
        int i = -1;

        for (int k = 0; k < q->n[KEEP_FACE]; k++)
            if (!(faces >> k & 1u) && q->hit[KEEP_FACE][k].score >= LOW && (i < 0 || q->hit[KEEP_FACE][k].score > q->hit[KEEP_FACE][i].score))
                i = k;
        if (i < 0)
            break;
        faces |= 1u << i;
        b = &q->hit[KEEP_FACE][i];
        for (int k = 0; k < from; k++) {
            struct keep_head *h = &s->head[k];
            const int32_t d = ratio(distance(b->x - h->x, b->y - h->y), h->z);

            if (h->part[KEEP_FACE] < 0 && 4 * b->h < 5 * h->z && d < near) {
                near = d;
                of = h;
            }
        }
        if (of)
            of->score = most(of->score, b->score);
        else
            of = new_head(s, b->x, b->y - 12 * b->h / 100, 135 * most(b->w, b->h) / 100, b->score);
        if (of)
            of->part[KEEP_FACE] = (int8_t)i;
    }
    from = s->heads;
    for (;;) {
        int32_t near = 768;
        int at = -1, of = -1;

        for (int k = 0; k < from; k++)
            for (int i = 0; s->head[k].part[KEEP_TORSO] < 0 && i < q->n[KEEP_TORSO]; i++) {
                const struct keep_hit *b = &q->hit[KEEP_TORSO][i];
                int32_t d;

                if (torsos >> i & 1u || b->score < LOW)
                    continue;
                d = ratio(size_of(s->head[k].x - b->x), b->w) + ratio(size_of(s->head[k].y - (b->y - b->h / 2 - 2 * s->head[k].z / 5)), b->h);
                if (d < near) {
                    near = d;
                    at = i;
                    of = k;
                }
            }
        if (at < 0)
            break;
        torsos |= 1u << at;
        s->head[of].part[KEEP_TORSO] = (int8_t)at;
    }
    for (int i = 0; i < q->n[KEEP_TORSO]; i++) {                    /* a back without a head */
        const struct keep_hit *b = &q->hit[KEEP_TORSO][i];
        const int32_t z = 55 * b->w / 100;
        struct keep_head *h = torsos >> i & 1u || b->score < CLEAR ? 0 : new_head(s, b->x, b->y - b->h / 2 - 2 * z / 5, z, b->score);

        if (h)
            h->part[KEEP_TORSO] = (int8_t)i;
    }
}

static int32_t torso_apart(const int32_t of[4], const int32_t is[4])
{
    return ratio(distance(is[0] - of[0], is[1] - of[1]), most(of[2], 8 * PX)) + apart(is[2], of[2]) / 2;
}

static void remember_torso(struct keep_state *s, struct keep_track *t, const struct keep_head *h)
{
    const struct keep_hit *b = part(s, h, KEEP_TORSO);
    int32_t of[4];

    if (!b || !real(h))
        return;
    of[0] = ratio(b->x - h->x, t->z);
    of[1] = ratio(b->y - h->y, t->z);
    of[2] = ratio(b->w, t->z);
    of[3] = ratio(b->h, t->z);
    for (int i = 0; i < 4; i++)
        t->torso_of[i] = t->knows_torso ? (7 * t->torso_of[i] + 3 * of[i]) / 10 : of[i];
    t->torso_seen = t->knows_torso && torso_age(s, t) < 4 * FRAME_MS && 2 * distance(b->x - t->torso[0], b->y - t->torso[1]) < most(t->torso[2], 8 * PX) ? (uint16_t)least(t->torso_seen + 1, 9999) : 1;
    t->torso[0] = b->x;
    t->torso[1] = b->y;
    t->torso[2] = b->w;
    t->torso[3] = b->h;
    t->torso_ms = s->ms;
    t->knows_torso = 1;
}

static int32_t gate_of(const struct keep_state *s, const struct keep_track *t)
{
    const int32_t missed = most((int32_t)age(s, t) - (int32_t)(s->ms - s->before_ms), 0);
    const int32_t base = t->risk ? 819 : GATE; /* tighten spatial gate during 2-person crossing */

    return least(GATE_MOST, base + GROW * missed / FRAME_MS);
}

/* The same torso as before carries the same head. */
static void tie_to_torso(struct keep_state *s, int a)
{
    const struct keep_track *t = &s->track[a];
    int32_t first = FAR, second = FAR;
    int at = -1;

    if (!t->knows_torso || torso_age(s, t) > TORSO_NEW_MS || t->torso_seen < 3)
        return;
    for (int i = 0; i < s->hits.n[KEEP_TORSO]; i++) {
        const struct keep_hit *b = &s->hits.hit[KEEP_TORSO][i];
        const int32_t is[4] = { b->x, b->y, b->w, b->h };
        int owned = 0, d;

        for (int k = 0; k < s->heads; k++)
            owned |= s->head[k].part[KEEP_TORSO] == i;
        if (!owned)
            continue;
        d = torso_apart(t->torso, is);
        if (d < first) {
            second = first;
            first = d;
            at = i;
        } else if (d < second) {
            second = d;
        }
    }
    if (at < 0 || first > TORSO_NEAR || second < first + TORSO_APART)
        return;
    for (int i = 0; i < KEEP_TRACKS; i++) {
        const struct keep_track *o = &s->track[i];
        const struct keep_hit *b = &s->hits.hit[KEEP_TORSO][at];

        if (o != t && o->on && o->knows_torso && torso_age(s, o) <= TORSO_NEW_MS && ratio(distance(b->x - o->torso[0], b->y - o->torso[1]), most(o->torso[2], 8 * PX)) < first + TORSO_APART)
            return;
    }
    for (int k = 0; k < s->heads; k++) {
        const struct keep_head *h = &s->head[k];
        int16_t *m = &s->cost[a][k];

        if (!real(h) || h->part[KEEP_TORSO] != at)
            continue;
        if (*m >= FAR && same_size(h->z, t->z, 410, 2560) && 2 * distance(h->x - t->torso[0], h->y - t->torso[1]) < 3 * t->torso[3])
            *m = 1331;
        if (*m < FAR)
            *m = (int16_t)(*m - TORSO_TIES);
    }
}

static void costs(struct keep_state *s)
{
    int head_obs[KEEP_HEADS];

    for (int k = 0; k < s->heads; k++)
        head_obs[k] = match_body_obs_for_head(s, &s->head[k]);

    for (int a = 0; a < KEEP_TRACKS; a++) {
        const struct keep_track *t = &s->track[a];
        const struct keep_body_slot *bs = t->on ? cbody_of(s, t) : 0;
        const int32_t gate = t->on ? gate_of(s, t) : 0;
        const int missed = t->look + 1u != s->look;

        for (int k = 0; k < s->heads; k++) {
            const struct keep_head *h = &s->head[k];
            const int32_t z = most(most(t->z, h->z), 7 * PX);
            int32_t d, fee;

            s->cost[a][k] = FAR;
            if (!t->on || !real(h) || !same_size(h->z, t->z, 410, 2560))
                continue;
            d = ratio(distance(h->x - t->px, h->y - t->py), z);
            if (missed)
                d = least(d, ratio(distance(h->x - t->last_x, h->y - t->last_y), z) + 102);
            if (d >= gate)
                continue;
            fee = ratio(d, gate) * (missed ? 23 : 20) / 20 + 35 * apart(h->z, t->z) / 100 + (a == s->me || t->seen > 3 ? 0 : 256) + (h->score < SURE ? 205 : 0);

            /* e5-R10 cross_read: steer Hungarian assignment with pre-crossing anchor_q7 when !same */
            if (!t->same && bs && bs->anchor_n > 0 && head_obs[k] >= 0) {
                int32_t bv_q15 = keep_cos_q15(s->body_obs[head_obs[k]].emb_q7, bs->anchor_q7);
                int32_t w_q10 = most(256, least(ONE, ((int32_t)t->conf - 1) * 256));
                /* clamp((0.56 - bv) * 0.74, -0.23, +0.35) in ONE=1024 -> [-236 .. +358] */
                int32_t delta = ((18350 - bv_q15) * 758) / Q15_ONE;
                delta = most(-236, least(358, delta));
                fee += part_of(delta, w_q10);
                if (t->risk || t->freeze)
                    s->cross_reads++;
            }
            s->cost[a][k] = (int16_t)most(0, least(FAR - 1, fee));
        }
    }
    for (int a = 0; a < KEEP_TRACKS; a++)
        if (s->track[a].on)
            tie_to_torso(s, a);
}

/* Everybody gets at most one head, and the sum of the costs is the least there is. */
static void assign(struct keep_state *s, int8_t head_of[KEEP_TRACKS])
{
    const int n = most(KEEP_TRACKS, s->heads);
    uint32_t taken = 0;
    int clash = 0;

    for (int a = 0; a < KEEP_TRACKS; a++) {
        int at = -1;

        for (int k = 0; k < s->heads; k++)
            if (s->cost[a][k] < FAR && (at < 0 || s->cost[a][k] < s->cost[a][at]))
                at = k;
        head_of[a] = (int8_t)at;
        clash |= at >= 0 && taken >> at & 1u;
        taken |= at >= 0 ? 1u << at : 0u;
    }
    if (clash) {
        for (int i = 0; i <= n; i++)
            s->u[i] = s->v[i] = s->row[i] = 0;
        for (int i = 1; i <= n; i++) {
            int j0 = 0;

            s->row[0] = (uint8_t)i;
            for (int j = 0; j <= n; j++) {
                s->least[j] = INT32_MAX;
                s->used[j] = 0;
            }
            do {
                const int i0 = s->row[j0];
                int32_t step = INT32_MAX;
                int j1 = 0;

                s->used[j0] = 1;
                for (int j = 1; j <= n; j++) {
                    int32_t c;

                    if (s->used[j])
                        continue;
                    c = (i0 <= KEEP_TRACKS && j <= s->heads ? s->cost[i0 - 1][j - 1] : FAR) - s->u[i0] - s->v[j];
                    if (c < s->least[j]) {
                        s->least[j] = c;
                        s->way[j] = (uint8_t)j0;
                    }
                    if (s->least[j] < step) {
                        step = s->least[j];
                        j1 = j;
                    }
                }
                for (int j = 0; j <= n; j++) {
                    if (s->used[j]) {
                        s->u[s->row[j]] += step;
                        s->v[j] -= step;
                    } else {
                        s->least[j] -= step;
                    }
                }
                j0 = j1;
            } while (s->row[j0]);
            do {
                const int j1 = s->way[j0];

                s->row[j0] = s->row[j1];
                j0 = j1;
            } while (j0);
        }
        for (int a = 0; a < KEEP_TRACKS; a++)
            head_of[a] = -1;
        for (int j = 1; j <= s->heads; j++)
            if (s->row[j] && s->row[j] <= KEEP_TRACKS)
                head_of[s->row[j] - 1] = (int8_t)(j - 1);
    }
    for (int a = 0; a < KEEP_TRACKS; a++)
        if (head_of[a] >= 0 && s->cost[a][head_of[a]] >= PAIRS)
            head_of[a] = -1;
}

static int32_t torso_misses(const struct keep_track *t, const struct keep_hit *b)
{
    return ratio(distance(b->x - t->px - part_of(t->torso_of[0], t->z), b->y - t->py - part_of(t->torso_of[1], t->z)), most(b->w, 8 * PX));
}

/* A torso alone carries the head along. */
static void carry_by_torso(struct keep_state *s, int8_t head_of[KEEP_TRACKS], uint32_t *taken)
{
    for (;;) {
        int32_t near = 410;
        int at = -1, of = -1;

        for (int a = 0; a < KEEP_TRACKS; a++) {
            const struct keep_track *t = &s->track[a];

            if (!t->on || head_of[a] >= 0 || !t->knows_torso || age(s, t) > TORSO_CARRIES_MS || t->same)
                continue;
            for (int k = 0; k < s->heads; k++) {
                const struct keep_hit *b = part(s, &s->head[k], KEEP_TORSO);
                int32_t d;
                int other = 0;

                if (*taken >> k & 1u || !b || real(&s->head[k]))
                    continue;
                d = torso_misses(t, b);
                if (d >= near || !same_size(b->w, part_of(t->torso_of[2], t->z), 614, 1741))
                    continue;
                for (int i = 0; i < KEEP_TRACKS && !other; i++) {
                    const struct keep_track *o = &s->track[i];

                    other = i != a && o->on && o->knows_torso && o->look + 1u == s->look && torso_misses(o, b) < d;
                }
                if (!other) {
                    near = d;
                    at = k;
                    of = a;
                }
            }
        }
        if (at < 0)
            return;
        head_of[of] = (int8_t)at;
        *taken |= 1u << at;
        s->head[at].z = s->track[of].z;
        s->head[at].x = part(s, &s->head[at], KEEP_TORSO)->x - part_of(s->track[of].torso_of[0], s->track[of].z);
        s->head[at].y = part(s, &s->head[at], KEEP_TORSO)->y - part_of(s->track[of].torso_of[1], s->track[of].z);
    }
}

static int32_t steer(int32_t v, int32_t moved, int32_t looks, int32_t limit, int32_t k)
{
    return v + part_of(most(-limit, least(limit, moved / looks)) - v, k);
}

static void move(struct keep_state *s, int a, int at)
{
    struct keep_track *t = &s->track[a];
    const struct keep_head *h = &s->head[at];
    const int32_t looks = most((int32_t)(s->look - t->look), 1), limit = part_of(t->z, SPEED_MOST);
    const int is = real(h);
    const int32_t k = is ? looks == 1 ? 512 : 256 : 154;
    const int32_t d_pred = rel_dist(h->x, h->y, h->z, t->px, t->py, t->z);
    const int crowded = head_is_crowded(s, at);
    const int risk = t->risk || crowded || t->same;
    const int jump = d_pred > 799 /* 0.78 * ONE */ || looks > 4;

    t->vx = steer(t->vx, h->x - t->x, looks, limit, k);
    t->vy = steer(t->vy, h->y - t->y, looks, limit, k);
    if (t->weak && is && looks == 1) {
        t->vx /= 2;
        t->vy /= 2;
    }
    if (risk)
        t->freeze = 3;
    else if (t->freeze > 0)
        t->freeze--;
    if (jump) {
        t->conf = 0;
    } else if (is && h->score >= 570 && d_pred < 717 /* 0.70 * ONE */) {
        t->conf = (uint8_t)least((int32_t)t->conf + 1, 9);
    } else if (t->conf > 0) {
        t->conf--;
    }
    t->certain = (uint8_t)(is && t->conf >= 2 && !jump && !risk && !t->freeze && h->score >= CERT_SCORE);
    t->weak = (uint8_t)!is;
    t->x = t->last_x = h->x;
    t->y = t->last_y = h->y;
    t->look = s->look;
    t->ms = s->ms;
    t->seen = (uint16_t)least(t->seen + 1, 9999);
    t->head = (int8_t)at;
    if (is) {
        t->z += 2 * (h->z - t->z) / 5;
        if (t->anchor_z <= 0)
            t->anchor_z = t->z;
        remember_torso(s, t, h);
    }
    update_track_body_memory(s, a, at, d_pred > 870 || looks > 3);
}

static int is_new(const struct keep_state *s, const struct keep_head *h)
{
    if (h->score < SURE)
        return 0;
    for (int a = 0; a < KEEP_TRACKS; a++) {
        const struct keep_track *t = &s->track[a];
        const int32_t d = distance(h->x - t->x, h->y - t->y);

        if (t->on && ((now(s, t) && 5 * d <= 3 * least(t->z, h->z)) || (!real(h) && 2 * d <= 3 * most(t->z, h->z))))
            return 0;
    }
    return 1;
}

static void add(struct keep_state *s, int at)
{
    const struct keep_head *h = &s->head[at];
    int pick = -1;

    for (int a = 0; a < KEEP_TRACKS; a++) {                         /* a free place, or the one seen longest ago */
        struct keep_track *o = &s->track[a];

        if (!o->on) {
            pick = a;
            break;
        }
        if (a != s->me && !now(s, o) && (pick < 0 || age(s, o) > age(s, &s->track[pick])))
            pick = a;
    }
    if (pick < 0)
        return;
    struct keep_track *t = &s->track[pick];
    release_body_slot(s, t);
    *t = (struct keep_track){
        .x = h->x, .y = h->y, .z = h->z, .last_x = h->x, .last_y = h->y, .anchor_z = h->z,
        .number = ++s->numbers, .look = s->look, .ms = s->ms, .born_ms = s->ms,
        .seen = 1, .on = 1, .head = (int8_t)at, .body_slot = -1
    };
    remember_torso(s, t, h);
    /* Capture initial clean BODYNP sample on newly spawned track if protagonist is occluded */
    if (s->me >= 0 && age(s, &s->track[s->me]) >= 3u * FRAME_MS)
        update_track_body_memory(s, pick, at, 0);
}

static int still_here(const struct keep_state *s, const struct keep_track *t, int me)
{
    const uint32_t gone = age(s, t);

    if (me)
        return gone <= KEPT_MS;
    return gone <= OTHERS_MS && gone <= 3u * FRAME_MS * t->seen && t->x > -20 * PX && t->x < 404 * PX && t->y > -20 * PX && t->y < 236 * PX;
}

/* He sits on the torso that the chosen person had a moment ago. */
static int on_my_torso(const struct keep_state *s, const struct keep_track *me, const struct keep_track *t, int bare)
{
    const uint32_t gone = torso_age(s, me);
    const int soon = !bare && gone <= TORSO_NEW_MS, late = (int32_t)(t->born_ms - me->torso_ms) >= 0 && gone >= TORSO_GONE_MS && gone <= TORSO_GONE_MOST_MS;
    int32_t d;

    if (!me->knows_torso || me->torso_seen < 3 || !t->knows_torso || t->torso_ms != s->ms || !(soon || late) || me->same)
        return 0;
    if (t->torso_seen > (gone > TORSO_NEW_MS ? SITS_LATE : SITS) || (bare && (int32_t)(t->born_ms - me->torso_ms) < 0))
        return 0;
    d = torso_apart(me->torso, t->torso);
    if (d >= TORSO_NEAR || !same_size(t->z, me->z, 410, 2560))
        return 0;
    for (int a = 0; a < KEEP_TRACKS; a++) {
        const struct keep_track *o = &s->track[a];

        if (o->on && o != t && o != me && o->knows_torso && torso_age(s, o) <= TORSO_NEW_MS && torso_apart(me->torso, o->torso) < d + TORSO_APART)
            return 0;
    }
    return 1;
}

/* Evaluate e5-R10 clothing evidence of candidate track `cand_idx` against protagonist `me`:
 * returns number of positive clean votes (0..2), sets *out_veto = 1 on negative clothing mismatch,
 * and *out_long_pos = 1 on >=0.74 (+0.08 peer margin) single-sample verification. */
static int eval_body_evidence(const struct keep_state *s, int cand_idx, int *out_veto, int *out_long_pos)
{
    *out_veto = 0;
    *out_long_pos = 0;
    if (s->me < 0 || cand_idx == s->me)
        return 0;
    const struct keep_track *me = &s->track[s->me];
    const struct keep_track *t  = &s->track[cand_idx];
    const struct keep_body_slot *me_bs = cbody_of(s, me);
    const struct keep_body_slot *t_bs  = cbody_of(s, t);
    if (!me_bs || me_bs->anchor_n == 0 || !t_bs || t_bs->live_n == 0)
        return 0;

    int votes = 0;
    for (int k = (int)t_bs->live_n - 1; k >= 0; k--) {
        if ((uint32_t)(s->ms - t_bs->live_ms[k]) > BODY_FRESH_MS)
            break;
        const int8_t *v = t_bs->live_q7[k];
        int32_t b_sim = keep_cos_q15(v, me_bs->anchor_q7);
        int32_t peer_max = -Q15_ONE;
        for (int z = 0; z < KEEP_TRACKS; z++) {
            if (z == s->me || !s->track[z].on || age(s, &s->track[z]) > 4u * FRAME_MS)
                continue;
            if (!(s->track[z].beside >= COEXIST_TICKS || z != cand_idx))
                continue;
            const struct keep_body_slot *z_bs = cbody_of(s, &s->track[z]);
            if (z_bs && z_bs->anchor_n > 0) {
                int32_t ps = keep_cos_q15(v, z_bs->anchor_q7);
                if (ps > peer_max)
                    peer_max = ps;
            }
        }
        if (k == (int)t_bs->live_n - 1 && !me->same &&
            b_sim > COS_LONG_POS_Q15 && b_sim >= peer_max + COS_LONG_MARG_Q15) {
            *out_long_pos = 1;
        }
        if (b_sim < COS_VETO_LOW_Q15 || peer_max > b_sim + COS_VETO_PEER_Q15)
            *out_veto = 1;
        if (b_sim <= COS_SWAP_VOTE_Q15 || b_sim < peer_max + COS_SWAP_MARG_Q15)
            break;
        votes++;
    }
    if (me->same)
        votes = 0;
    return votes;
}

/* The chosen person is missing and somebody else turned up where he should be (e5-R10 resolve + find_again). */
static void find_again(struct keep_state *s)
{
    struct keep_track *me, *to = 0;
    int32_t best = 4 * ONE;
    int best_is_swap = 0;
    int bare;

    if (s->me < 0)
        return;
    me = &s->track[s->me];
    bare = now(s, me);                                              /* seen, but without his torso and without a face: may be a ball */
    if (bare && (s->head[me->head].part[KEEP_TORSO] >= 0 || s->head[me->head].part[KEEP_FACE] >= 0 || (me->knows_torso && me->torso_ms == s->ms)))
        return;

    /* Check if another track has competing positive clothing support (blocks ambiguous reclaim) */
    int support_cnt = 0, support_idx = -1;
    for (int a = 0; a < KEEP_TRACKS; a++) {
        if (a == s->me || !s->track[a].on || age(s, &s->track[a]) > 3u * FRAME_MS)
            continue;
        int veto = 0, lpos = 0;
        int votes = eval_body_evidence(s, a, &veto, &lpos);
        if (votes > 0 && !veto) {
            support_cnt++;
            support_idx = a;
        }
    }

    const struct keep_body_slot *me_bs = cbody_of(s, me);
    const int me_stable_body = me_bs && !me->same && me_bs->anchor_n >= 2;

    for (int a = 0; a < KEEP_TRACKS; a++) {
        struct keep_track *t = &s->track[a];
        int32_t d, q, scale_ap;
        int is_peer, clean, veto = 0, long_pos = 0, votes = 0;

        if (!t->on || t == me || !now(s, t))
            continue;
        is_peer = (t->beside >= COEXIST_TICKS);
        clean = t->head >= 0 && !head_is_crowded(s, t->head) && s->head[t->head].score >= 510;
        scale_ap = apart(t->z, me->anchor_z > 0 ? me->anchor_z : me->z);
        votes = eval_body_evidence(s, a, &veto, &long_pos);

        /* 1. e5-R10 2-vote BODYNP swap_body / fragment body reclaim (can reclaim across coexisted peer!) */
        if (!bare && clean && !veto && !(support_cnt > 0 && support_idx != a) &&
            !me->same && scale_ap < 348 /* 0.34 * ONE */) {
            if ((is_peer && age(s, me) >= 3u * FRAME_MS && votes >= 2) ||
                (!is_peer && votes >= 1 && t->seen >= 2)) {
                int32_t prio = -2 * ONE + scale_ap;
                if (prio < best) {
                    best = prio;
                    to = t;
                    best_is_swap = 1;
                }
                continue;
            }
        }
        if (veto)
            continue;

        /* 2. Torso continuity bridge on non-peer fragments */
        if (!is_peer && on_my_torso(s, me, t, bare)) {
            if (best > -ONE || (best == -ONE && to && t->number < to->number)) {
                best = -ONE;
                to = t;
                best_is_swap = 0;
            }
            continue;
        }
        if (bare || is_peer || me->same || !same_size(t->z, me->z, 410, 2560))
            continue;

        /* 3. e5-R10 strict long-occlusion gate (> 600 ms): require verified long_body or block seen > 14 cold jump */
        if (age(s, me) > LONG_OCCL_MS) {
            if (clean && long_pos && scale_ap < 348 && t->seen >= 3) {
                int32_t prio = -512 + scale_ap;
                if (prio < best) {
                    best = prio;
                    to = t;
                    best_is_swap = 1;
                }
            } else if (!me_stable_body && me->seen > LATE_COLD_SEEN) {
                s->late_cold_blocks++;
            }
            continue;
        }

        d = ratio(ratio(least(distance(t->x - me->x, t->y - me->y), distance(t->x - me->last_x, t->y - me->last_y)), most(most(me->z, t->z), 7 * PX)), least(GATE_MOST, GATE + GROW * (int32_t)age(s, me) / FRAME_MS));
        q = d + 35 * apart(t->z, me->z) / 100;
        if (d < PAIRS && q < best) {
            best = q;
            to = t;
            best_is_swap = 0;
        }
    }
    if (!to)
        return;
    if (best_is_swap)
        s->swap_reclaims++;
    me->x = me->last_x = to->x;
    me->y = me->last_y = to->y;
    me->z = to->z;
    me->vx = to->vx;
    me->vy = to->vy;
    me->look = to->look;
    me->ms = to->ms;
    me->head = to->head;
    me->conf = 0;
    me->certain = 0;
    me->freeze = 4;
    me->seen = (uint16_t)least(me->seen + 1, 9999);
    if (to->knows_torso)
        for (int i = 0; i < 4; i++)
            me->torso_of[i] = to->torso_of[i];
    release_body_slot(s, to);
    to->on = 0;
}

uint32_t z8_keep_look(struct keep_state *s, const struct keep_hits *hits, int32_t width, uint32_t ms, int8_t at[KEEP_PARTS])
{
    int8_t head_of[KEEP_TRACKS];
    uint32_t taken = 0, mine = 0;

    if (width <= 0)
        return 0;
    s->before_ms = s->running ? s->ms : ms - FRAME_MS;
    s->ms = ms;
    s->running = 1;
    s->look++;
    s->tries++;
    take_hits(s, hits, width);
    find_heads(s);
    for (int a = 0; a < KEEP_TRACKS; a++) {
        if (!s->track[a].on)
            continue;
        s->track[a].px = s->track[a].x + s->track[a].vx;
        s->track[a].py = s->track[a].y + s->track[a].vy;
    }
    refresh_risk_and_same(s);
    costs(s);
    assign(s, head_of);
    for (int a = 0; a < KEEP_TRACKS; a++)
        taken |= head_of[a] >= 0 ? 1u << head_of[a] : 0u;
    carry_by_torso(s, head_of, &taken);
    for (int a = 0; a < KEEP_TRACKS; a++) {
        struct keep_track *t = &s->track[a];

        if (!t->on)
            continue;
        if (head_of[a] >= 0) {
            move(s, a, head_of[a]);
        } else {
            t->x = t->px;
            t->y = t->py;
            t->vx = part_of(t->vx, SPEED_FADES);
            t->vy = part_of(t->vy, SPEED_FADES);
            t->head = -1;
            t->certain = 0;
            t->conf = (uint8_t)most(0, (int32_t)t->conf - 2);
        }
    }
    for (int k = 0; k < s->heads; k++)
        if (!(taken >> k & 1u) && is_new(s, &s->head[k]))
            add(s, k);
    for (int a = 0; a < KEEP_TRACKS; a++)
        if (s->track[a].on && !still_here(s, &s->track[a], a == s->me)) {
            release_body_slot(s, &s->track[a]);
            s->track[a].on = 0;
        }
    if (s->me >= 0 && !s->track[s->me].on)
        s->me = -1;
    if (s->me >= 0 && now(s, &s->track[s->me]) && s->head[s->track[s->me].head].score >= 400) {
        const struct keep_track *me = &s->track[s->me];
        const int me_ok = me->certain || (me->conf >= 2 && !me->risk);

        for (int a = 0; a < KEEP_TRACKS; a++) {                     /* seen independently beside him: coexisted peer */
            struct keep_track *t = &s->track[a];

            if (a == s->me || !t->on || !now(s, t) || !real(&s->head[t->head]))
                continue;
            if (me_ok && rel_dist(t->x, t->y, t->z, me->x, me->y, me->z) > 1382 /* 1.35 * ONE */) {
                t->beside = (uint8_t)least(t->beside + 1, 200);
            } else if (10 * distance(t->x - me->x, t->y - me->y) > 9 * least(t->z, me->z)) {
                t->beside = (uint8_t)least(t->beside + 1, 200);
            }
        }
    }
    if (s->me < 0 && s->starts && s->tries < TRIES) {
        int32_t near = 1229;

        for (int a = 0; a < KEEP_TRACKS; a++) {
            const struct keep_track *t = &s->track[a];
            const int32_t d = t->on && now(s, t) && real(&s->head[t->head]) ? ratio(distance(t->x - s->first_x, t->y - s->first_y), s->first_z) : FAR;

            if (d < near) {
                near = d;
                s->me = (int8_t)a;
                s->starts = 0;
            }
        }
    }
    find_again(s);
    for (int p = 0; p < KEEP_PARTS; p++) {
        at[p] = s->me >= 0 && now(s, &s->track[s->me]) ? s->head[s->track[s->me].head].part[p] : -1;
        mine |= at[p] >= 0 ? 1u << p : 0u;
    }
    return mine;
}

int32_t z8_keep_choose(struct keep_state *s, const struct keep_group *groups, uint32_t n, int32_t gid, int32_t width)
{
    const struct keep_group *mine = 0;
    const struct keep_track *me = s->me >= 0 ? &s->track[s->me] : 0;
    int32_t best = FAR, to = KEEP_NO_OPINION;

    if (width <= 0)
        return KEEP_NO_OPINION;
    if (me && !now(s, me)) {
        find_again(s);
        me = s->me >= 0 ? &s->track[s->me] : 0;
    }
    for (uint32_t i = 0; i < n; i++)
        if (groups[i].gid == gid)
            mine = &groups[i];
    if (!me) {                                                      /* nobody yet: the one that the camera has */
        for (int k = 0; mine && k < KEEP_PARTS; k++) {
            static const uint8_t ORDER[KEEP_PARTS] = { KEEP_HEAD, KEEP_FACE, KEEP_TORSO };
            const struct keep_hit *b = &mine->part[ORDER[k]];

            if (!b->w)
                continue;
            for (int a = 0; a < KEEP_TRACKS; a++) {
                const struct keep_track *t = &s->track[a];
                const int32_t d = t->on && now(s, t) ? ratio(distance(t->x - scaled(b->x, width), t->y - scaled(b->y, width)), t->z) : FAR;

                if (d < 922 && d < best) {
                    best = d;
                    s->me = (int8_t)a;
                }
            }
            break;
        }
        return KEEP_NO_OPINION;
    }
    if (now(s, me)) {
        for (uint32_t i = 0; i < n; i++)
            for (int p = 0; p < KEEP_PARTS; p++) {
                const struct keep_hit *b = &groups[i].part[p], *q = part(s, &s->head[me->head], (enum keep_part)p);
                int32_t d;

                if (!groups[i].live[p] || !q)
                    continue;
                d = ratio(distance(scaled(b->x, width) - q->x, scaled(b->y, width) - q->y), most(q->h, 6 * PX));
                if (d >= 614)
                    continue;
                d += (p == KEEP_TORSO ? 614 : 0) - (groups[i].gid == gid ? 154 : 0);
                if (d < best) {
                    best = d;
                    to = groups[i].gid;
                }
            }
        if (to >= 0) {
            s->unseen = 0;
            return to;
        }
    }
    if (!mine || ++s->unseen > GIVE_UP)
        return KEEP_NO_OPINION;
    for (int k = 0; k < 2; k++) {                                   /* he is hidden: do not stay on somebody else */
        const int p = k ? KEEP_HEAD : KEEP_FACE;
        const struct keep_hit *b = &mine->part[p];

        if (!mine->live[p])
            continue;
        for (int a = 0; a < KEEP_TRACKS; a++) {
            const struct keep_track *t = &s->track[a];

            if (t->on && t != me && now(s, t) && 5 * distance(t->x - scaled(b->x, width), t->y - scaled(b->y, width)) < 3 * t->z)
                return KEEP_NOBODY;
        }
        break;
    }
    return KEEP_NO_OPINION;
}
