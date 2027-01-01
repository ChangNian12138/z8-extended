/* SPDX-License-Identifier: GPL-3.0-only
 * z8-extended -> Z8UI Face Overlay Model Adapter.
 *
 * Auto-placed inside Stage 1 feature_zone alongside Z8UI LVGL
 * alongside core/ui/z8_present_native.c so Stage 1 ROM banks stay tiny!
 * Pure freestanding C11 (-mgeneral-regs-only, 0 B .data, 0 B .bss, <= 512 B stack).
 */
#include <stddef.h>
#include <stdint.h>

#include "z8ui_face_lvgl.h"
#include "z8_nf_shared.h"
#include "z8_ai_ui_abi.h"
#include "z8_face_vault.h"
#include "z8_enroll_hud_card.h"
#include "z8_p0_ux_bridge.h"
#include "p0_face_grid.h"
#include "p0_ui_labels.h"

/* The LVGL page uses text legends in place of native soft-key icons. */
#define P0_F20_TOGGLED_OK          "✓ 已切换"
#define P0_F20_ACT_DELETE_CFM      "再按 OK 确认删除"
#define P0_F20_FOOT_OCC_OTHER      "OK 菜单   DISP 样本   DEL 删除   MENU 关闭"
#define P0_F20_FOOT_OCC_TOP        "OK 菜单   DISP 样本   DEL 删除   MENU 关闭"
#define P0_F20_FOOT_EMPTY          "OK 注册人脸   MENU 关闭"
#define P0_F20_FOOT_MODAL          "OK 确认   MENU 取消"
#define P0_F20_CFM_NEW_SUB         "确认保存此人脸"
#define P0_F20_GUIDE_FOOTER        "MENU 取消"
#define P0_F20_DIR_FOOTER_ALBUM    "OK 确定   MENU 取消"
#define P0_F20_DIR_FOOTER_ALB_NEXT "OK 再选一张   MENU 完成"
#define P0_F20_DIR_OK_CLOSE        "OK 关闭"

static void fstr_copy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0u) return;
    size_t n = 0u;
    if (src) {
        while (src[n] && n + 1u < cap) {
            dst[n] = src[n];
            ++n;
        }
    }
    dst[n] = '\0';
}

static void fstr_cat(char *dst, size_t cap, const char *src) {
    if (!dst || !src || cap == 0u) return;
    size_t n = 0u;
    while (n < cap && dst[n]) ++n;
    size_t i = 0u;
    while (src[i] && n + 1u < cap) {
        dst[n++] = src[i++];
    }
    if (n < cap) dst[n] = '\0';
}

static void fstr_cat_u32(char *dst, size_t cap, uint32_t v) {
    char tmp[12];
    uint32_t n = 0u;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u && n < sizeof(tmp));
    char rev[12];
    for (uint32_t i = 0u; i < n; ++i) rev[i] = tmp[n - 1u - i];
    rev[n] = '\0';
    fstr_cat(dst, cap, rev);
}

static void fstr_cat_i32(char *dst, size_t cap, int32_t v) {
    if (v > 0) { fstr_cat(dst, cap, "+"); fstr_cat_u32(dst, cap, (uint32_t)v); }
    else if (v < 0) { fstr_cat(dst, cap, "-"); fstr_cat_u32(dst, cap, (uint32_t)(-v)); }
    else { fstr_cat(dst, cap, "0"); }
}

static uint64_t fnow_us(void) {
    uint64_t t = 0ULL, f = 0ULL;
    __asm__ volatile("mrs %0, cntpct_el0; mrs %1, cntfrq_el0" : "=r"(t), "=r"(f));
    return f ? (t / f) * UINT64_C(1000000) + ((t % f) * UINT64_C(1000000)) / f : 0ULL;
}

