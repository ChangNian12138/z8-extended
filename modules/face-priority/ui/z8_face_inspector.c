/* SPDX-License-Identifier: GPL-3.0-only
 * Nikon Z8 (C 4.22 / r105 Pure-EL1)
 * 600x380 Flagship Nikon Visual Face Sample Inspector Wall Renderer,
 * Multi-Selector/DISP/OK/MENU Key Controller & On-Demand Scene Bridge.
 *
 * Linked strictly in .face_vault (0x40A14000..0x40A20000).
 * Strictly freestanding scalar C11 (-Oz -mgeneral-regs-only -mstrict-align):
 *   - 0 writable .data/.bss globals in ROM.
 *   - 0 FP, 0 SIMD, 0 Q-spills, 0 ARMv8.2+, 0 LL/SC.
 *   - 0 card/file I/O on GUI or display threads.
 */
#include "z8_face_vault.h"
#include "z8_enroll_hud_card.h"
#include "z8_p0_ux_bridge.h"
#include "p0_ui_labels.h"
#include "z8_ai_ui_abi.h"
#include <string.h>

/* ============================================================================
 * 1. Pure-Integer RGBA8 Drawing Primitives (600x380 Canvas)
 * ============================================================================ */

static inline void insp_set_px(uint8_t *rgba, int32_t x, int32_t y,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (x < 0 || y < 0 || x >= (int32_t)Z8_FACE_INSP_W || y >= (int32_t)Z8_FACE_INSP_H) return;
    uint8_t *p = rgba + ((uint32_t)y * Z8_FACE_INSP_W + (uint32_t)x) * 4u;
    p[0] = r; p[1] = g; p[2] = b; p[3] = a;
}

static void insp_fill_rect(uint8_t *rgba, int32_t x0, int32_t y0, int32_t w, int32_t h,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (w <= 0 || h <= 0) return;
    int32_t x1 = x0 + w, y1 = y0 + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int32_t)Z8_FACE_INSP_W) x1 = (int32_t)Z8_FACE_INSP_W;
    if (y1 > (int32_t)Z8_FACE_INSP_H) y1 = (int32_t)Z8_FACE_INSP_H;
    for (int32_t y = y0; y < y1; ++y) {
        uint8_t *p = rgba + ((uint32_t)y * Z8_FACE_INSP_W + (uint32_t)x0) * 4u;
        for (int32_t x = x0; x < x1; ++x) {
            p[0] = r; p[1] = g; p[2] = b; p[3] = a;
            p += 4u;
        }
    }
}

static void insp_stroke_rect(uint8_t *rgba, int32_t x0, int32_t y0, int32_t w, int32_t h,
                             int32_t thick, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (w <= 0 || h <= 0 || thick <= 0) return;
    insp_fill_rect(rgba, x0, y0, w, thick, r, g, b, a);
    insp_fill_rect(rgba, x0, y0 + h - thick, w, thick, r, g, b, a);
    insp_fill_rect(rgba, x0, y0 + thick, thick, h - thick * 2, r, g, b, a);
    insp_fill_rect(rgba, x0 + w - thick, y0 + thick, thick, h - thick * 2, r, g, b, a);
}

static inline void rgb565_to_rgb8(uint16_t px, uint8_t *r, uint8_t *g, uint8_t *b) {
    uint32_t r5 = (px >> 11u) & 31u;
    uint32_t g6 = (px >> 5u)  & 63u;
    uint32_t b5 = px & 31u;
    *r = (uint8_t)((r5 << 3u) | (r5 >> 2u));
    *g = (uint8_t)((g6 << 2u) | (g6 >> 4u));
    *b = (uint8_t)((b5 << 3u) | (b5 >> 2u));
}

/* Native 1:1 64x64 RGB565 -> RGBA8 blit (razor sharp for grid tiles) */
static void insp_blit_thumb_1x(uint8_t *rgba, int32_t x0, int32_t y0,
                               const uint16_t rgb565[Z8_FACE_THUMB_PIXELS]) {
    for (uint32_t y = 0u; y < Z8_FACE_THUMB_H; ++y) {
        const uint16_t *src = rgb565 + y * Z8_FACE_THUMB_W;
        for (uint32_t x = 0u; x < Z8_FACE_THUMB_W; ++x) {
            uint8_t r, g, b;
            rgb565_to_rgb8(src[x], &r, &g, &b);
            insp_set_px(rgba, x0 + (int32_t)x, y0 + (int32_t)y, r, g, b, 255u);
        }
    }
}

/* Smooth integer 2x bilinear 64x64 -> 128x128 RGB565 -> RGBA8 blit for detail preview */
static void insp_blit_thumb_2x(uint8_t *rgba, int32_t x0, int32_t y0,
                               const uint16_t rgb565[Z8_FACE_THUMB_PIXELS]) {
    const uint32_t W = Z8_FACE_THUMB_W;
    const uint32_t H = Z8_FACE_THUMB_H;
    for (uint32_t dy = 0u; dy < H * 2u; ++dy) {
        uint32_t sy0 = dy >> 1u;
        uint32_t sy1 = (dy & 1u) && (sy0 + 1u < H) ? (sy0 + 1u) : sy0;
        const uint16_t *row0 = rgb565 + sy0 * W;
        const uint16_t *row1 = rgb565 + sy1 * W;
        for (uint32_t dx = 0u; dx < W * 2u; ++dx) {
            uint32_t sx0 = dx >> 1u;
            uint32_t sx1 = (dx & 1u) && (sx0 + 1u < W) ? (sx0 + 1u) : sx0;
            uint8_t r00, g00, b00, r01, g01, b01, r10, g10, b10, r11, g11, b11;
            rgb565_to_rgb8(row0[sx0], &r00, &g00, &b00);
            rgb565_to_rgb8(row0[sx1], &r01, &g01, &b01);
            rgb565_to_rgb8(row1[sx0], &r10, &g10, &b10);
            rgb565_to_rgb8(row1[sx1], &r11, &g11, &b11);
            uint8_t r = (uint8_t)(((uint32_t)r00 + r01 + r10 + r11 + 2u) >> 2u);
            uint8_t g = (uint8_t)(((uint32_t)g00 + g01 + g10 + g11 + 2u) >> 2u);
            uint8_t b = (uint8_t)(((uint32_t)b00 + b01 + b10 + b11 + 2u) >> 2u);
            insp_set_px(rgba, x0 + (int32_t)dx, y0 + (int32_t)dy, r, g, b, 255u);
        }
    }
}

/* Minimal freestanding UTF-8 string builder (zero snprintf / libc locale bloat!) */
typedef struct {
    char     buf[96];
    uint32_t len;
} InspStr;

static void istr_init(InspStr *s) { s->len = 0u; s->buf[0] = '\0'; }
static void istr_cat(InspStr *s, const char *txt) {
    if (!txt) return;
    while (*txt && s->len + 1u < sizeof(s->buf)) {
        s->buf[s->len++] = *txt++;
    }
    s->buf[s->len] = '\0';
}
static void istr_u32(InspStr *s, uint32_t v) {
    char tmp[12];
    uint32_t n = 0u;
    if (v == 0u) tmp[n++] = '0';
    else {
        while (v > 0u && n < 11u) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    }
    while (n > 0u && s->len + 1u < sizeof(s->buf)) s->buf[s->len++] = tmp[--n];
    s->buf[s->len] = '\0';
}
/* Pose of a stored photo. Learned samples show their number. */
static const char *insp_slot_label(uint32_t s, int has_photo, uint8_t src) {
    static const char k_lbl[8][10] = {
        P0_F20_POSE_FRONT, P0_F20_POSE_LEFT, P0_F20_POSE_RIGHT, P0_F20_POSE_EXTRA, "1", "2", "3", "4"
    };
    if (s >= 4u) return k_lbl[s];
    if (!has_photo) return s ? "补拍" : k_lbl[0];
    return k_lbl[src <= Z8_FSRC_RIGHT ? src : 3u];
}

/* ============================================================================
 * 2. 600x380 Flagship Nikon Visual Sample Inspector Wall Renderer
 * ============================================================================ */

