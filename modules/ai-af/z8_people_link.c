/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_people_link.h"

enum { FRAME_OF = 0x28, FRAME_W = 0x36, HITS_AT = 0x48, SLOT = 0x148, NUMBER = 0x140, HIT = 0x20, SCORE = 0x14, NAME = 0x1C,
       AF_ON = 0xFC, RESULT = 0x2D0, OF_HITS = 0x310, LIFTED = 700, PAUSE_MS = 1000, SEEN = 2, REFUSED_MOST = 24 };
static const uint8_t NAME_OF[KEEP_PARTS] = { 1, 0, 2 };             /* the slots are face, torso, head */

#if defined(Z8_SUBJ_POLICY_HOST_TEST) || defined(Z8_FACEPRIO_HOST_TEST)
struct z8_people_keep z8_people_host_keep;
uint32_t z8_people_host_ms;
static const z8_p0_body_mbox_t *g_people_host_body_mbox;
void z8_people_set_host_body_mbox(const void *mb) { g_people_host_body_mbox = (const z8_p0_body_mbox_t *)mb; }
static inline struct z8_people_keep *memory(void) { return &z8_people_host_keep; }
static inline const volatile z8_p0_body_mbox_t *body_mbox(void) { return (const volatile z8_p0_body_mbox_t *)g_people_host_body_mbox; }
static inline uint32_t clock_ms(void) { return z8_people_host_ms; }
static inline int in_dram(uintptr_t at) { return at != 0; }
#else
static inline struct z8_people_keep *memory(void) { return (struct z8_people_keep *)(uintptr_t)Z8_PEOPLE_KEEP_VA; }
static inline const volatile z8_p0_body_mbox_t *body_mbox(void) { return (const volatile z8_p0_body_mbox_t *)(uintptr_t)Z8_P0_BODY_MBOX_VA; }
static inline uint32_t clock_ms(void)
{
    uint64_t c, f;

    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(c));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return (uint32_t)(c / ((f ? f : 24000000u) / 1000u));
}
static inline int in_dram(uintptr_t at) { return (at >= 0xA00000000u && at < 0xA80000000u) || (at >= 0xE00000000u && at < 0xE80000000u); }
#endif

static inline volatile int32_t *word(uintptr_t at) { return (volatile int32_t *)at; }
static inline uintptr_t address(uintptr_t at) { return (uintptr_t)*(const volatile uint64_t *)at; }

static void clear(struct z8_people_keep *m)
{
    z8_keep_forget(&m->s);
    m->result = m->answered = 0;
    m->said = KEEP_NO_OPINION;
    m->has = -1;
    m->refused = 0;
    m->last_body_seq = 0;
    m->magic = Z8_PEOPLE_KEEP_MAGIC;
}

void z8_people_forget(void)
{
    struct z8_people_keep *m = memory();

    if (m->magic != Z8_PEOPLE_KEEP_MAGIC || m->s.running)
        clear(m);
}

void z8_people_hits(uintptr_t in)
{
    struct z8_people_keep *m = memory();
    const uintptr_t frame = address(in + FRAME_OF), hits = address(in + HITS_AT);
    const uint32_t result = (uint32_t)*word(in + RESULT), ms = clock_ms();
    int8_t at[KEEP_PARTS];
    uint32_t mine;
    int32_t width;

    if (!*(const volatile uint8_t *)(in + AF_ON) || !in_dram(frame) || !in_dram(hits)) {
        z8_people_forget();
        return;
    }
    width = *(const volatile int16_t *)(frame + FRAME_W);
    if (width <= 0 || address(in + OF_HITS) != hits)
        return;
    if (m->magic != Z8_PEOPLE_KEEP_MAGIC || (m->s.running && (m->width != width || ms - m->s.ms > PAUSE_MS)))
        clear(m);
    if (m->s.running && result && result == m->result)
        return;
    m->result = result;
    m->width = width;
    for (int p = 0; p < KEEP_PARTS; p++) {
        const uintptr_t s = hits + (uintptr_t)p * SLOT;
        const int32_t n = *word(s + NUMBER);

        m->hits.n[p] = 0;
        for (int i = 0; i < n && i < KEEP_HITS; i++) {
            const volatile int32_t *q = word(s + (uintptr_t)i * HIT);

            /* a box of another kind keeps its place, so that the index stays the one of the camera */
            m->hits.hit[p][i] = q[NAME / 4] == NAME_OF[p] ? (struct keep_hit){ q[0], q[1], q[2], q[3], q[SCORE / 4] } : (struct keep_hit){ 0, 0, 0, 0, 0 };
            m->hits.n[p]++;
        }
    }
    mine = z8_keep_look(&m->s, &m->hits, width, ms, at);
    for (int p = 0; p < KEEP_PARTS; p++) {
        volatile int32_t *score;

        if (!(mine >> p & 1u))
            continue;
        score = word(hits + (uintptr_t)p * SLOT + (uintptr_t)at[p] * HIT + SCORE);
        if (*score < LIFTED)
            *score = LIFTED;
    }
}