static const char *fdir_err_text(uint32_t err) {
    switch (err) {
    case PBF_NOFACE:       return P0_F20_ERR_NOFACE;
    case PBF_MULTI_FACE:   return P0_F20_ERR_MULTI;
    case PBF_Q_SMALL:      return P0_F20_DIR_ERR_SMALL;
    case PBF_Q_CROP:       return P0_F20_ERR_CROP;
    case PBF_Q_BLUR:       return P0_F20_DIR_ERR_BLUR;
    case PBF_Q_POSE:       return P0_F20_DIR_ERR_POSE;
    case PBF_Q_EYE:        return P0_F20_ERR_EYE;
    case PBF_Q_LM:         return P0_F20_ERR_LM;
    case PBF_Q_VERIFY:     return P0_F20_ERR_VERIFY;
    case PBF_DUP:          return P0_F20_DIR_ERR_DUP;
    case PBF_DUP_CONFLICT: return P0_F20_ERR_CONFLICT;
    case PBF_FULL:         return P0_F20_ERR_FULL;
    case PBF_WRONG_VIP:    return P0_F20_ERR_WRONG_VIP;
    case PBF_NO_SLOT:      return P0_F20_ERR_NO_SLOT;
    case PBF_UNTRUSTED:    return P0_F20_ERR_UNTRUSTED;
    case PBF_SAVE:         return P0_F20_DIR_ERR_SAVE;
    default:               return P0_F20_DIR_ERR_GENERIC;
    }
}

static __attribute__((noinline)) void fill_grid_model(z8ui_face_model_t *m) {
    const volatile Z8FaceP0GridState *gv = z8_p0_grid_view();
    P0FaceGridState st;
    const volatile uint8_t *sp = (const volatile uint8_t *)&gv->c0.grid;
    uint8_t *dp = (uint8_t *)&st;
    for (size_t i = 0u; i < sizeof(st); ++i) dp[i] = sp[i];

    const volatile Z8FaceVaultCtrl *vc = z8_face_vault_ctrl();
    const Z8FaceVault *vault = (__atomic_load_n(&vc->magic, __ATOMIC_ACQUIRE) == Z8_FACE_VAULT_CTRL_MAGIC)
                             ? (const Z8FaceVault *)(uintptr_t)__atomic_load_n(&vc->vault_ptr_va, __ATOMIC_ACQUIRE)
                             : NULL;

    P0GridPersonSlot slots[P0_GRID_SLOTS];
    z8_p0_grid_build_slots(slots, vault);

    uint32_t occ = 0u;
    for (uint32_t i = 0u; i < P0_GRID_SLOTS; ++i) {
        if (slots[i].valid) ++occ;
    }

    z8ui_face_grid_model_t *g = &m->u.grid;
    m->kind = Z8UI_FACE_SCENE_GRID;
    m->rot_deg = 0u;
    g->mode = st.mode;
    g->cursor = st.cursor & 7u;
    g->action_cursor = st.action_cursor & 3u;
    g->source_cursor = st.source_cursor & 1u;
    g->del_from_act = (st.ui_flags & P0_GRID_FLAG_DEL_FROM_ACT) ? 1u : 0u;

    int picking = (st.mode == P0_GRID_MODE_SOURCE_PICK);
    int slot = picking ? (int)st.source_target_slot : (int)(st.cursor & 7u);
    int person = ((unsigned)slot < P0_GRID_SLOTS && slots[slot].valid);

    if (picking) {
        fstr_copy(g->title, sizeof(g->title), person ? P0_F20_PICK_TITLE_ADD : P0_F20_PICK_TITLE_NEW);
        fstr_copy(g->footer_hint, sizeof(g->footer_hint), P0_F20_FOOT_MODAL);
    } else if (st.mode == P0_GRID_MODE_ACTIONS) {
        fstr_copy(g->title, sizeof(g->title), P0_F20_GRID_TITLE);
        fstr_copy(g->footer_hint, sizeof(g->footer_hint), P0_F20_FOOT_MODAL);
    } else {
        fstr_copy(g->title, sizeof(g->title), P0_F20_GRID_TITLE);
        fstr_cat(g->title, sizeof(g->title), "  ");
        fstr_cat_u32(g->title, sizeof(g->title), occ);
        fstr_cat(g->title, sizeof(g->title), "/8");
        uint32_t cur = st.cursor & 7u;
        fstr_copy(g->footer_hint, sizeof(g->footer_hint),
                  !slots[cur].valid ? P0_F20_FOOT_EMPTY :
                  (cur == 0u ? P0_F20_FOOT_OCC_TOP : P0_F20_FOOT_OCC_OTHER));
    }

    uint64_t now = fnow_us();
    if (st.toast != P0_GRID_TOAST_NONE && (st.toast_until_us == 0u || now < st.toast_until_us)) {
        const char *ts = (st.toast == P0_GRID_TOAST_PINNED)      ? P0_F20_PINNED_OK :
                         (st.toast == P0_GRID_TOAST_ALREADY_TOP) ? P0_F20_ALREADY_TOP :
                         (st.toast == P0_GRID_TOAST_DELETED)     ? P0_F20_DELETED_OK :
                                                                   P0_F20_TOGGLED_OK;
        fstr_copy(g->toast, sizeof(g->toast), ts);
    }

    fstr_copy(g->action_labels[0], sizeof(g->action_labels[0]),
              (person && slots[slot].core_count >= 4u) ? P0_F20_ACT_REPLACE_SAMPLE : P0_F20_ACT_ADD_SAMPLE);
    fstr_copy(g->action_labels[1], sizeof(g->action_labels[1]), P0_F20_ACT_VIEW_SAMPLES);
    fstr_copy(g->action_labels[2], sizeof(g->action_labels[2]),
              (slot > 0) ? P0_F20_ACT_PIN_TOP :
              ((person && !slots[slot].enabled) ? P0_F20_ACT_TOGGLE_ON : P0_F20_ACT_TOGGLE_OFF));
    fstr_copy(g->action_labels[3], sizeof(g->action_labels[3]),
              st.del_armed ? P0_F20_ACT_DELETE_CFM : P0_F20_ACT_DELETE);

    fstr_copy(g->source_labels[0], sizeof(g->source_labels[0]),
              person ? P0_F20_SRC_PHOTO_ADD : P0_F20_SRC_PHOTO_NEW);
    fstr_copy(g->source_labels[1], sizeof(g->source_labels[1]),
              person ? P0_F20_SRC_ALBUM_ADD : P0_F20_SRC_ALBUM);

    fstr_copy(g->del_title, sizeof(g->del_title), P0_F20_DEL_CONFIRM_Q);
    fstr_copy(g->del_body, sizeof(g->del_body), "DEL 确认删除   MENU 取消");

    uint16_t vseq = (vault && vault->hdr.magic == Z8_FACE_VAULT_MAGIC) ? (uint16_t)(vault->hdr.seq + 1u) : 1u;
    for (uint32_t s = 0u; s < P0_GRID_SLOTS; ++s) {
        z8ui_face_grid_slot_t *ds = &g->slots[s];
        ds->valid = slots[s].valid;
        ds->enabled = slots[s].enabled;
        ds->is_active_vip = slots[s].is_active_vip;
        ds->angle_count = slots[s].core_count;
        ds->adaptive_count = slots[s].adapt_count;
        if (slots[s].valid) {
            const uint16_t *th = p0_core_thumb(vault, s);
            ds->thumb_rgb565 = th;
            ds->thumb_gen = th ? (uint16_t)(vseq ^ (uint16_t)(s + 1u)) : 0u;
            if (slots[s].label[0]) {
                fstr_copy(ds->label, sizeof(ds->label), slots[s].label);
            } else {
                fstr_copy(ds->label, sizeof(ds->label), "VIP ");
                fstr_cat_u32(ds->label, sizeof(ds->label), s + 1u);
            }
        }
    }
}

