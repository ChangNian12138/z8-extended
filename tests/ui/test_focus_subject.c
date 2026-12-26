/* SPDX-License-Identifier: GPL-3.0-only */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "z8_crosshair.h"
#include "ui/z8_focus_subject.h"
#include "ui/z8_focus_timeline.h"

static z8_subject_db_t db, before;
static ZfSubjectSelection s;
static z8_subject_group_t *g;
static z8_subject_part_t *parent, *eye;

static z8_subject_part_t *insert(int cat, int8_t slot, int16_t cx, int16_t cy,
                                  int16_t w, int16_t h) {
    g->part_slot[cat] = slot;
    z8_subject_cat_bank_t *bank = &db.banks[cat];
    ++bank->active_count;
    z8_subject_part_t *p = &bank->parts[slot];
    *p = (z8_subject_part_t){
        .group_id=g->group_id, .state=Z8_SUBJ_STATE_ACTIVE, .category_id=cat,
        .sub_species_id=cat >= Z8_CAT_ANIMAL_HEAD ? 1 : 0,
        .det_valid=1, .det_frame_id=db.frame_id, .det_cx=cx, .det_cy=cy, .det_w=w, .det_h=h,
        .pos_frame_id=db.frame_id, .size_frame_id=db.frame_id,
        .pos_src_mode=Z8_COORD_SRC_DETECTED, .size_src_mode=Z8_COORD_SRC_DETECTED,
        .child_slot_a=-1, .child_slot_b=-1
    };
    return p;
}

static void sample(int cat, int outer) {
    memset(&db,0,sizeof(db));
    db.frame_id=155;
    db.group_count=1;
    g=&db.groups[Z8_MAX_GROUPS-1];
    memset(g->part_slot,-1,sizeof(g->part_slot));
    g->group_id=0;
    g->generation_id=9;
    g->state=Z8_SUBJ_STATE_ACTIVE;
    g->selection_rank=Z8_RANK_PRIMARY;
    g->selected_part_cat=cat;
    s=(ZfSubjectSelection){.frame_id=db.frame_id, .group_id=g->group_id,
        .generation_id=g->generation_id, .selected_part_cat=cat, .source_width=384,
        .source_height=256, .state=ZF_LOCKED, .valid=1};
    parent=insert(outer,24,180,100,80,64);
    eye=NULL;
    if (cat!=outer) {
        eye=insert(cat,25,165,90,9,7);
        if (cat==Z8_CAT_LEYE_IND || cat==Z8_CAT_ANIMAL_LEYE) parent->child_slot_a=25;
        else parent->child_slot_b=25;
    }
}

static void test_selection(void) {
    const int cases[][2]={
        {Z8_CAT_FACE_IND, Z8_CAT_FACE_IND}, {Z8_CAT_HEAD_IND, Z8_CAT_HEAD_IND},
        {Z8_CAT_BODY_IND, Z8_CAT_BODY_IND}, {Z8_CAT_LEYE_IND, Z8_CAT_FACE_IND},
        {Z8_CAT_REYE_IND, Z8_CAT_FACE_IND}, {Z8_CAT_ANIMAL_HEAD, Z8_CAT_ANIMAL_HEAD},
        {Z8_CAT_ANIMAL_ENTIRE, Z8_CAT_ANIMAL_ENTIRE},
        {Z8_CAT_ANIMAL_LEYE, Z8_CAT_ANIMAL_HEAD}, {Z8_CAT_ANIMAL_REYE, Z8_CAT_ANIMAL_HEAD}
    };
    ZfHistory h={0};
    ZpFrame f;
    ZfDamage d;
    for (unsigned i=0;i<sizeof(cases)/sizeof(*cases);++i) {
        int cat=cases[i][0], outer=cases[i][1];
        sample(cat,outer);
        before=db;
        ZfTarget t;
        assert(zf_subject_primary(&db,&s,&t));
        assert(memcmp(&db,&before,sizeof(db))==0);
        assert(t.id==1 && t.state==ZF_LOCKED);
        assert(t.species==(cat>=Z8_CAT_ANIMAL_HEAD ? ZF_ANIMAL : ZF_HUMAN));
        ZpRect box=outer==Z8_CAT_FACE_IND ? t.face :
                   outer==Z8_CAT_HEAD_IND || outer==Z8_CAT_ANIMAL_HEAD ? t.head : t.body;
        assert(box.x==140 && box.y==68 && box.w==80 && box.h==64);
        if (eye) {
            assert(t.eye_id==t.id && t.eye_frame==db.frame_id);
            assert(t.eye.x==161 && t.eye.y==87 && t.eye.w==9 && t.eye.h==7);
        } else assert(!t.eye_id && !t.eye.w);
        ZfView v={.generation=9, .frame_id=s.frame_id, .selected_id=t.id,
                  .output=ZF_LCD, .width=384, .height=256, .viewport={0,0,384,256},
                  .source_width=s.source_width, .source_height=s.source_height,
                  .targets=&t, .count=1};
        assert(zf_render(&h,&v,&zf_crosshair,&f,&d) && d.handled==1);
        assert(f.used==(eye ? 6 : 4) && f.commands[0].rgb==0x0000ff);
        if (eye) assert(f.commands[4].box.y==89 && f.commands[5].box.x==164);
        s.valid=0;
        assert(!zf_subject_primary(&db,&s,&t) && !t.id);
        v.count=0;
        assert(!zf_render(&h,&v,&zf_crosshair,&f,&d) && d.clear.w && !d.handled);
    }
}

