/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_focus_subject.h"

static const z8_subject_group_t *primary(const z8_subject_db_t *db,
                                         const ZfSubjectSelection *s) {
    const z8_subject_group_t *found = NULL;
    unsigned count = 0;
    /* group_count counts live entries, not a prefix of the slot array. */
    for (unsigned i = 0; i < Z8_MAX_GROUPS; ++i) {
        const z8_subject_group_t *g = &db->groups[i];
        if (g->state != Z8_SUBJ_STATE_ACTIVE) continue;
        ++count;
        if (g->selection_rank != Z8_RANK_PRIMARY) {
            if (g->group_id == s->group_id) return NULL;
            continue;
        }
        if (found || g->all_parts_expired || g->group_id != s->group_id ||
            g->generation_id != s->generation_id ||
            g->selected_part_cat != s->selected_part_cat) return NULL;
        found = g;
    }
    return count == db->group_count ? found : NULL;
}

static int fresh(const z8_subject_part_t *p, uint32_t mode, uint32_t frame) {
    if (mode == Z8_COORD_SRC_DETECTED)
        return p->det_valid == 1 && p->det_frame_id == frame;
    if (mode == Z8_COORD_SRC_TRACKED)
        return p->trk_updated == 1 && p->trk_status == 1 && p->trk_converged == 1 &&
               !p->trk_fallback_flag && p->trk_frame_id == frame;
    return 0;
}

static const z8_subject_part_t *part(const z8_subject_db_t *db,
                                      const z8_subject_group_t *g, int cat,
                                      const ZfSubjectSelection *s, ZpRect *box) {
    if ((unsigned)cat >= Z8_NUM_CATEGORIES) return NULL;
    int slot = g->part_slot[cat];
    const z8_subject_cat_bank_t *bank = &db->banks[cat];
    if ((unsigned)slot >= Z8_MAX_PARTS_PER_CAT || !bank->active_count ||
        bank->active_count > Z8_MAX_PARTS_PER_CAT) return NULL;
    const z8_subject_part_t *p = &bank->parts[slot];
    uint32_t frame = s->frame_id;
    if (p->state != Z8_SUBJ_STATE_ACTIVE || p->group_id != g->group_id ||
        p->category_id != cat || p->expired_flag || p->stale_flag ||
        p->occluded_020 || p->occluded_flag || p->klt_drift_030 ||
        p->pos_frame_id != frame || p->size_frame_id != frame ||
        !fresh(p, p->pos_src_mode, frame) || !fresh(p, p->size_src_mode, frame))
        return NULL;
    z8_rect16_t r = z8_part_get_rect(p);
    if (r.x < 0 || r.x >= s->source_width || r.y < 0 || r.y >= s->source_height ||
        r.w <= 0 || r.w > s->source_width || r.h <= 0 || r.h > s->source_height)
        return NULL;
    *box = (ZpRect){(int16_t)(r.x - r.w/2), (int16_t)(r.y - r.h/2), r.w, r.h};
    return p;
}

int zf_subject_primary(const z8_subject_db_t *db, const ZfSubjectSelection *s,
                       ZfTarget *out) {
    if (!out) return 0;
    *out = (ZfTarget){0};
    if (!db || !s || s->valid != 1 || s->state > ZF_LOCKED ||
        s->group_id < 0 || s->generation_id < 0 || db->frame_id != s->frame_id ||
        !s->source_width || !s->source_height ||
        s->source_width > INT16_MAX || s->source_height > INT16_MAX) return 0;

    const z8_subject_group_t *g = primary(db, s);
    if (!g) return 0;
    /* Group zero is valid. The overlay reserves zero for "no selection". */
    ZfTarget t = {.id=(uint32_t)g->group_id + 1u, .state=s->state, .species=ZF_HUMAN};
    int cat = g->selected_part_cat;
    int outer = cat;
    switch (cat) {
    case Z8_CAT_FACE_IND: case Z8_CAT_HEAD_IND: case Z8_CAT_BODY_IND: break;
    case Z8_CAT_LEYE_IND: case Z8_CAT_REYE_IND: outer = Z8_CAT_FACE_IND; break;
    case Z8_CAT_ANIMAL_HEAD: case Z8_CAT_ANIMAL_ENTIRE: t.species = ZF_ANIMAL; break;
    case Z8_CAT_ANIMAL_LEYE: case Z8_CAT_ANIMAL_REYE:
        outer = Z8_CAT_ANIMAL_HEAD;
        t.species = ZF_ANIMAL;
        break;
    default: return 0;
    }
    ZpRect *box = outer == Z8_CAT_FACE_IND ? &t.face :
                  outer == Z8_CAT_HEAD_IND || outer == Z8_CAT_ANIMAL_HEAD ? &t.head : &t.body;
    const z8_subject_part_t *parent = part(db, g, outer, s, box);
    if (!parent) return 0;
    if (t.species == ZF_ANIMAL && (parent->sub_species_id < 1 || parent->sub_species_id > 3))
        return 0;
    if (outer != cat) {
        int left = cat == Z8_CAT_LEYE_IND || cat == Z8_CAT_ANIMAL_LEYE;
        int slot = left ? parent->child_slot_a : parent->child_slot_b;
        if (slot != g->part_slot[cat]) return 0;
        const z8_subject_part_t *eye = part(db, g, cat, s, &t.eye);
        if (!eye || (t.species == ZF_ANIMAL && eye->sub_species_id != parent->sub_species_id))
            return 0;
        int x = t.eye.x + t.eye.w/2, y = t.eye.y + t.eye.h/2;
        if (x < box->x || x >= box->x + box->w || y < box->y || y >= box->y + box->h)
            return 0;
        t.eye_id = t.id;
        t.eye_frame = s->frame_id;
    }
    *out = t;
    return 1;
}