static __attribute__((noinline)) void fill_insp_model(z8ui_face_model_t *m) {
    const volatile Z8FaceVaultCtrl *vc = z8_face_vault_ctrl();
    if (!vc || __atomic_load_n(&vc->magic, __ATOMIC_ACQUIRE) != Z8_FACE_VAULT_CTRL_MAGIC) {
        m->kind = Z8UI_FACE_SCENE_INSPECTOR;
        return;
    }
    uint32_t pslot = vc->insp_person_slot & 7u;
    uint32_t sel = vc->insp_sel_sample & 7u;
    const Z8FaceVault *vault = (const Z8FaceVault *)(uintptr_t)__atomic_load_n(&vc->vault_ptr_va, __ATOMIC_ACQUIRE);

    z8ui_face_insp_model_t *im = &m->u.insp;
    m->kind = Z8UI_FACE_SCENE_INSPECTOR;
    m->rot_deg = 0u;
    im->person_slot = (uint8_t)pslot;
    im->sel_sample = (uint8_t)sel;
    im->del_armed = (uint8_t)vc->insp_del_armed;
    im->del_err = (uint8_t)vc->insp_del_err;

    char lbl[16];
    lbl[0] = '\0';
    const volatile Z8AiUiState *ui = z8_ai_ui_state();
    if (__atomic_load_n(&ui->magic, __ATOMIC_ACQUIRE) == Z8_AI_UI_STATE_MAGIC &&
        pslot < Z8_ENROLL_MAX_UI_PERSONS) {
        const volatile Z8AiPersonSummary *ps = &ui->persons[pslot];
        im->enabled = ps->enabled;
        im->core_cnt = ps->angle_count;
        im->adapt_cnt = (uint8_t)(ps->flags & 0xFFu);
        for (uint32_t i = 0u; i < 15u; ++i) lbl[i] = ps->label[i];
        lbl[15] = '\0';
    }

    fstr_copy(im->title, sizeof(im->title), "#");
    fstr_cat_u32(im->title, sizeof(im->title), pslot + 1u);
    fstr_cat(im->title, sizeof(im->title), " ");
    if (lbl[0]) {
        fstr_cat(im->title, sizeof(im->title), lbl);
    } else {
        fstr_cat(im->title, sizeof(im->title), "VIP ");
        fstr_cat_u32(im->title, sizeof(im->title), pslot + 1u);
    }
    fstr_cat(im->title, sizeof(im->title), "   核心 ");
    fstr_cat_u32(im->title, sizeof(im->title), im->core_cnt);
    fstr_cat(im->title, sizeof(im->title), "/4  学习 ");
    fstr_cat_u32(im->title, sizeof(im->title), im->adapt_cnt);
    fstr_cat(im->title, sizeof(im->title), "/4");

    static const char *const k_tags[8] = {
        "正面", "左脸", "右脸", "补充", "学1", "学2", "学3", "学4"
    };
    int vault_ok = (vault && vault->hdr.magic == Z8_FACE_VAULT_MAGIC);
    for (uint32_t i = 0u; i < Z8UI_FACE_SLOTS; ++i) {
        z8ui_face_sample_t *ds = &im->samples[i];
        ds->is_adaptive = (i >= 4u) ? 1u : 0u;
        fstr_copy(ds->tag, sizeof(ds->tag), k_tags[i]);
        if (vault_ok && vault->entries[pslot][i].meta.valid) {
            const Z8FaceSampleEntry *e = &vault->entries[pslot][i];
            ds->valid = 1u;
            ds->eye_locked = (e->meta.focus_flags & Z8_FSF_HW_EYE_LOCK) ? 1u : 0u;
            ds->sharpness = e->meta.sharpness;
            ds->thumb_rgb565 = e->rgb565;
            ds->thumb_gen = (uint16_t)((e->meta.capture_seq & 0xFFFFu) + 1u);
        }
    }

    const Z8FaceSampleEntry *cur = (vault_ok && vault->entries[pslot][sel].meta.valid)
                                 ? &vault->entries[pslot][sel] : NULL;
    if (cur) {
        const char *src_name = (sel >= 4u || cur->meta.source == Z8_FSRC_AUTO_LEARN) ? "自动学习" :
                               (cur->meta.source == Z8_FSRC_FRONT) ? "正面" :
                               (cur->meta.source == Z8_FSRC_LEFT)  ? "左脸" :
                               (cur->meta.source == Z8_FSRC_RIGHT) ? "右脸" : "补充角度";
        fstr_copy(im->meta_line1, sizeof(im->meta_line1), src_name);
        fstr_cat(im->meta_line1, sizeof(im->meta_line1), "  偏角 ");
        fstr_cat_i32(im->meta_line1, sizeof(im->meta_line1), (int32_t)cur->meta.yaw_deg);
        fstr_cat(im->meta_line1, sizeof(im->meta_line1), "°");

        fstr_copy(im->meta_line2, sizeof(im->meta_line2),
                  (cur->meta.focus_flags & Z8_FSF_BOTH_EYES) ? "双眼" :
                  (cur->meta.focus_flags & Z8_FSF_HW_EYE_LOCK) ? "单眼" : "脸部");
        fstr_cat(im->meta_line2, sizeof(im->meta_line2), "  锐度 ");
        fstr_cat_u32(im->meta_line2, sizeof(im->meta_line2), cur->meta.sharpness);
        fstr_cat(im->meta_line2, sizeof(im->meta_line2), "  脸宽 ");
        fstr_cat_u32(im->meta_line2, sizeof(im->meta_line2), cur->meta.face_px);
    } else {
        fstr_copy(im->meta_line1, sizeof(im->meta_line1), k_tags[sel]);
        fstr_copy(im->meta_line2, sizeof(im->meta_line2), "无样本照片");
    }

    if (im->del_err) {
        fstr_copy(im->warn_text, sizeof(im->warn_text), "仅剩1张样本");
    } else if (im->del_armed) {
        fstr_copy(im->warn_text, sizeof(im->warn_text), "再按一次 DEL 确认删除");
    } else if (!cur) {
        fstr_copy(im->warn_text, sizeof(im->warn_text), (sel >= 4u) ? "待自动学习" : "按 OK 补拍");
    } else if (cur->meta.quality_grade == Z8_FGRADE_EXCELLENT) {
        fstr_copy(im->warn_text, sizeof(im->warn_text), "样本质量  优");
    } else if (cur->meta.quality_grade == Z8_FGRADE_GOOD) {
        fstr_copy(im->warn_text, sizeof(im->warn_text), "样本质量  良");
    } else {
        fstr_copy(im->warn_text, sizeof(im->warn_text), "样本偏弱  建议重拍");
    }

    const char *foot = (sel < 4u)
        ? (im->del_err ? "方向键选图   OK 补拍   MENU 关闭" :
           cur ? "方向键选图   OK 重拍   DEL 删除   MENU 关闭" :
                 "方向键选图   OK 补拍   MENU 关闭")
        : (cur ? "方向键选图   DEL 删除   MENU 关闭" :
                 "方向键选图   MENU 关闭");
    fstr_copy(im->footer_hint, sizeof(im->footer_hint), foot);
}