static void test_sources(void) {
    sample(Z8_CAT_REYE_IND,Z8_CAT_FACE_IND);
    s.state=ZF_IDLE;
    s.group_id=g->group_id=parent->group_id=eye->group_id=INT32_MAX;
    eye->pos_src_mode=Z8_COORD_SRC_TRACKED;
    eye->trk_frame_id=db.frame_id;
    eye->trk_updated=eye->trk_status=eye->trk_converged=1;
    eye->trk_cx=181; eye->trk_cy=108;
    eye->trk_w=6; eye->trk_h=8;
    ZfTarget t;
    assert(zf_subject_primary(&db,&s,&t) && t.id==UINT32_C(0x80000000));
    assert(t.state==ZF_IDLE && t.eye.x==177 && t.eye.y==105 && t.eye.w==9);
    eye->det_valid=0;
    assert(!zf_subject_primary(&db,&s,&t));
    eye->size_src_mode=Z8_COORD_SRC_TRACKED;
    assert(zf_subject_primary(&db,&s,&t) && t.eye.w==6 && t.eye.h==8);
    --eye->trk_frame_id;
    assert(!zf_subject_primary(&db,&s,&t));
    ++eye->trk_frame_id;
    eye->trk_converged=0;
    assert(!zf_subject_primary(&db,&s,&t));
}

static void test_rejections(void) {
    ZfTarget t;
    assert(!zf_subject_primary(NULL,&s,&t));
    assert(!zf_subject_primary(&db,NULL,&t));
    assert(!zf_subject_primary(&db,&s,NULL));
#define REJECT(change) do { \
    sample(Z8_CAT_ANIMAL_REYE, Z8_CAT_ANIMAL_HEAD); \
    t=(ZfTarget){.id=54,.eye_id=54,.eye={1,1,8,8}}; \
    change; \
    assert(!zf_subject_primary(&db,&s,&t) && !t.id && !t.eye_id && !t.eye.w); \
} while (0)
    REJECT(s.valid=0);
    REJECT(s.state=2);
    REJECT(--s.frame_id);
    REJECT(++s.group_id);
    REJECT(++s.generation_id);
    REJECT(s.selected_part_cat=Z8_CAT_ANIMAL_LEYE);
    REJECT(s.source_height=0);
    REJECT(s.source_width=UINT16_MAX);
    REJECT(g->selection_rank=0);
    REJECT(g->state=0);
    REJECT(g->all_parts_expired=1);
    REJECT(g->selected_part_cat=s.selected_part_cat=-1);
    REJECT(g->selected_part_cat=s.selected_part_cat=Z8_CAT_VEHICLE_MAIN);
    REJECT(g->selected_part_cat=s.selected_part_cat=INT32_MAX);
    REJECT(db.group_count=0);
    REJECT(db.groups[1]=*g; ++db.group_count);
    REJECT(db.groups[1]=*g; db.groups[1].selection_rank=0; ++db.group_count);
    REJECT(db.banks[Z8_CAT_ANIMAL_HEAD].active_count=0);
    REJECT(g->part_slot[Z8_CAT_ANIMAL_HEAD]=-1);
    REJECT(g->part_slot[Z8_CAT_ANIMAL_REYE]=parent->child_slot_b=26);
    REJECT(parent->child_slot_a=25; parent->child_slot_b=-1);
    REJECT(++parent->group_id);
    REJECT(++eye->group_id);
    REJECT(eye->category_id=Z8_CAT_ANIMAL_LEYE);
    REJECT(parent->sub_species_id=eye->sub_species_id=0);
    REJECT(++eye->sub_species_id);
    REJECT(eye->state=0);
    REJECT(parent->expired_flag=1);
    REJECT(eye->stale_flag=1);
    REJECT(eye->klt_drift_030=2);
    REJECT(parent->occluded_020=1);
    REJECT(--parent->pos_frame_id);
    REJECT(--eye->size_frame_id);
    REJECT(--eye->det_frame_id);
    REJECT(parent->det_valid=0);
    REJECT(eye->pos_src_mode=Z8_COORD_SRC_PREDICTED);
    REJECT(parent->size_src_mode=UINT32_MAX);
    REJECT(eye->det_cx=220);
    REJECT(parent->det_cy=-1);
    REJECT(eye->det_w=0);
    REJECT(parent->det_h=257);