void z8_face_insp_render_rgba(
    const Z8FaceVault          *vault,
    const Z8FaceInspPersonInfo *pinfo,
    uint32_t                    person_slot,
    uint32_t                    sel_sample,
    uint32_t                    del_armed,
    uint32_t                    del_err,
    uint8_t                    *rgba_out
) {
    if (!rgba_out) return;
    memset(rgba_out, 0, Z8_FACE_INSP_BYTES);
    if (person_slot >= Z8_FACE_VAULT_PERSONS) person_slot = 0u;
    if (sel_sample >= Z8_FACE_VAULT_SLOTS)    sel_sample  = 0u;

    const int32_t W = (int32_t)Z8_FACE_INSP_W;
    const int32_t H = (int32_t)Z8_FACE_INSP_H;

    z8_face_box(rgba_out, Z8_FACE_INSP_W, Z8_FACE_INSP_H, 0, 0, W, H, 255u);

    /* Count photo-backed samples & gallery summary */
    uint32_t core_cnt = 0u, adapt_cnt = 0u;
    for (uint32_t s = 0u; s < Z8_FACE_VAULT_SLOTS; ++s) {
        if (vault && vault->hdr.magic == Z8_FACE_VAULT_MAGIC &&
            vault->entries[person_slot][s].meta.valid) {
            if (s < 4u) core_cnt++; else adapt_cnt++;
        }
    }
    uint32_t gal_core  = (pinfo && pinfo->angle_count > core_cnt) ? (uint32_t)pinfo->angle_count : core_cnt;
    uint32_t gal_adapt = (pinfo && pinfo->adaptive_count > adapt_cnt) ? (uint32_t)pinfo->adaptive_count : adapt_cnt;
    int has_unmatched_legacy = (pinfo && pinfo->angle_count > core_cnt) ? 1 : 0;

    char name[24];
    z8_face_line(rgba_out,W,H,14,400,28,z8_face_person(name,person_slot+1u,pinfo ? pinfo->label : (const char *)0),
                 Z8_FACE_EM,0xffffff);
    volatile Z8EnrollSharedBlock *sh=z8_enroll_shared_state();
    uint32_t result=sh->check_person==person_slot ? sh->check_result : 0;
    if (result==2u || result==3u) {
        const char *match = result==2u ? "已匹配" : "未确认";
        z8_face_line(rgba_out,W,H,584-z8_face_width(match,Z8_FACE_EM),590,28,match,Z8_FACE_EM,0xbfbfbf);
    }

    for (uint32_t row = 0u; row < 2u; ++row) {
        InspStr head;
        istr_init(&head);
        istr_cat(&head, row ? "自动学习 " : "注册样本 ");
        istr_u32(&head, row ? gal_adapt : gal_core);
        istr_cat(&head, "/4");
        z8_face_line(rgba_out,W,H,14,350,row ? 204 : 66,head.buf,26,0xbfbfbf);
    }

    for (uint32_t s = 0u; s < Z8_FACE_VAULT_SLOTS; ++s) {
        const int32_t tw = 81, th = 104;
        int32_t tx = 14 + (int32_t)(s & 3u) * 84, ty = s < 4u ? 82 : 220;
        const Z8FaceSampleEntry *se = (vault && vault->hdr.magic == Z8_FACE_VAULT_MAGIC)
                                    ? &vault->entries[person_slot][s] : (const Z8FaceSampleEntry *)0;
        int has_photo = (se && se->meta.valid) ? 1 : 0;
        int is_legacy_nophoto = (!has_photo && has_unmatched_legacy && s < 4u && s < pinfo->angle_count) ? 1 : 0;
        int is_sel = (s == sel_sample) ? 1 : 0;

        /* The same tile as in the people list. */
        z8_face_fill(rgba_out,W,H,tx,ty,tw,th,is_sel ? 0xfbd624 : has_photo ? 0x222222 : 0x111111);
        if (is_sel) z8_face_fill(rgba_out,W,H,tx+3,ty+3,tw-6,th-33,0x222222);
        if (has_photo) insp_blit_thumb_1x(rgba_out,tx+8,ty+6,se->rgb565);
        else if (is_legacy_nophoto)
            z8_face_line(rgba_out,W,H,tx+16,tx+tw,ty+38,P0_F20_NO_PHOTO,24,0x888888);
        const char *label = insp_slot_label(s,has_photo,has_photo ? se->meta.source : 0u);
        z8_face_line(rgba_out,W,H,tx+(tw-z8_face_width(label,24))/2,tx+tw,ty+th-15,label,24,
                     is_sel ? 0 : has_photo ? 0xffffff : 0x888888);
    }

    /* Selected photo and what the photographer can act on. */
    const Z8FaceSampleEntry *cur = (vault && vault->hdr.magic == Z8_FACE_VAULT_MAGIC)
                                 ? &vault->entries[person_slot][sel_sample] : (const Z8FaceSampleEntry *)0;
    int cur_has_photo = (cur && cur->meta.valid) ? 1 : 0;
    int cur_is_legacy = (!cur_has_photo && has_unmatched_legacy && sel_sample < pinfo->angle_count) ? 1 : 0;
    const char *lines[3] = {"", "", ""};
    InspStr match;
    istr_init(&match);
    if (cur_has_photo) {
        insp_blit_thumb_2x(rgba_out, 412, 60, cur->rgb565);
        lines[0] = cur->meta.quality_grade == Z8_FGRADE_EXCELLENT ? "样本质量优" :
                   cur->meta.quality_grade == Z8_FGRADE_GOOD ? "样本质量良" : "样本偏弱";
        if (sel_sample != 0u && !(cur->meta.source == Z8_FSRC_FRONT && cur->meta.anchor_sim_q15 >= 32000)) {
            int32_t pct = ((int32_t)cur->meta.anchor_sim_q15 * 100 + 16384) / 32768;
            istr_cat(&match, "同人匹配 ");
            istr_u32(&match, (uint32_t)(pct < 0 ? 0 : pct > 100 ? 100 : pct));
            istr_cat(&match, "%");
            lines[1] = match.buf;
        } else lines[1] = "正面基准";
        if (!(cur->meta.focus_flags & (Z8_FSF_HAS_FACENP | Z8_FSF_HAS_A1A))) lines[2] = "建议重拍";
        else if (cur->meta.quality_grade != Z8_FGRADE_EXCELLENT && cur->meta.quality_grade != Z8_FGRADE_GOOD)
            lines[2] = "建议重拍";
    } else {
        insp_fill_rect(rgba_out, 412, 60, 128, 128, 34, 34, 34, 255);
        lines[0] = "无样本照片";
        if (sel_sample >= Z8_FACE_VAULT_CORE_SLOTS) lines[1] = "待自动学习";
        else if (cur_is_legacy) lines[1] = "旧模板";
    }
    if (del_err) { lines[1] = "仅剩1张样本"; lines[2] = "不可删除"; }
    for (unsigned i = 0u; i < 3u; ++i)
        z8_face_line(rgba_out,W,H,372,588,212+(int)i*38,lines[i],30,i ? 0xbfbfbf : 0xffffff);

    int right = 588;
    if (sel_sample < Z8_FACE_VAULT_CORE_SLOTS)
        right = z8_face_hint(rgba_out,W,H,right,348,Z8_FACE_ICON_OK,cur_has_photo ? P0_F20_DIR_BTN_RESHOOT : "补拍");
    if (!del_err && (cur_has_photo || cur_is_legacy))
        right = z8_face_hint(rgba_out,W,H,right,348,Z8_FACE_ICON_TRASH,P0_F20_KEY_DELETE);
    z8_face_hint(rgba_out,W,H,right,348,Z8_FACE_ICON_MENU,P0_F20_DIR_BTN_CLOSE);
    if (del_armed) {
        p0_draw_delete_confirm_overlay(rgba_out, Z8_FACE_INSP_W, Z8_FACE_INSP_H, P0_F20_DEL_CONFIRM_Q);
    }
}

/* Playback only. Caller pins an upright NV12 snapshot for this call.
 * No storage, task scheduling, keys or retained frame pointers here. */