static __attribute__((noinline)) void fill_confirm_model(z8ui_face_model_t *m) {
    const volatile Z8FaceP0GridState *gv = z8_p0_grid_view();
    uint32_t phase  = __atomic_load_n(&gv->dir_c2.direct_phase, __ATOMIC_ACQUIRE);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    uint32_t err    = gv->dir_c2.direct_err;
    uint32_t person = gv->dir_c2.person_1based;
    uint32_t flags  = gv->dir_c2.flags;
    uint32_t dseq   = gv->dir_c2.dirty_seq;
    uint64_t pva    = __atomic_load_n(&gv->dir_c2.portrait_va, __ATOMIC_ACQUIRE);
    uint16_t pw     = gv->dir_c2.portrait_w;
    uint16_t ph     = gv->dir_c2.portrait_h;
    uint32_t fbtn   = (__atomic_load_n(&gv->dir_c0.magic, __ATOMIC_ACQUIRE) == Z8_P0_DIRECT_MAGIC)
                    ? (__atomic_load_n(&gv->dir_c0.focus_btn, __ATOMIC_ACQUIRE) & 1u) : 1u;

    const uint16_t *portrait = (const uint16_t *)(uintptr_t)pva;
    if (!portrait) {
        const volatile Z8EnrollSharedBlock *sh = z8_enroll_shared_state();
        if (__atomic_load_n(&sh->magic, __ATOMIC_ACQUIRE) == Z8_ENROLL_SHARED_MAGIC &&
            sh->version == Z8_ENROLL_SHARED_VERSION) {
            const Z8Pbf *p = (const Z8Pbf *)(uintptr_t)__atomic_load_n(&sh->pbf, __ATOMIC_ACQUIRE);
            if (p && __atomic_load_n(&p->preview_valid, __ATOMIC_ACQUIRE) &&
                p->preview_w >= 16u && p->preview_h >= 16u) {
                portrait = p->preview_rgb565;
                pw = p->preview_w;
                ph = p->preview_h;
            }
        }
    }

    uint32_t target = (flags >> 4u) & 15u;
    uint32_t pnum = (target >= 1u && target <= 8u) ? target : person;
    int supplement = ((flags & Z8_P0_DIR_FLAG_AUTO_SUPP) != 0u) || (target >= 1u && target <= 8u);
    int from_album = ((flags & Z8_P0_DIR_FLAG_FROM_ALBUM) != 0u);
    int has_port = (portrait && pw >= 16u && pw <= 160u && ph >= 16u && ph <= 160u);

    z8ui_face_confirm_model_t *cm = &m->u.confirm;
    m->kind = Z8UI_FACE_SCENE_CONFIRM;
    m->rot_deg = 0u;
    cm->focus_btn = (uint8_t)fbtn;
    if (has_port) {
        cm->portrait_rgb565 = portrait;
        cm->portrait_w = pw;
        cm->portrait_h = ph;
        cm->portrait_gen = (uint16_t)((dseq & 0xFFFFu) + 1u);
    }

    fstr_copy(cm->title, sizeof(cm->title),
              (flags & Z8_P0_DIR_FLAG_AUTO_SUPP) ? P0_F20_CFM_AUTO_TITLE :
              supplement ? P0_F20_ACT_ADD_SAMPLE : P0_F20_AIM_TITLE);
    if (supplement && pnum >= 1u && pnum <= 8u) {
        fstr_cat(cm->title, sizeof(cm->title), " #");
        fstr_cat_u32(cm->title, sizeof(cm->title), pnum);
    }

    if (phase == Z8_P0_DIR_EXTRACTING) {
        cm->phase = 0u;
        cm->show_btns = 0u;
        fstr_copy(cm->headline, sizeof(cm->headline), P0_F20_DIR_EXTRACTING);
        fstr_copy(cm->footer_hint, sizeof(cm->footer_hint), P0_F20_GUIDE_FOOTER);
    } else if (phase == Z8_P0_DIR_CONFIRM) {
        cm->phase = 1u;
        fstr_copy(cm->headline, sizeof(cm->headline),
                  supplement ? P0_F20_CFM_AUTO_HINT : P0_F20_CFM_NEW_SUB);
        fstr_copy(cm->btn_cancel, sizeof(cm->btn_cancel), P0_F20_DIR_BTN_CANCEL);
        fstr_copy(cm->btn_ok, sizeof(cm->btn_ok),
                  supplement ? P0_F20_ACT_ADD_SAMPLE : P0_F20_DIR_TITLE_NEW);
        cm->show_btns = from_album ? 2u : 1u;
        fstr_copy(cm->footer_hint, sizeof(cm->footer_hint),
                  from_album ? P0_F20_DIR_FOOTER_ALBUM : "<> 选择   OK 确定   MENU 取消");
    } else if (phase == Z8_P0_DIR_SAVING) {
        cm->phase = 2u;
        cm->show_btns = 0u;
        fstr_copy(cm->headline, sizeof(cm->headline), P0_F20_DIR_SAVING);
    } else if (phase == Z8_P0_DIR_DONE) {
        cm->phase = 3u;
        int batch_cont = ((flags & Z8_P0_DIR_FLAG_BATCH_CONT) != 0u);
        uint32_t core_cnt = (flags >> 1u) & 7u;
        fstr_copy(cm->headline, sizeof(cm->headline), P0_F20_CFM_SAVED);
        fstr_copy(cm->subline, sizeof(cm->subline), P0_F20_DIR_SAVED_TO);
        fstr_cat_u32(cm->subline, sizeof(cm->subline), (pnum >= 1u && pnum <= 8u) ? pnum : 1u);
        if (core_cnt >= 1u && core_cnt <= 4u) {
            fstr_cat(cm->subline, sizeof(cm->subline), " (");
            fstr_cat_u32(cm->subline, sizeof(cm->subline), core_cnt);
            fstr_cat(cm->subline, sizeof(cm->subline), "/4)");
        }
        if (batch_cont) {
            if (from_album) {
                cm->show_btns = 2u;
                fstr_copy(cm->btn_ok, sizeof(cm->btn_ok), P0_F20_DIR_BTN_NEXT_ALBUM);
                fstr_copy(cm->footer_hint, sizeof(cm->footer_hint), P0_F20_DIR_FOOTER_ALB_NEXT);
            } else {
                cm->show_btns = 1u;
                fstr_copy(cm->btn_cancel, sizeof(cm->btn_cancel), P0_F20_DIR_BTN_FINISH);
                fstr_copy(cm->btn_ok, sizeof(cm->btn_ok), P0_F20_DIR_BTN_NEXT_SHOT);
                fstr_copy(cm->footer_hint, sizeof(cm->footer_hint), "<> 选择   OK 确定   MENU 完成");
            }
        } else {
            cm->show_btns = 0u;
            fstr_copy(cm->footer_hint, sizeof(cm->footer_hint), P0_F20_DIR_OK_CLOSE);
        }
    } else {
        cm->phase = 4u;
        fstr_copy(cm->headline, sizeof(cm->headline), fdir_err_text(err));
        if (!from_album && err == PBF_NOFACE) {
            fstr_copy(cm->subline, sizeof(cm->subline), P0_F20_RETRY);
        }
        if (from_album) {
            cm->show_btns = 2u;
            fstr_copy(cm->btn_ok, sizeof(cm->btn_ok), P0_F20_DIR_BTN_CLOSE);
            fstr_copy(cm->footer_hint, sizeof(cm->footer_hint), P0_F20_DIR_OK_CLOSE);
        } else {
            cm->show_btns = 1u;
            fstr_copy(cm->btn_cancel, sizeof(cm->btn_cancel), P0_F20_DIR_BTN_CLOSE);
            fstr_copy(cm->btn_ok, sizeof(cm->btn_ok), P0_F20_DIR_BTN_RESHOOT);
            fstr_copy(cm->footer_hint, sizeof(cm->footer_hint), "<> 选择   OK 确定   MENU 关闭");
        }
    }
}