#undef REJECT
}

static void test_handoff(void) {
    sample(Z8_CAT_ANIMAL_REYE,Z8_CAT_ANIMAL_HEAD);
    ZfSubjectSample q;
    assert(zf_subject_capture(&db,384,256,&q));
    /* The producer can reuse its bank before the GUI draws. */
    memset(&db,0,sizeof(db));
    ZfHistory h={0};
    ZpFrame f;
    ZfDamage d;
    for (unsigned target=ZF_LCD; target<=ZF_EVF; ++target) {
        ZpOutput o;
        assert(zp_output_live(&o,7+target,target,ZP_PHOTO));
        for (int field=0;field<10;++field) {
            s.state=field%2 ? ZF_LOCKED : ZF_IDLE;
            assert(zf_subject_render(&q,&s,&o,&zf_crosshair,&h,&f,&d));
            assert(d.handled==1 && !d.clear.w && f.used==6 && f.revision==155);
            assert(f.commands[0].rgb==(s.state ? 0x0000ff : 0xffff00));
            assert(f.commands[4].rgb==0xffffff && f.commands[5].rgb==0xffffff);
            assert(f.commands[4].box.y==(target==ZF_EVF ? 354 : 240));
            assert(f.commands[5].box.x==(target==ZF_EVF ? 551 : 440));
            assert(q.target.state==ZF_IDLE);
            ZfSubjectSelection bad=s;
            switch(field) {
            case 0: ++bad.frame_id; break;
            case 1: ++bad.group_id; break;
            case 2: ++bad.generation_id; break;
            case 3: --bad.selected_part_cat; break;
            case 4: bad.valid=0; break;
            case 5: bad.state=2; break;
            case 6: ++bad.source_width; break;
            case 7: ++bad.source_height; break;
            default: break;
            }
            assert(!zf_subject_render(field==8 ? NULL : &q,&bad,field==9 ? NULL : &o,
                                      &zf_crosshair,&h,&f,&d));
            assert(!d.handled && !f.used && !h.bounds.w && d.clear.w &&
                   d.output==target && d.generation==o.epoch);
        }
    }
    assert(!zf_subject_capture(&db,384,256,&q) && !q.target.id);
    sample(Z8_CAT_ANIMAL_REYE,Z8_CAT_ANIMAL_HEAD);
    g->selection_rank=0;
    assert(!zf_subject_capture(&db,384,256,&q) && !q.target.id);
    g->selection_rank=Z8_RANK_PRIMARY;
    db.groups[0]=*g;
    ++db.group_count;
    assert(!zf_subject_capture(&db,384,256,&q) && !q.target.id);
}

static void test_osd_eye(void) {
    sample(Z8_CAT_ANIMAL_HEAD,Z8_CAT_ANIMAL_HEAD);
    eye = insert(Z8_CAT_ANIMAL_REYE,25,192,93,14,13);
    parent->child_slot_b=25;
    z8_rect16_t marker={192,93,13,13};
    ZfSubjectSample q;
    before=db;
    assert(zf_subject_capture(&db,384,256,&q) && !q.target.eye_id);
    assert(zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    assert(q.selected_part_cat==Z8_CAT_ANIMAL_HEAD && q.target.eye_frame==155);
    assert(q.target.eye_id==q.target.id && q.target.eye.x==185 && q.target.eye.y==87);
    assert(!memcmp(&db,&before,sizeof(db)));
    assert(!zf_subject_capture_osd_eye(&db,384,256,156,marker,&q) && !q.target.id);
    ++marker.x;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    --marker.x;
    ++marker.w;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    --marker.w;
    parent->child_slot_b=3;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    parent->child_slot_b=25;
    eye->det_frame_id=154;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    eye->det_frame_id=155;
    g->selection_rank=0;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    g->selection_rank=Z8_RANK_PRIMARY;
    insert(Z8_CAT_ANIMAL_LEYE,23,192,93,13,13);
    parent->child_slot_a=23;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    db.banks[Z8_CAT_ANIMAL_LEYE].parts[23].det_cx=168;
    assert(zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    db.group_count=2;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,marker,&q) && !q.target.eye_id);
    /* A live secondary must neither block the primary nor lend it an eye. */
    z8_subject_group_t *primary_group=g;
    g=&db.groups[3];
    memset(g->part_slot,-1,sizeof(g->part_slot));
    g->state=Z8_SUBJ_STATE_ACTIVE;
    g->group_id=3;
    g->generation_id=10;
    g->selection_rank=1;
    g->selected_part_cat=Z8_CAT_ANIMAL_HEAD;
    insert(Z8_CAT_ANIMAL_HEAD,3,282,102,86,68)->child_slot_b=4;
    insert(Z8_CAT_ANIMAL_REYE,4,271,98,15,16);
    z8_rect16_t other={271,98,15,15};
    assert(zf_subject_capture_osd_eye(&db,384,256,155,marker,&q) && q.target.id==1);
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,other,&q) && !q.target.eye_id);
    g->selection_rank=Z8_RANK_PRIMARY;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    primary_group->selection_rank=1;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,marker,&q));
    assert(zf_subject_capture_osd_eye(&db,384,256,155,other,&q));
    assert(q.target.id==4 && q.generation_id==10 && q.target.eye_id==4);
    z8_subject_part_t *child=&db.banks[Z8_CAT_ANIMAL_REYE].parts[4];
    child->det_w=18;
    child->det_h=15;
    assert(zf_subject_capture_osd_eye(&db,384,256,155,other,&q) && q.target.eye.w==18);
    child->det_w=19;
    assert(!zf_subject_capture_osd_eye(&db,384,256,155,other,&q));
}