#include "z8_pbface.h"
static uint8_t pb_u8(int c) {
    return c<=0 ? 0u : c>=255 ? 255u : (uint8_t)c;
}
static int pb_clamp(int x,int m) {return x<0?0:x>m?m:x;}
#ifndef PBF_462
#define PBF_462
#endif
static void pb_photo(uint8_t *rgba,const Z8PbfImage *im,Z8PbfBox src,Z8PbfBox dst,int pad) {
    /* Pixel centers. A fixed increment avoids division in the pixel loop. */
    int dx=(src.w*65536)/dst.w, dy=(src.h*65536)/dst.h;
    int sy=src.y*65536+dy/2;
    for (int j=0;j<dst.h;j++,sy+=dy) {
        uint8_t *out=rgba+4*((dst.y+j)*600+dst.x);
        if(pad && (unsigned)(sy>>16)>=im->h)continue;
        unsigned row=pb_clamp(sy>>16,(int)im->h-1);
        const uint8_t *Y=im->y+row*im->stride;
        const uint8_t *UV=im->uv+(row>>1)*im->stride;
        int sx=src.x*65536+dx/2;
        for (int i=0;i<dst.w;i++,sx+=dx,out+=4) {
            if(pad && (unsigned)(sx>>16)>=im->w)continue;
            unsigned x=pb_clamp(sx>>16,(int)im->w-1);
            int a=((int)Y[x]-16)*298+128, u=UV[x&~1u]-128, v=UV[x|1u]-128;
            out[0]=pb_u8((a+409*v)>>8);
            out[1]=pb_u8((a-100*u-208*v)>>8);
            out[2]=pb_u8((a+516*u)>>8);
        }
    }
}
static void pb_blit_rgb565(uint8_t *rgba,const uint16_t *src,uint32_t sw,uint32_t sh,Z8PbfBox dst) {
    int32_t dx=((int32_t)sw*65536)/dst.w, dy=((int32_t)sh*65536)/dst.h;
    int32_t max_x_q8=((int32_t)sw-1)*256, max_y_q8=((int32_t)sh-1)*256;
    int32_t sy=dy/2-32768;
    for (int32_t j=0;j<dst.h;j++,sy+=dy) {
        int32_t sy_q8=pb_clamp(sy>>8,max_y_q8);
        int32_t y0=sy_q8>>8, fy=sy_q8&255;
        int32_t y1=(y0+1<(int32_t)sh)?(y0+1):y0;
        int32_t wy0=256-fy;
        const uint16_t *row0=src+(uint32_t)y0*sw;
        const uint16_t *row1=src+(uint32_t)y1*sw;
        uint8_t *out=rgba+4u*((uint32_t)(dst.y+j)*600u+(uint32_t)dst.x);
        int32_t sx=dx/2-32768;
        for (int32_t i=0;i<dst.w;i++,sx+=dx,out+=4) {
            int32_t sx_q8=pb_clamp(sx>>8,max_x_q8);
            int32_t x0=sx_q8>>8, fx=sx_q8&255;
            int32_t x1=(x0+1<(int32_t)sw)?(x0+1):x0;
            int32_t wx0=256-fx;
            uint8_t r00,g00,b00,r01,g01,b01,r10,g10,b10,r11,g11,b11;
            rgb565_to_rgb8(row0[x0],&r00,&g00,&b00);
            rgb565_to_rgb8(row0[x1],&r01,&g01,&b01);
            rgb565_to_rgb8(row1[x0],&r10,&g10,&b10);
            rgb565_to_rgb8(row1[x1],&r11,&g11,&b11);
            int32_t rt=(int32_t)r00*wx0+(int32_t)r01*fx;
            int32_t rb=(int32_t)r10*wx0+(int32_t)r11*fx;
            int32_t gt=(int32_t)g00*wx0+(int32_t)g01*fx;
            int32_t gb=(int32_t)g10*wx0+(int32_t)g11*fx;
            int32_t bt=(int32_t)b00*wx0+(int32_t)b01*fx;
            int32_t bb=(int32_t)b10*wx0+(int32_t)b11*fx;
            out[0]=(uint8_t)((rt*wy0+rb*fy+32768)>>16);
            out[1]=(uint8_t)((gt*wy0+gb*fy+32768)>>16);
            out[2]=(uint8_t)((bt*wy0+bb*fy+32768)>>16);
            out[3]=255u;
        }
    }
}
/* Photo pages keep the picture between two plain bars. */
static void pb_bars(uint8_t *r,const char *title,const char *right,const char *help,const char *ok) {
    int edge=584;
    if(right[0]) {
        edge-=z8_face_width(right,34);
        z8_face_line(r,600,380,edge,590,22,right,34,0xbfbfbf);
    }
    z8_face_line(r,600,380,14,edge-10,22,title,34,0xffffff);
    int x=z8_face_hint(r,600,380,588,362,Z8_FACE_ICON_OK,ok);
    x=z8_face_hint(r,600,380,x,362,Z8_FACE_ICON_MENU,P0_F20_DIR_BTN_CANCEL);
    z8_face_line(r,600,380,14,x,362,help,26,0xbfbfbf);
}
PBF_462 void z8_pbface_draw(uint8_t *r,const Z8PbfView *v) {
    if(!r)return;
    insp_fill_rect(r,0,0,600,380,0,0,0,255);
    unsigned phase=v?v->phase:PBF_ERROR;
    unsigned err=v?v->error:PBF_SOURCE;
    const char *status=0;
    int move=phase==PBF_MOVE;
    int has_preview=(phase==PBF_CONFIRM && v && v->preview &&
                     v->preview_w>=16u && v->preview_w<=96u &&
                     v->preview_h>=16u && v->preview_h<=96u);
    if (v) {
        if (v->fixed && (phase == PBF_LOADING || phase == PBF_READING || phase == PBF_ANALYZE)) {
            memset(r, 0, 600u * 380u * 4u);
            return;
        }
        if (v->fixed && phase == PBF_SAVING) {
            memset(r, 0, 600u * 380u * 4u);
            z8_face_dialog(r, 600, 380, Z8_FACE_DLG_FACE, P0_F20_DIR_SAVING, "", 0, "", 0, "");
            return;
        }
        const Z8FaceVault *vault = (const Z8FaceVault *)(uintptr_t)
            __atomic_load_n(&z8_face_vault_ctrl()->vault_ptr_va, __ATOMIC_ACQUIRE);
        if (z8_p0_pb_draw_confirm(r, phase, err, v->person, v->target, v->pose, v->fixed,
                                  v->auto_supp,
                                  (uint8_t)((v->auto_core_cnt & 7u) | (v->batch_cont ? 0x80u : 0u)),
                                  has_preview ? v->preview : (const uint16_t *)0,
                                  v->preview_w, v->preview_h, vault)) {
            return;
        }
    }
    if (phase==PBF_SELECT || phase==PBF_CONFIRM || move) {
        const Z8PbfBox *boxes=move?&v->rect:v->boxes;
        unsigned count=move?1u:v->count,selected=move?0u:v->sel;
        const Z8PbfImage *im=&v->image;
        int w=(int)im->w,h=(int)im->h;
        if (!has_preview) {
            err=PBF_SOURCE;
            if(!im->y || !im->uv || w<2 || h<2 || w>640 || h>640 ||
               ((w|h)&1) || im->stride<im->w || im->stride>4096u)goto bad;
            err=PBF_NOFACE;
            if(!count || count>8u || selected>=count || (move && boxes->w!=boxes->h))goto bad;
            for(unsigned i=0;i<count;i++) {
                Z8PbfBox b=boxes[i];
                if(b.x<0 || b.y<0 || b.w<1 || b.h<1 ||
                   b.x>w-b.w || b.y>h-b.h)goto bad;
            }
        }
        if(phase!=PBF_CONFIRM){
            char number[]="1/1";
            number[0]+=(char)selected;
            number[2]+=(char)(count-1u);
            if(move) pb_bars(r,v->error==PBF_SOURCE?"此区域不可放大":"移动选框","","方向 移动  拨盘 大小","检测");
            else if(v->detail==2u) pb_bars(r,"未检测到人脸 · 请确认选框","","拨盘 选区",P0_F20_DIR_BTN_CONFIRM);
            else pb_bars(r,"选择人脸",number,"◀▶ 选择  拨盘 选区",P0_F20_DIR_BTN_CONFIRM);
            Z8PbfBox b=boxes[selected];
            if(!move && v->detail!=2u){
                /* Four face widths by two face heights at a uniform scale.
                 * Keep the candidate centered even at a photo edge. Uncovered
                 * pixels retain the black background. Never change the ROI. */
                int side=b.w>b.h?b.w:b.h;
                Z8PbfBox src={b.x+b.w/2-2*side,b.y+b.h/2-side,4*side,2*side};
                pb_photo(r,im,src,(Z8PbfBox){0,45,600,300},1);
                insp_stroke_rect(r,225,120,150,150,3,251,214,36,255);
            }else{
                /* Manual search and unverified center crops need full context. */
                int pw=w>=2*h?600:(300*w+h/2)/h, ph=w>=2*h?(600*h+w/2)/w:300;
                if(pw<1||ph<1){err=PBF_SOURCE;goto bad;}
                Z8PbfBox d={(600-pw)/2,45+(300-ph)/2,pw,ph};
                pb_photo(r,im,(Z8PbfBox){0,0,w,h},d,0);
                int x=b.x*pw/w,y=b.y*ph/h;
                int fw=((b.x+b.w)*pw+w-1)/w-x,fh=((b.y+b.h)*ph+h-1)/h-y;
                insp_stroke_rect(r,d.x+x,d.y+y,fw,fh,fw>=6 && fh>=6?3:1,251,214,36,255);
            }
        }else{
            const char *who="";
            char name[24];
            if(v->target && v->target<=8u) who=z8_face_person(name,v->target,0);
            pb_bars(r,v->target?P0_F20_ACT_ADD_SAMPLE:P0_F20_DIR_ASK_NEW,who,"",
                    v->target?P0_F20_DIR_BTN_ADD:P0_F20_DIR_TITLE_NEW);
            if(has_preview) {
                pb_blit_rgb565(r,v->preview,v->preview_w,v->preview_h,(Z8PbfBox){172,67,256,256});
            } else {
                if (v->sel >= 8u) goto bad;
                Z8PbfBox b=v->boxes[v->sel];
                /* Mirror the registration tile extent, center and border replication. */
                int side=(b.w>b.h?b.w:b.h)*4/3;
                int x=b.x+(b.w-side)/2,y=b.y+(b.h-side)/2;
                pb_photo(r,im,(Z8PbfBox){x,y,side,side},(Z8PbfBox){172,67,256,256},0);
            }
        }
    } else {
        char name[24];
        const char *who=v && v->person>0 && v->person<=8u ? z8_face_person(name,(unsigned)v->person,0) : "";
        const char *ok="";
        int icon=Z8_FACE_DLG_FACE;
        const char *menu=P0_F20_DIR_BTN_CANCEL;
        if(phase==PBF_LOADING || phase==PBF_READING || phase==PBF_ANALYZE) {
            status=phase==PBF_READING?"正在放大检测":phase==PBF_ANALYZE?"正在核对人脸":"正在检测人脸";
            who="";
        } else if(phase==PBF_SAVING) {
            status="正在保存 · 请勿关机";
            menu=who="";
        } else if(phase==PBF_DONE) {
            icon=Z8_FACE_DLG_DONE;
            status="人脸已保存";
            menu=P0_F20_DIR_BTN_CLOSE;
        } else {
bad:
            icon=Z8_FACE_DLG_ERROR;
            ok="";
            menu=P0_F20_DIR_BTN_CLOSE;
            who=err==PBF_DUP && v && v->person>0 && v->person<=8u ? z8_face_person(name,(unsigned)v->person,0) : "";
            switch(err){
                case PBF_SOURCE: status="高清照片不可用";break;
                case PBF_NOFACE: status="未检测到人脸";break;
                case PBF_MULTI_FACE: status="检测到多人 · 请单人重拍";break;
                case PBF_Q_BLUR: status="画面偏模糊 · 请选清晰照片";break;
                case PBF_Q_POSE: status="角度偏大 · 请换照片";break;
                case PBF_Q_EYE: status="未看清眼睛 · 请换清晰照片";break;
                case PBF_Q_LM: status="人脸特征定位失败 · 请重选";break;
                case PBF_Q_VERIFY: status="未确认有效人脸 · 请重选";break;
                case PBF_Q_SMALL: status="人脸偏小 · 请放大选区";break;
                case PBF_Q_CROP: status="选框偏离人脸 · 请重选";break;
                case PBF_QUALITY: status="请选择清晰照片";break;
                case PBF_DUP:status="检测到重复人脸";break;
                case PBF_DUP_CONFLICT:status="双模型不匹配 · 请重拍";break;
                case PBF_WRONG_VIP:status="未确认同一人";break;
                case PBF_NO_SLOT:status="样本已满";break;
                case PBF_UNTRUSTED:status="请重新注册人脸";break;
                case PBF_FULL:status="人物已满";break;
                case PBF_MODEL:status="模型未加载";break;
                case PBF_SAVE:status="保存失败 · 请检查存储卡";break;
                case PBF_CHANGED:status="照片已切换";break;
                case PBF_BUSY:status="请重试";break;
                default:status="此照片不可用";break;
            }
            if(PBF_IS_QUALITY_ERR(err)) ok="选区";
        }
        memset(r,0,600u*380u*4u);
        if(ok[0]) z8_face_dialog(r,600,380,icon,status,who,Z8_FACE_ICON_OK,ok,Z8_FACE_ICON_MENU,menu);
        else z8_face_dialog(r,600,380,icon,status,who,Z8_FACE_ICON_MENU,menu,0,"");
    }
}