static __attribute__((noinline)) void fill_guide_model(z8ui_face_model_t *m, uint32_t status) {
    uint32_t cue = status & 15u;
    uint32_t target = (status >> 4u) & 15u;
    z8ui_face_guide_model_t *gm = &m->u.guide;
    m->kind = Z8UI_FACE_SCENE_GUIDE;
    m->rot_deg = 0u;
    gm->ready = (cue == P0_READY) ? 1u : 0u;
    if (target >= 1u && target <= 8u) {
        fstr_copy(gm->title, sizeof(gm->title), P0_F20_ACT_ADD_SAMPLE);
        fstr_cat(gm->title, sizeof(gm->title), " P");
        fstr_cat_u32(gm->title, sizeof(gm->title), target);
    } else {
        fstr_copy(gm->title, sizeof(gm->title), P0_F20_AIM_TITLE);
    }
    const char *hint = gm->ready ? P0_F20_GUIDE_HINT_READY :
        (cue == P0_MULTI)  ? P0_F20_AIM_MULTI :
        (cue == P0_SMALL)  ? P0_F20_AIM_SMALL :
        (cue == P0_LARGE)  ? P0_F20_AIM_LARGE :
        (cue == P0_STEADY) ? P0_F20_AIM_HOLD  : P0_F20_GUIDE_HINT_AIM;
    fstr_copy(gm->hint, sizeof(gm->hint), hint);
    fstr_copy(gm->footer_hint, sizeof(gm->footer_hint), P0_F20_GUIDE_FOOTER);
}