static void test_timeline(void) {
    ZfTimeline t={0};
    ZfSubjectSample src={.frame_id=100,.generation_id=2,.selected_part_cat=Z8_CAT_ANIMAL_HEAD,
        .source_width=384,.source_height=256,.target={.id=5,.eye_id=5,.eye_frame=100,
            .head={4,5,60,60},.eye={22,23,10,10}}};
    ZfSubjectSelection now={102,4,2,Z8_CAT_ANIMAL_HEAD,384,256,ZF_LOCKED,1}, draw;
    ZfSubjectSample v;
    assert(zf_timeline_publish(&t,8,71,&src));
    src.frame_id=src.target.eye_frame=102;
    src.target.eye.x=31;
    assert(zf_timeline_publish(&t,8,72,&src));
    src.target.eye.x=0;
    assert(zf_timeline_resolve(&t,8,71,&now,2,&v,&draw));
    assert(v.target.eye.x==22 && draw.frame_id==100 && v.frame_id==100 && v.target.state==ZF_LOCKED);
    assert(zf_timeline_resolve(&t,8,72,&now,0,&v,&draw) && v.target.eye.x==31);
    assert(!zf_timeline_resolve(&t,8,71,&now,1,&v,&draw) && !draw.valid && !v.target.id);
    assert(!zf_timeline_resolve(&t,8,73,&now,4,&v,&draw));
    assert(!zf_timeline_resolve(&t,9,72,&now,2,&v,&draw));
    now.generation_id++;
    assert(!zf_timeline_resolve(&t,8,72,&now,2,&v,&draw));
    src.generation_id++;
    assert(zf_timeline_publish(&t,8,73,&src) && t.used==1);
    assert(!zf_timeline_resolve(&t,8,72,&now,2,&v,&draw));
    assert(!zf_timeline_publish(&t,8,74,&src) && !t.used);
    for (unsigned i=0;i<20;i++) {
        src.frame_id=src.target.eye_frame=UINT32_MAX-6u+i;
        assert(zf_timeline_publish(&t,8,100+i,&src));
    }
    assert(t.used==ZF_TIMELINE_DEPTH);
    now.frame_id=src.frame_id;
    assert(zf_timeline_resolve(&t,8,108,&now,11,&v,&draw));
    assert(!zf_timeline_resolve(&t,8,107,&now,20,&v,&draw));
    --src.frame_id;
    --src.target.eye_frame;
    assert(!zf_timeline_publish(&t,8,120,&src));
    assert(!zf_timeline_publish(&t,8,0,NULL) && !t.used);
    assert(zf_timeline_push(&t,8,121,55,&src));
    assert(zf_timeline_push(&t,8,122,56,&src) && t.used==2);
    now.frame_id=src.frame_id;
    assert(zf_timeline_resolve(&t,8,121,&now,0,&v,&draw));
    assert(!zf_timeline_push(&t,8,123,56,&src) && !t.used);
}

int main(void) {
    test_timeline();
    test_osd_eye();
    test_handoff();
    test_selection();
    test_sources();
    test_rejections();
    puts("focus subject: read-only primary, part sources, pairing and fallback OK");
    return 0;
}