/* ============================================================================
 * 3. Inspector Lifecycle & Key Controller (0 LL/SC, Lock-Free)
 * ============================================================================ */

void z8_face_insp_open(uint32_t person_slot) {
    if (person_slot >= Z8_FACE_VAULT_PERSONS) person_slot = 0u;
    Z8FaceVaultCtrl *c = z8_face_vault_ctrl_ensure_init();
    c->insp_person_slot    = person_slot;
    c->insp_sel_sample     = 0u;
    c->insp_del_armed      = 0u;
    c->insp_del_err        = 0u;
    c->insp_seen_lv        = 0u;
    c->insp_nav_prev       = 0xFFFFu; /* Ignore held OK/DISP/DEL key coming out of grid/menu */
    c->insp_reenter_enroll = 0u;
    __atomic_store_n(&c->insp_dirty_seq, c->insp_dirty_seq + 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&c->insp_active, 1u, __ATOMIC_RELEASE);
}

void z8_face_insp_close(void) {
    volatile Z8FaceVaultCtrl *c = z8_face_vault_ctrl();
    if (__atomic_load_n(&c->magic, __ATOMIC_ACQUIRE) != Z8_FACE_VAULT_CTRL_MAGIC) return;
    c->insp_del_armed = 0u;
    c->insp_del_err   = 0u;
    c->insp_seen_lv   = 0u;
    __atomic_store_n(&c->insp_active, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&c->insp_dirty_seq, c->insp_dirty_seq + 1u, __ATOMIC_RELEASE);
}

int z8_face_insp_is_active(void) {
    const volatile Z8FaceVaultCtrl *c = z8_face_vault_ctrl();
    if (__atomic_load_n(&c->magic, __ATOMIC_ACQUIRE) != Z8_FACE_VAULT_CTRL_MAGIC) return 0;
    return (__atomic_load_n(&c->insp_active, __ATOMIC_ACQUIRE) != 0u) ? 1 : 0;
}