static __attribute__((noinline)) int fill_hud_model(z8ui_face_model_t *m, uint16_t rot_deg) {
    const volatile Z8EnrollSharedBlock *sh = z8_enroll_shared_state();
    if (__atomic_load_n(&sh->magic, __ATOMIC_ACQUIRE) != Z8_ENROLL_SHARED_MAGIC) return 0;

    Z8EnrollHudView view;
    const volatile uint8_t *sp = (const volatile uint8_t *)&sh->hud_view;
    uint8_t *dp = (uint8_t *)&view;
    for (size_t i = 0u; i < sizeof(view); ++i) dp[i] = sp[i];
    if (view.phase == Z8_UX_IDLE) return 0;

    uint8_t live_af_held = __atomic_load_n(&sh->key_filter.af_key_held, __ATOMIC_ACQUIRE);
    if (live_af_held) view._pad[1] |= Z8_HUD_FLAG_AF_HELD;
    else              view._pad[1] &= (uint8_t)~Z8_HUD_FLAG_AF_HELD;

    z8ui_face_hud_model_t *hm = &m->u.hud;
    m->kind = Z8UI_FACE_SCENE_ENROLL_HUD;
    m->rot_deg = rot_deg;
    hm->phase = view.phase;
    hm->step_idx = view.step_idx;
    hm->steps_done = view.steps_done;
    hm->total_steps = (view.total_steps >= 1u && view.total_steps <= 4u) ? view.total_steps : 3u;
    hm->stability_pct = (uint8_t)(((uint32_t)view.stability_q8 * 100u + 127u) / 255u);

    if (view.phase == Z8_UX_SUCCESS || view.phase == Z8_UX_STEP_OK) hm->accent_mode = 1u;
    else if (view.phase == Z8_UX_ERROR || view.phase == Z8_UX_DUP_WARN) hm->accent_mode = 2u;
    else if (view.phase == Z8_UX_WAIT_MODEL) hm->accent_mode = 3u;
    else hm->accent_mode = 0u;

    uint32_t dup = (view.phase == Z8_UX_DUP_WARN && view._pad[0] <= 8u) ? view._pad[0] : 0u;
    int show_thumb = (view.phase == Z8_UX_SUCCESS || view.phase == Z8_UX_STEP_OK ||
                      view.phase == Z8_UX_SAVING ||
                      (view.phase == Z8_UX_ARMED && view.steps_done >= 1u && !view.is_add_angle));
    if (show_thumb || dup) {
        const volatile Z8FaceVaultCtrl *vc = z8_face_vault_ctrl();
        uint32_t who = dup ? (dup - 1u) : vc->last_cap_person;
        uint32_t which = dup ? 0u : vc->last_cap_slot;
        if (vc->magic == Z8_FACE_VAULT_CTRL_MAGIC && (dup || vc->last_cap_valid) &&
            who < Z8_FACE_VAULT_PERSONS && which < Z8_FACE_VAULT_SLOTS && vc->vault_ptr_va) {
            const Z8FaceVault *vault = (const Z8FaceVault *)(uintptr_t)vc->vault_ptr_va;
            const Z8FaceSampleEntry *e = &vault->entries[who][which];
            if (e->meta.valid) {
                hm->thumb_rgb565 = e->rgb565;
                hm->thumb_gen = (uint16_t)((e->meta.capture_seq & 0xFFFFu) + 1u);
            }
        }
    }

    fstr_copy(hm->headline, sizeof(hm->headline), z8_enroll_hud_title_utf8(&view));
    const char *coach = z8_enroll_hud_coach_utf8(view.coach_code);
    if (view.phase == Z8_UX_ARMED && view.steps_done >= 1u && !view.is_add_angle) {
        if (view.coach_code == Z8_COACH_READY) {
            coach = view.manual_shutter ? "已合焦 · OK续拍 / DISP保存" : "按OK续拍 · DISP保存";
        } else if (view.coach_code == Z8_COACH_NEED_FOCUS) {
            coach = live_af_held ? "正在对焦 · DISP保存" : "请半按合焦 · DISP保存";
        }
    } else if (view.phase == Z8_UX_ARMED && view.coach_code == Z8_COACH_NEED_FOCUS) {
        if (live_af_held) coach = "正在对焦 · 请保持稳定";
        else if (view.manual_shutter) coach = "已对准 · 请半按快门合焦";
    }
    fstr_copy(hm->subline, sizeof(hm->subline), coach ? coach : "");
    return 1;
}