static uint32_t groups_of(struct z8_people_keep *m, const z8_subject_db_t *db)
{
    uint32_t n = 0;

    for (int i = 0; i < KEEP_GROUPS; i++) {
        const z8_subject_group_t *g = &db->groups[i];
        struct keep_group *to = &m->group[n];

        if (g->state != Z8_SUBJ_STATE_ACTIVE || g->group_id < 0)
            continue;
        to->gid = g->group_id;
        for (int p = 0; p < KEEP_PARTS; p++) {
            const int slot = g->part_slot[p];
            const z8_subject_part_t *q = slot >= 0 && slot < (int)Z8_MAX_PARTS_PER_CAT ? &db->banks[p].parts[slot] : 0;

            to->live[p] = q && q->detect_state == SEEN;
            to->part[p] = q ? (struct keep_hit){ q->det_cx, q->det_cy, q->det_w, q->det_h, q->det_conf } : (struct keep_hit){ 0, 0, 0, 0, 0 };
        }
        n++;
    }
    return n;
}

/* Lock-free bounded Seqlock reader for live CPU2 BODYNP mailbox ('P0BD' @ 0x0A11722900):
 * ZERO LL/SC, max 2 attempts, feeds session-only 64-D Q7 embeddings into z8_keep_feed_body(). */
static void ingest_p0_body_mbox(struct z8_people_keep *m, uint32_t n_groups)
{
    const volatile z8_p0_body_mbox_t *mb = body_mbox();
    if (!mb || m->width <= 0)
        return;
    if (__atomic_load_n(&mb->cfg.magic, __ATOMIC_ACQUIRE) != Z8_P0_BODY_MBOX_MAGIC)
        return;

    for (uint32_t attempt = 0u; attempt < 2u; ++attempt) {
        uint32_t s1 = __atomic_load_n(&mb->resp_hdr.resp_seq, __ATOMIC_ACQUIRE);
        if (s1 == 0u || (s1 & 1u) != 0u || s1 == m->last_body_seq)
            return;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        uint32_t resp_fid = mb->resp_hdr.frame_id;
        uint8_t cnt = mb->resp_hdr.cand_count;
        uint8_t st  = mb->resp_hdr.model_state;
        int16_t gids[Z8_P0_BODY_MBOX_MAX_CANDS];
        int8_t  embs[Z8_P0_BODY_MBOX_MAX_CANDS][Z8_BODYNP_EMB_DIM];
        if (cnt > Z8_P0_BODY_MBOX_MAX_CANDS)
            cnt = Z8_P0_BODY_MBOX_MAX_CANDS;
        for (uint32_t c = 0u; c < cnt; ++c) {
            gids[c] = mb->resp_hdr.cand_gid[c];
            for (uint32_t d = 0u; d < Z8_BODYNP_EMB_DIM; ++d)
                embs[c][d] = mb->resp_vec.cand_emb_q7[c][d];
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        uint32_t s2 = __atomic_load_n(&mb->resp_hdr.resp_seq, __ATOMIC_ACQUIRE);
        if (s1 != s2)
            continue;
        m->last_body_seq = s1;
        if (st != Z8_BODY_MODEL_STATE_READY || cnt == 0u)
            return;
        if (m->result != 0u && resp_fid != 0u && (uint32_t)(m->result - resp_fid) > 8u)
            return;
        for (uint32_t c = 0u; c < cnt; ++c) {
            if (gids[c] < 0)
                continue;
            for (uint32_t gi = 0u; gi < n_groups; ++gi) {
                const struct keep_group *kg = &m->group[gi];
                if (kg->gid != (int32_t)gids[c])
                    continue;
                static const uint8_t P_ORD[KEEP_PARTS] = { KEEP_TORSO, KEEP_HEAD, KEEP_FACE };
                for (int pk = 0; pk < KEEP_PARTS; ++pk) {
                    const struct keep_hit *bh = &kg->part[P_ORD[pk]];
                    if (bh->w > 0 && bh->h > 0) {
                        z8_keep_feed_body(&m->s, bh->x, bh->y, bh->w, bh->h,
                                          embs[c], m->width, m->s.ms);
                        break;
                    }
                }
                break;
            }
        }
        return;
    }
}

int32_t z8_people_number(const z8_subject_db_t *db)
{
    struct z8_people_keep *m = memory();

    if (m->magic != Z8_PEOPLE_KEEP_MAGIC || !m->s.running || !db)
        return KEEP_NO_OPINION;
    if (m->s.me < 0)
        return m->said = KEEP_NO_OPINION;
    if (m->answered != m->s.look) {
        uint32_t ng = groups_of(m, db);
        ingest_p0_body_mbox(m, ng);
        m->answered = m->s.look;
        m->said = z8_keep_choose(&m->s, m->group, ng, m->has, m->width);
    }
    return m->said;
}

int z8_people_decided(const z8_subject_db_t *db, int32_t gid, int offered, int known)
{
    struct z8_people_keep *m = memory();

    if (m->magic != Z8_PEOPLE_KEEP_MAGIC || !m->s.running || !db || gid < 0)
        return 1;
    if (known && m->s.me >= 0 && m->said != gid) {
        clear(m);
        return 1;
    }
    if (m->said >= 0 && m->said != gid) {
        if (offered || ++m->refused > REFUSED_MOST)
            clear(m);
        return 1;
    }
    m->refused = 0;
    if (m->s.me >= 0 && m->has == gid)
        return 1;
    m->has = gid;                           /* nobody is held yet, or his number has ended */
    uint32_t ng = groups_of(m, db);
    ingest_p0_body_mbox(m, ng);
    m->said = z8_keep_choose(&m->s, m->group, ng, gid, m->width);
    return m->said != KEEP_NOBODY;
}