int z8_face_insp_handle_keys(
    int            in_lv,
    const uint8_t *raw_body,
    uint32_t      *decoded_words,
    int32_t       *out_reenter_slot,
    uint32_t      *out_del_gal_arg
) {
    if (out_reenter_slot) *out_reenter_slot = -1;
    if (out_del_gal_arg)  *out_del_gal_arg  = UINT32_MAX;
    if (!raw_body || !decoded_words) return 0;
    volatile Z8FaceVaultCtrl *c = z8_face_vault_ctrl();
    if (__atomic_load_n(&c->magic, __ATOMIC_ACQUIRE) != Z8_FACE_VAULT_CTRL_MAGIC) return 0;
    if (__atomic_load_n(&c->insp_active, __ATOMIC_ACQUIRE) == 0u) return 0;

    if (!in_lv) {
        if (c->insp_seen_lv != 0u) {
            /* User switched out of LiveView (e.g. physical Playback / Menu) -> close cleanly */
            z8_face_insp_close();
        }
        return 0;
    }
    c->insp_seen_lv = 1u;

    uint16_t cur_mask = p0_face_grid_decode_hw_keys(raw_body, decoded_words, 1);
    uint16_t prev = c->insp_nav_prev;
    c->insp_nav_prev = cur_mask;
    uint16_t edge = (uint16_t)(cur_mask & (uint16_t)(~prev));
    if (edge == 0u) return 1;

    /* Half-press S1 always exits Inspector Wall cleanly back to LiveView */
    if ((edge & P0_KEY_S1) != 0u) {
        z8_face_insp_close();
        return 1;
    }

    uint32_t sel = c->insp_sel_sample & 7u;
    int dirty = 0;

    if (c->insp_del_armed != 0u) {
        /* Stock Playback Page 0x5CA modal: 2nd Trash confirms & deletes; DISP also confirms
         * when opened via legacy DISP (insp_del_armed == 2); any other key cancels cleanly! */
        int confirm = ((edge & P0_KEY_DELETE) != 0u) ||
                      (c->insp_del_armed == 2u && (edge & P0_KEY_DISP) != 0u);
        c->insp_del_armed = 0u;
        if (confirm) {
            if (out_del_gal_arg) {
                *out_del_gal_arg = ((c->insp_person_slot & 7u) << 4u) | sel;
            }
        } else {
            c->insp_del_err = 0u;
        }
        dirty = 1;
    } else if ((edge & P0_KEY_MENU) != 0u) {
        z8_face_insp_close();
        return 1;
    } else if ((edge & P0_KEY_RIGHT) != 0u) { /* Right */
        sel = (sel & 4u) | ((sel + 1u) & 3u);
        c->insp_del_err = 0u; dirty = 1;
    } else if ((edge & P0_KEY_LEFT) != 0u) { /* Left */
        sel = (sel & 4u) | ((sel + 3u) & 3u);
        c->insp_del_err = 0u; dirty = 1;
    } else if ((edge & (P0_KEY_UP | P0_KEY_DOWN)) != 0u) { /* Up / Down toggles core <-> auto-learn */
        sel ^= 4u;
        c->insp_del_err = 0u; dirty = 1;
    } else if ((edge & (P0_KEY_DELETE | P0_KEY_DISP)) != 0u) { /* Trash (or DISP compat): arm delete confirm */
        const Z8FaceVault *vault = (const Z8FaceVault *)(uintptr_t)
            __atomic_load_n(&c->vault_ptr_va, __ATOMIC_ACQUIRE);
        const volatile Z8AiUiState *ui = z8_ai_ui_state();
        int v_ok  = (vault && vault->hdr.magic == Z8_FACE_VAULT_MAGIC) ? 1 : 0;
        int ui_ok = (__atomic_load_n(&ui->magic, __ATOMIC_ACQUIRE) == Z8_AI_UI_STATE_MAGIC) ? 1 : 0;
        uint32_t ps = c->insp_person_slot & 7u;
        int has_sample = (!v_ok && !ui_ok) ? 1 : 0;
        if (v_ok && vault->entries[ps][sel].meta.valid) has_sample = 1;
        if (!has_sample && ui_ok && sel < Z8_FACE_VAULT_CORE_SLOTS &&
            ps < ui->person_count && sel < ui->persons[ps].angle_count) {
            has_sample = 1;
        }
        if (has_sample) {
            c->insp_del_armed = ((edge & P0_KEY_DELETE) != 0u) ? 1u : 2u;
            c->insp_del_err   = 0u;
            dirty = 1;
        }
    } else if ((edge & P0_KEY_OK) != 0u) { /* OK / Sub-C: jump to re-shoot/supplement this VIP */
        if (sel >= Z8_FACE_VAULT_CORE_SLOTS) return 1;
        int32_t ps = (int32_t)(c->insp_person_slot & 7u);
        z8_face_insp_close();
        if (out_reenter_slot) *out_reenter_slot = ps;
        return 1;
    }

    if (dirty) {
        c->insp_sel_sample = sel;
        __atomic_store_n(&c->insp_dirty_seq, c->insp_dirty_seq + 1u, __ATOMIC_RELEASE);
    }
    return 1;
}

/* ============================================================================
 * 4. Bare-Metal live_ui.c 600x380 Scene Image Bridge (0 Heap When Closed!)
 * ============================================================================ */

#if defined(__aarch64__) && !defined(V71R7_HOST_TEST) && !defined(Z8_FACEPRIO_HOST_TEST) && !defined(Z8_ENROLL_HOST_TEST)
typedef struct {
    uint32_t width, height, stride, format, pixels, reserved;
} Z8InspSceneImage;

_Static_assert(sizeof(Z8InspSceneImage) == 24u, "FxSceneImage header must be 24 B");

/* The grid and guide may alternate without releasing the shared allocation. */
#define P0_CANVAS_BYTES (720u * 480u * 4u)
_Static_assert(P0_CANVAS_BYTES >= Z8_FACE_INSP_BYTES, "inspector backing");
int z8_face_insp_compose_scene_img(uint32_t status,
                                   uint8_t **out_scene_data,
                                   uint32_t *out_scene_cap,
                                   uint32_t *out_scene_bytes) {
    (void)status;
    if (!out_scene_data || !out_scene_cap || !out_scene_bytes) return 0;
    volatile Z8FaceVaultCtrl *c = z8_face_vault_ctrl();
    int grid_on = z8_p0_grid_is_active();
    int insp_on = (__atomic_load_n(&c->magic, __ATOMIC_ACQUIRE) == Z8_FACE_VAULT_CTRL_MAGIC &&
                   __atomic_load_n(&c->insp_active, __ATOMIC_ACQUIRE) != 0u) ? 1 : 0;
    if (!grid_on && !insp_on) {
        return 0;
    }
    if (__atomic_load_n(&c->magic, __ATOMIC_ACQUIRE) != Z8_FACE_VAULT_CTRL_MAGIC) {
        c = z8_face_vault_ctrl_ensure_init();
    }

    const uint32_t need = (uint32_t)sizeof(Z8InspSceneImage) + P0_CANVAS_BYTES;
    uintptr_t buf_va = (uintptr_t)__atomic_load_n(&c->insp_heap_buf_va, __ATOMIC_ACQUIRE);
    if (buf_va == 0u) {
        void *p = ((void *(*)(uint32_t, uint32_t))(uintptr_t)UINT64_C(0x40D2C408))(need, 0u);
        if (!p) return 0;
        buf_va = (uintptr_t)p;
        __atomic_store_n(&c->insp_heap_buf_va, (uint64_t)buf_va, __ATOMIC_RELEASE);
    }

    uint32_t pslot = c->insp_person_slot & 7u;
    Z8FaceInspPersonInfo pinfo;
    memset(&pinfo, 0, sizeof(pinfo));
    const volatile Z8AiUiState *ui = z8_ai_ui_state();
    if (__atomic_load_n(&ui->magic, __ATOMIC_ACQUIRE) == Z8_AI_UI_STATE_MAGIC &&
        pslot < Z8_ENROLL_MAX_UI_PERSONS) {
        const volatile Z8AiPersonSummary *ps = &ui->persons[pslot];
        pinfo.valid          = ps->valid;
        pinfo.enabled        = ps->enabled;
        pinfo.angle_count    = ps->angle_count;
        pinfo.adaptive_count = (uint8_t)(ps->flags & 0xFFu);
        pinfo.facenp_cnt     = ps->facenp_cnt;
        pinfo.a1a_cnt        = ps->a1a_cnt;
        pinfo.legacy_cnt     = ps->legacy_cnt;
        for (uint32_t i = 0u; i < 16u; ++i) pinfo.label[i] = ps->label[i];
        pinfo.label[15] = '\0';
    }

    const Z8FaceVault *vault = (const Z8FaceVault *)(uintptr_t)__atomic_load_n(&c->vault_ptr_va, __ATOMIC_ACQUIRE);
    uint8_t *buf = (uint8_t *)buf_va;
    Z8InspSceneImage im = {
        Z8_FACE_INSP_W, Z8_FACE_INSP_H, Z8_FACE_INSP_W * 4u,
        1u /* FX_SCENE_RGBA8 */, (uint32_t)sizeof(Z8InspSceneImage), 0u
    };
    memcpy(buf, &im, sizeof(im));
    if (grid_on) {
        uint64_t t = 0ULL, f = 0ULL;
        __asm__ volatile("mrs %0, cntpct_el0; mrs %1, cntfrq_el0" : "=r"(t), "=r"(f));
        uint64_t now_us = f ? (t / f) * UINT64_C(1000000) + ((t % f) * UINT64_C(1000000)) / f : 0ULL;
        /* Share the allocation, publish only the grid pixels. */
        z8_p0_grid_render_into_buf(vault, now_us, buf + sizeof(im));
    } else {
        z8_face_insp_render_rgba(vault, &pinfo, pslot,
                                 c->insp_sel_sample & 7u,
                                 c->insp_del_armed,
                                 c->insp_del_err,
                                 buf + sizeof(im));
    }

    *out_scene_data  = buf;
    *out_scene_cap   = need;
    *out_scene_bytes = sizeof(im) + Z8_FACE_INSP_BYTES;
    return 1;
}