int z8_face_lvgl_build_model(z8ui_face_model_t *m, uint32_t status,
                             uint32_t vw, uint32_t vh,
                             uint16_t rot_deg, uint8_t *out_clear_transp) {
    (void)vw; (void)vh;
    if (!m) return 0;
    int is_ai   = (status & UINT32_C(0x40000000)) != 0u;
    int is_enr  = is_ai && ((status & UINT32_C(0x20000000)) != 0u);
    int guide   = (status & ~UINT32_C(0xFF)) == UINT32_C(0x48000000);
    int is_dir  = (status & ~UINT32_C(0x00FFFFFF)) == UINT32_C(0x4C000000);
    int is_insp = is_ai && ((status & UINT32_C(0x10000000)) != 0u);
    if (!is_dir && !guide && !is_insp && !is_enr) return 0;

    uint8_t transp = 1u;
    if (is_dir) {
        if (!z8_p0_direct_is_active()) return 0;
        fill_confirm_model(m);
        transp = 0u;
    } else if (guide) {
        fill_guide_model(m, status);
        transp = 1u;
    } else if (is_insp) {
        if (z8_p0_grid_is_active()) {
            fill_grid_model(m);
        } else if (z8_face_insp_is_active()) {
            fill_insp_model(m);
        } else {
            return 0;
        }
        transp = 1u;
    } else {
        if (!fill_hud_model(m, rot_deg)) return 0;
        transp = 1u;
    }

    if (out_clear_transp) *out_clear_transp = transp;
    return 1;
}