void z8_face_insp_release_heap_buf(void) {
    volatile Z8FaceVaultCtrl *c = z8_face_vault_ctrl();
    if (__atomic_load_n(&c->magic, __ATOMIC_ACQUIRE) != Z8_FACE_VAULT_CTRL_MAGIC) return;
    if (__atomic_load_n(&c->insp_active, __ATOMIC_ACQUIRE) != 0u ||
        z8_p0_grid_is_active() ||
        z8_p0_direct_is_active() ||
        z8_p0_guide_is_active()) return;
    uint64_t va = __atomic_exchange_n(&c->insp_heap_buf_va, 0ULL, __ATOMIC_ACQ_REL);
    if (va != 0ULL) {
        ((void (*)(void *))(uintptr_t)UINT64_C(0x40D2C448))((void *)(uintptr_t)va);
    }
}
#else
int z8_face_insp_compose_scene_img(uint32_t status, uint8_t **d, uint32_t *c, uint32_t *b) {
    (void)status; (void)d; (void)c; (void)b;
    return 0;
}
void z8_face_insp_release_heap_buf(void) {}
#endif

/* ============================================================================
 * 5. Shooting guide and the pages after the shot
 *    STRICTLY placed in .face_ux.text.p0dir / .face_ux.rodata.p0dir (5,056 B free!)
 *    -> 0 B added to tight .face_ux_grid (664 B free)!
 * ============================================================================ */

#if defined(__aarch64__) && !defined(__APPLE__) && !defined(V71R7_HOST_TEST) && \
    !defined(Z8_FACEPRIO_HOST_TEST) && !defined(Z8_ENROLL_HOST_TEST) && \
    !defined(P0_UX_HOST_TEST) && !defined(Z8_CONC_HOST_TEST)
#pragma clang section text=".fp_f2_menu.text.p0dir" rodata=".rodata.fp_f2.p0dir"
#endif

static __attribute__((unused)) void p0_pick_full_canvas(uint32_t vw, uint32_t vh, uint32_t *out_w, uint32_t *out_h) {
    uint32_t wide = vw >= vh ? vw : vh, narrow = vw >= vh ? vh : vw;
    int evf = wide * 10u <= narrow * 14u;
    uint32_t x = evf ? 672u : 720u, y = evf ? 504u : 480u;
    *out_w = vw >= vh ? x : y;
    *out_h = vw >= vh ? y : x;
}

static void p0_cfill(uint8_t *rgba, uint32_t cw, uint32_t ch,
                     int32_t x0, int32_t y0, int32_t w, int32_t h,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (w <= 0 || h <= 0) return;
    int32_t x1 = x0 + w, y1 = y0 + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int32_t)cw) x1 = (int32_t)cw;
    if (y1 > (int32_t)ch) y1 = (int32_t)ch;
    for (int32_t y = y0; y < y1; ++y) {
        uint8_t *p = rgba + ((uint32_t)y * cw + (uint32_t)x0) * 4u;
        for (int32_t x = x0; x < x1; ++x) {
            p[0] = r; p[1] = g; p[2] = b; p[3] = a;
            p += 4u;
        }
    }
}

static P0_UX_AIEXT_SEC void p0_cblit_rgb565(uint8_t *rgba, uint32_t cw, uint32_t ch,
                            const uint16_t *src, uint32_t sw, uint32_t sh,
                            int32_t dst_x, int32_t dst_y, int32_t dw, int32_t dh) {
    if (!src || sw < 2u || sh < 2u || dw <= 0 || dh <= 0) return;
    int32_t dx = ((int32_t)sw * 65536) / dw;
    int32_t dy = ((int32_t)sh * 65536) / dh;
    int32_t max_x_q8 = ((int32_t)sw - 1) * 256;
    int32_t max_y_q8 = ((int32_t)sh - 1) * 256;
    int32_t sy = (dy >> 1) - 32768;
    for (int32_t j = 0; j < dh; ++j, sy += dy) {
        int32_t py = dst_y + j;
        if (py < 0 || py >= (int32_t)ch) continue;
        int32_t sy_q8 = sy >> 8;
        if (sy_q8 < 0) sy_q8 = 0;
        if (sy_q8 > max_y_q8) sy_q8 = max_y_q8;
        int32_t y0 = sy_q8 >> 8, fy = sy_q8 & 255;
        int32_t y1 = (y0 + 1 < (int32_t)sh) ? (y0 + 1) : y0;
        int32_t wy0 = 256 - fy;
        const uint16_t *row0 = src + (uint32_t)y0 * sw;
        const uint16_t *row1 = src + (uint32_t)y1 * sw;
        int32_t sx = (dx >> 1) - 32768;
        for (int32_t i = 0; i < dw; ++i, sx += dx) {
            int32_t px = dst_x + i;
            if (px < 0 || px >= (int32_t)cw) continue;
            int32_t sx_q8 = sx >> 8;
            if (sx_q8 < 0) sx_q8 = 0;
            if (sx_q8 > max_x_q8) sx_q8 = max_x_q8;
            int32_t x0 = sx_q8 >> 8, fx = sx_q8 & 255;
            int32_t x1 = (x0 + 1 < (int32_t)sw) ? (x0 + 1) : x0;
            int32_t wx0 = 256 - fx;
            uint8_t r00, g00, b00, r01, g01, b01, r10, g10, b10, r11, g11, b11;
            rgb565_to_rgb8(row0[x0], &r00, &g00, &b00);
            rgb565_to_rgb8(row0[x1], &r01, &g01, &b01);
            rgb565_to_rgb8(row1[x0], &r10, &g10, &b10);
            rgb565_to_rgb8(row1[x1], &r11, &g11, &b11);
            int32_t rt = (int32_t)r00 * wx0 + (int32_t)r01 * fx;
            int32_t rb = (int32_t)r10 * wx0 + (int32_t)r11 * fx;
            int32_t gt = (int32_t)g00 * wx0 + (int32_t)g01 * fx;
            int32_t gb = (int32_t)g10 * wx0 + (int32_t)g11 * fx;
            int32_t bt = (int32_t)b00 * wx0 + (int32_t)b01 * fx;
            int32_t bb = (int32_t)b10 * wx0 + (int32_t)b11 * fx;
            uint8_t *o = rgba + ((uint32_t)py * cw + (uint32_t)px) * 4u;
            o[0] = (uint8_t)((rt * wy0 + rb * fy + 32768) >> 16);
            o[1] = (uint8_t)((gt * wy0 + gb * fy + 32768) >> 16);
            o[2] = (uint8_t)((bt * wy0 + bb * fy + 32768) >> 16);
            o[3] = 255u;
        }
    }
}

static P0_UX_AIEXT_SEC const char *p0_dir_err_text(uint32_t err) {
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

/* Photo registration guide */
P0_UX_P0_SEC void z8_p0_guide_render_rgba(uint8_t *rgba, uint32_t cw, uint32_t ch,
                                           uint32_t cue, uint32_t target_1based) {
    if (!rgba || cw < 128u || ch < 128u) return;

    /* Keep the subject clear. The guide still covers half the short axis. */
    p0_cfill(rgba,cw,ch,0,0,cw,ch,0,0,0,96);
    int side=((cw<ch?cw:ch)/2u)&~1u;
    int bx=(cw-side)/2, by=(ch-side)/2;
    int ready=cue==P0_READY;
    uint8_t fr=ready?40:255,fg=ready?236:255,fb=ready?112:255;
    p0_cfill(rgba,cw,ch,bx,by,side,side,0,0,0,0);
    int arm=side/4, radius=side/9;
    for(int i=0;i<4;i++) {
        int x=i&1?bx+side-arm:bx, y=i&2?by+side-arm:by;
        p0_cfill(rgba,cw,ch,x,i&2?by+side-4:by,arm,4,fr,fg,fb,255);
        p0_cfill(rgba,cw,ch,i&1?bx+side-4:bx,y,4,arm,fr,fg,fb,255);
    }
    z8_face_corners(rgba,cw,ch,bx,by,side,side,radius,4,ready?0x28ec7060u:0xffffff60u);
    const char *hint = ready ? P0_F20_GUIDE_HINT_READY :
        cue==P0_MULTI ? P0_F20_AIM_MULTI : cue==P0_SMALL ? P0_F20_AIM_SMALL :
        cue==P0_LARGE ? P0_F20_AIM_LARGE : cue==P0_STEADY ? P0_F20_AIM_HOLD : P0_F20_GUIDE_HINT_AIM;
    /* What is being registered, the next step and the way out in one stock box
     * below the frame. The key guide needs its own line on a narrow canvas. */
    int bw=(int)cw-24<648 ? (int)cw-24 : 648, l=((int)cw-bw)/2, r=l+bw;
    int titled=ch>=440, narrow=cw<ch, bh=56+48*(titled+narrow), t=(int)ch-8-bh, y=t+28;
    z8_face_box(rgba,cw,ch,l,t,r,t+bh,204);
    if(titled) {
        if(target_1based>=1u && target_1based<=8u) {
            char name[24];
            z8_face_person(name,target_1based,0);
            z8_face_line(rgba,cw,ch,r-22-z8_face_width(name,Z8_FACE_EM),r,y,name,Z8_FACE_EM,0xbfbfbf);
            z8_face_line(rgba,cw,ch,l+22,r-22,y,P0_F20_ACT_ADD_SAMPLE,Z8_FACE_EM,0xbfbfbf);
        } else z8_face_line(rgba,cw,ch,l+22,r-22,y,P0_F20_AIM_TITLE,Z8_FACE_EM,0xbfbfbf);
        y+=48;
    }
    int right=z8_face_hint(rgba,cw,ch,r-12,t+bh-28,Z8_FACE_ICON_MENU,P0_F20_DIR_BTN_CANCEL);
    z8_face_line(rgba,cw,ch,l+22,narrow ? r-22 : right,y,hint,Z8_FACE_EM,0xffffff);
}

/* Square photo with an optional caption below. */
static P0_UX_AIEXT_SEC void p0_dir_photo(uint8_t *rgba,uint32_t cw,uint32_t ch,int x,int y,int side,
                                         const uint16_t *photo,uint32_t pw,uint32_t ph,const char *caption) {
    z8_face_fill(rgba,cw,ch,x,y,side,side,0x222222);
    if(photo) p0_cblit_rgb565(rgba,cw,ch,photo,pw,ph,x,y,side,side);
    else z8_face_line(rgba,cw,ch,x+(side-z8_face_width(P0_F20_NO_PHOTO,30))/2,x+side,y+side/2,P0_F20_NO_PHOTO,30,0x888888);
    z8_face_line(rgba,cw,ch,x+(side-z8_face_width(caption,30))/2,x+side,y+side+22,caption,30,0xbfbfbf);
}

/* Every step after the shot, for the camera and the album. The question with the
 * photos is the stock list popup. The other steps are the stock message box.
 * OK takes the action on the right, MENU leaves. Nothing outside is painted. */
P0_UX_AIEXT_SEC void z8_p0_direct_confirm_render_rgba(uint8_t           *rgba,
                                                    uint32_t           cw,
                                                    uint32_t           ch,
                                                    uint32_t           phase,
                                                    uint32_t           err,
                                                    uint32_t           person_1based,
                                                    uint32_t           flags,
                                                    const uint16_t    *portrait,
                                                    uint16_t           pw,
                                                    uint16_t           ph,
                                                    const Z8FaceVault *vault) {
    if (!rgba || cw < 240u || ch < 240u) return;
    memset(rgba, 0, cw * ch * 4u);

    uint32_t target=(flags>>4u)&15u;
    uint32_t pnum=(target>=1 && target<=8) ? target : person_1based;
    int from_album=(flags & Z8_P0_DIR_FLAG_FROM_ALBUM)!=0u;
    char name[24]="";
    if(pnum>=1u && pnum<=8u) z8_face_person(name,pnum,0);

    if (phase==Z8_P0_DIR_EXTRACTING) {
        z8_face_dialog(rgba,cw,ch,Z8_FACE_DLG_FACE,P0_F20_DIR_EXTRACTING,"",
                       Z8_FACE_ICON_MENU,P0_F20_DIR_BTN_CANCEL,0,"");
        return;
    }
    if (phase==Z8_P0_DIR_SAVING) {
        z8_face_dialog(rgba,cw,ch,Z8_FACE_DLG_FACE,P0_F20_DIR_SAVING,"",0,"",0,"");
        return;
    }
    if (phase==Z8_P0_DIR_DONE) {
        int more=(flags & Z8_P0_DIR_FLAG_BATCH_CONT)!=0u;
        uint32_t count=(flags>>1u)&7u;
        InspStr saved;
        istr_init(&saved);
        istr_cat(&saved,P0_F20_DIR_SAVED_TO);
        istr_cat(&saved,name);
        char samples[]=P0_F20_SAMPLES " 0/4";
        samples[sizeof(samples)-4]+=(char)(count>4u?4u:count);
        z8_face_dialog(rgba,cw,ch,Z8_FACE_DLG_DONE,saved.buf,count ? samples : "",Z8_FACE_ICON_OK,
                       !more ? P0_F20_DIR_BTN_CLOSE : from_album ? P0_F20_DIR_BTN_NEXT_ALBUM : P0_F20_DIR_BTN_NEXT_SHOT,
                       Z8_FACE_ICON_MENU,more ? P0_F20_DIR_BTN_FINISH : "");
        return;
    }
    if (phase!=Z8_P0_DIR_CONFIRM) {
        /* The album has no retake action. */
        z8_face_dialog(rgba,cw,ch,Z8_FACE_DLG_ERROR,p0_dir_err_text(err),
                       err==PBF_DUP ? name : !from_album && err==PBF_NOFACE ? P0_F20_RETRY : "",Z8_FACE_ICON_OK,
                       from_album ? P0_F20_DIR_BTN_CLOSE : P0_F20_DIR_BTN_RESHOOT,
                       Z8_FACE_ICON_MENU,from_album ? "" : P0_F20_DIR_BTN_CLOSE);
        return;
    }

    int known=(flags & Z8_P0_DIR_FLAG_AUTO_SUPP)!=0u, adding=known || (target>=1u && target<=8u);
    int bw=cw>=608u ? (cw>=648u ? 648 : (int)cw) : (int)cw-8, bh=cw<ch ? 472 : ch>=472u ? 472 : (int)ch;
    int l=((int)cw-bw)/2, t=((int)ch-bh)/2, r=l+bw, foot=t+bh-32;
    z8_face_box(rgba,cw,ch,l,t,r,t+bh,255);
    int edge=r-16;
    if(adding) {
        edge-=z8_face_width(name,Z8_FACE_EM);
        z8_face_line(rgba,cw,ch,edge,r,t+28,name,Z8_FACE_EM,0xbfbfbf);
    }
    z8_face_line(rgba,cw,ch,l+14,edge-10,t+28,known ? P0_F20_DIR_KNOWN : adding ? P0_F20_ACT_ADD_SAMPLE : P0_F20_DIR_ASK_NEW,
                 Z8_FACE_EM,0xffffff);
    int top=t+60, space=foot-28-top;
    if(!(portrait && pw>=16u && pw<=160u && ph>=16u && ph<=160u)) portrait=0;
    if(!adding) {
        int side=space>280 ? 280 : space;
        p0_dir_photo(rgba,cw,ch,(int)(cw-(uint32_t)side)/2,top+(space-side)/2,side,portrait,pw,ph,"");
    } else {
        /* The stored photo beside the new one, for manual and automatic matches. */
        int side=space-44, gap=24;
        if(side>(bw-28-gap)/2) side=(bw-28-gap)/2;
        if(side>240) side=240;
        int y=top+(space-44-side)/2, x=((int)cw-gap)/2-side;
        const uint16_t *base=0;
        uint32_t pose=(flags>>8u)&3u;
        if(vault && vault->hdr.magic==Z8_FACE_VAULT_MAGIC && pnum>=1u && pnum<=8u) {
            base=vault->entries[pnum-1u][pose].meta.valid ? vault->entries[pnum-1u][pose].rgb565
                                                         : p0_core_thumb(vault,pnum-1u);
        }
        p0_dir_photo(rgba,cw,ch,x,y,side,base,Z8_FACE_THUMB_W,Z8_FACE_THUMB_H,P0_F20_DIR_CAP_BASE);
        p0_dir_photo(rgba,cw,ch,x+side+gap,y,side,portrait,pw,ph,P0_F20_DIR_CAP_NEW);
    }
    int right=z8_face_hint(rgba,cw,ch,r-12,foot,Z8_FACE_ICON_OK,adding ? P0_F20_DIR_BTN_ADD : P0_F20_DIR_TITLE_NEW);
    z8_face_hint(rgba,cw,ch,right,foot,Z8_FACE_ICON_MENU,P0_F20_DIR_BTN_CANCEL);
}

#if defined(__aarch64__) && !defined(V71R7_HOST_TEST) && !defined(Z8_FACEPRIO_HOST_TEST) && !defined(Z8_ENROLL_HOST_TEST)
static uint8_t *p0_ensure_shared_canvas(uint32_t *cap_out) {
    volatile Z8FaceVaultCtrl *c = z8_face_vault_ctrl();
    if (__atomic_load_n(&c->magic, __ATOMIC_ACQUIRE) != Z8_FACE_VAULT_CTRL_MAGIC) {
        c = z8_face_vault_ctrl_ensure_init();
    }
    const uint32_t need = (uint32_t)sizeof(Z8InspSceneImage) + P0_CANVAS_BYTES;
    uintptr_t buf_va = (uintptr_t)__atomic_load_n(&c->insp_heap_buf_va, __ATOMIC_ACQUIRE);
    if (buf_va == 0u) {
        void *p = ((void *(*)(uint32_t, uint32_t))(uintptr_t)UINT64_C(0x40D2C408))(need, 0u);
        if (!p) return (uint8_t *)0;
        buf_va = (uintptr_t)p;
        __atomic_store_n(&c->insp_heap_buf_va, (uint64_t)buf_va, __ATOMIC_RELEASE);
    }
    if (cap_out) *cap_out = need;
    return (uint8_t *)buf_va;
}

P0_UX_DIR_SEC int z8_p0_guide_compose_scene_img(uint32_t status, uint32_t vw, uint32_t vh,
                                                uint8_t **data_out, uint32_t *cap_out,
                                                uint32_t *bytes_out) {
    if (!data_out || !cap_out || !bytes_out || !vw || !vh) return 0;
    uint32_t cap = 0u;
    uint8_t *buf = p0_ensure_shared_canvas(&cap);
    if (!buf) return 0;

    uint32_t cw = 720u, ch = 480u;
    p0_pick_full_canvas(vw, vh, &cw, &ch);
    uint32_t img_bytes = cw * ch * 4u;
    if ((uint32_t)sizeof(Z8InspSceneImage) + img_bytes > cap) return 0;

    Z8InspSceneImage im = {
        cw, ch, cw * 4u, 1u /* FX_SCENE_RGBA8 */, (uint32_t)sizeof(Z8InspSceneImage), 0u
    };
    memcpy(buf, &im, sizeof(im));
    z8_p0_guide_render_rgba(buf + sizeof(im), cw, ch, status & 15u, (status >> 4u) & 0xFu);

    *data_out  = buf;
    *cap_out   = cap;
    *bytes_out = (uint32_t)sizeof(im) + img_bytes;
    return 1;
}

P0_UX_AIEXT_SEC int z8_p0_direct_confirm_compose_scene_img(uint32_t status, uint32_t vw, uint32_t vh,
                                                         uint8_t **data_out, uint32_t *cap_out,
                                                         uint32_t *bytes_out) {
    (void)status;
    if (!data_out || !cap_out || !bytes_out || !vw || !vh) return 0;
    if (!z8_p0_direct_is_active()) return 0;
    uint32_t cap = 0u;
    uint8_t *buf = p0_ensure_shared_canvas(&cap);
    if (!buf) return 0;

    uint32_t cw = 720u, ch = 480u;
    p0_pick_full_canvas(vw, vh, &cw, &ch);
    uint32_t img_bytes = cw * ch * 4u;
    if ((uint32_t)sizeof(Z8InspSceneImage) + img_bytes > cap) return 0;

    const volatile Z8FaceP0GridState *gv = z8_p0_grid_view();
    uint32_t phase  = __atomic_load_n(&gv->dir_c2.direct_phase, __ATOMIC_ACQUIRE);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    uint32_t err    = gv->dir_c2.direct_err;
    uint32_t person = gv->dir_c2.person_1based;
    uint32_t flags  = gv->dir_c2.flags;
    uint64_t pva    = __atomic_load_n(&gv->dir_c2.portrait_va, __ATOMIC_ACQUIRE);
    uint16_t pw     = gv->dir_c2.portrait_w;
    uint16_t ph     = gv->dir_c2.portrait_h;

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

    const volatile Z8FaceVaultCtrl *vc = z8_face_vault_ctrl();
    const Z8FaceVault *vault = (__atomic_load_n(&vc->magic, __ATOMIC_ACQUIRE) == Z8_FACE_VAULT_CTRL_MAGIC)
                             ? (const Z8FaceVault *)(uintptr_t)__atomic_load_n(&vc->vault_ptr_va, __ATOMIC_ACQUIRE)
                             : (const Z8FaceVault *)0;

    Z8InspSceneImage im = {
        cw, ch, cw * 4u, 1u /* FX_SCENE_RGBA8 */, (uint32_t)sizeof(Z8InspSceneImage), 0u
    };
    memcpy(buf, &im, sizeof(im));
    z8_p0_direct_confirm_render_rgba(buf + sizeof(im), cw, ch,
                                     phase, err, person, flags,
                                     portrait, pw, ph, vault);

    *data_out  = buf;
    *cap_out   = cap;
    *bytes_out = (uint32_t)sizeof(im) + img_bytes;
    return 1;
}
#else
P0_UX_DIR_SEC int z8_p0_guide_compose_scene_img(uint32_t status, uint32_t vw, uint32_t vh,
                                                uint8_t **d, uint32_t *c, uint32_t *b) {
    (void)status; (void)vw; (void)vh; (void)d; (void)c; (void)b;
    return 0;
}
P0_UX_AIEXT_SEC int z8_p0_direct_confirm_compose_scene_img(uint32_t status, uint32_t vw, uint32_t vh,
                                                         uint8_t **d, uint32_t *c, uint32_t *b) {
    (void)status; (void)vw; (void)vh; (void)d; (void)c; (void)b;
    return 0;
}
#endif
