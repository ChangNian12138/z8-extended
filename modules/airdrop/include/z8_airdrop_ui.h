/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Nikon Z8 Dual-Screen AirDrop Playback UI Renderer & Input Router (z8_airdrop_ui.h).
 *
 * Supports BOTH Z8 outputs cleanly:
 *   1) Rear LCD (1024x682 physical / 720x480 shared OpenVG menu/overlay plane):
 *      touch hit-testing on AirDrop shortcut above the photo data, 4 Mac peer rows, and
 *      Cancel / Send / Close buttons with exact 1024x682 -> 720x480 mapping.
 *   2) EVF (1280x960 physical / 720x480 logical plane, touch strictly disabled)
 *      & Physical Buttons: parameterized Z8 C3.11 D-pad (Up/Down/Left/Right),
 *      OK to pick/confirm, MENU/Back to cancel/close. Tap AirDrop on the
 *      rear monitor to open before switching to EVF.
 *
 * Dual rendering backends behind Z8AdCanvas:
 *   (a) OpenVG (vgClear / vgDrawPath / vgSetPixels) via Z8AdVgProfile
 *       (layout-compatible with Z8 C3.11 FxNativeDisplayProfile, zero FP regs)
 *   (b) Pure RGBA8888 software canvas for host visual snapshot verification
 */
#ifndef Z8_AIRDROP_UI_H
#define Z8_AIRDROP_UI_H

#include "z8_airdrop_state.h"
#include "../../../core/include/z8_confirm_panel.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Canonical 720x480 logical UI layout boxes (exact 3:2 aspect ratio) */
/* Leave the stock quality, dimensions and file information unobscured. */
#define Z8_AD_PILL_L        602
#define Z8_AD_PILL_T        344
#define Z8_AD_PILL_R        662
#define Z8_AD_PILL_B        404
/* Receiver list: the stock playback i-menu popup (pages 0x584 and 0x5C1).
 * Rows repeat every 82 LCD lines, which is 57 2/3 logical units. */
#define Z8_AD_LIST_L         36
#define Z8_AD_LIST_T          4
#define Z8_AD_LIST_R        684
#define Z8_AD_LIST_B        476
#define Z8_AD_ROW_L          39
#define Z8_AD_ROW_R         669
#define Z8_AD_ROW_TOP(i)    (65 + ((int)(i)+1)*173/3) /* The first slot holds the file name. */
#define Z8_AD_ROW_TEXT_L     45
#define Z8_AD_LIST_HINT_R   673
#define Z8_AD_LIST_HINT_Y   446
#define Z8_AD_ROW_H          56
/* Every other state: the stock translucent playback dialog (page 0x5CA). */
#define Z8_AD_DLG_L         120
#define Z8_AD_DLG_R         600
#define Z8_AD_DLG_TEXT_L    142
#define Z8_AD_DLG_TEXT_R    590
#define Z8_AD_DLG_LINE       48
#define Z8_AD_DLG_H(lines)  (117 + (lines)*Z8_AD_DLG_LINE)
#define Z8_AD_TEXT_EM        37
/* Boxed key guides. The affirmative guide is equally wide in every language. */
#define Z8_AD_HINT_H         47
#define Z8_AD_HINT_SPLIT    460
#define Z8_AD_HINT_BACK_L   300
#define Z8_AD_HINT_ONE_L    400
#define Z8_AD_LIVE_L         47
#define Z8_AD_LIVE_W        134
#define Z8_AD_KEY_LIVE_TOGGLE 0x281u

/* Touch gesture codes matching Nikon EXPEED 7 touch dispatcher */
#define Z8_AD_TOUCH_GESTURE_TAP_DOWN  1u
#define Z8_AD_TOUCH_GESTURE_CANCEL    9u

/* Abstract 2D canvas interface */
typedef struct Z8AdCanvasOps {
    void (*begin_frame)(void *ctx, uint32_t clear_rgba, int keep_backdrop);
    void (*fill_rect)(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgba);
    void (*blit_rgba)(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h,
                      const uint8_t *rgba_pixels, int32_t stride_bytes);
    void (*end_frame)(void *ctx);
} Z8AdCanvasOps;

typedef struct Z8AdViewport {
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
} Z8AdViewport;

typedef struct Z8AdCanvas {
    void                 *ctx;
    const Z8AdCanvasOps  *ops;
    uint32_t              width;
    uint32_t              height;
    Z8AdViewport          viewport;      /* Active 3:2 drawable area on target */
    uint32_t              language;      /* Nikon language ID, English fallback */
    int                   keep_backdrop; /* 1 = preserve underlying photo frame */
} Z8AdCanvas;

/* Backend B: Pure RGBA8888 software canvas */
typedef struct Z8AdRgbaCanvas {
    uint8_t  *pixels;       /* R,G,B,A bytes (width * height * 4) */
    uint32_t  width;
    uint32_t  height;
    uint32_t  stride_bytes;
    uint32_t  rects_drawn;
    uint32_t  blits_drawn;
} Z8AdRgbaCanvas;

void z8_ad_canvas_init_rgba(Z8AdCanvas *out_canvas,
                            Z8AdRgbaCanvas *state,
                            uint8_t *rgba_buf,
                            uint32_t width,
                            uint32_t height,
                            uint32_t target,
                            int keep_backdrop);

/*
 * Backend A: Nikon Z8 C3.11 OpenVG display adapter.
 * Field layout matches FxNativeDisplayProfile OpenVG & helper pointers so a
 * caller can populate directly from pb_native_display_profile / fx_native_display_profile.
 */
typedef struct Z8AdVgProfile {
    uintptr_t native_rgba_float_conversion; /* void (*)(uint32_t rgba, void *out_f4) */
    uintptr_t vgGetError;                   /* uint32_t (*)(void) */
    uintptr_t vgSeti;                       /* void (*)(uint32_t, int32_t) */
    uintptr_t vgSetfv;                      /* void (*)(uint32_t, int32_t, const void *) */
    uintptr_t vgGeti;                       /* uint32_t (*)(uint32_t) */
    uintptr_t vgSetParameteri;              /* void (*)(uint32_t, uint32_t, int32_t) */
    uintptr_t vgSetParameterfv;             /* void (*)(uint32_t, uint32_t, int32_t, const void *) */
    uintptr_t vgClear;                      /* void (*)(int32_t, int32_t, int32_t, int32_t) */
    uintptr_t vgCreatePath;                 /* int32_t fmt, uint32_t dt, ... via thunk or fn */
    uintptr_t vgClearPath;                  /* void (*)(uint32_t, uint32_t) */
    uintptr_t vgDestroyPath;                /* void (*)(uint32_t) */
    uintptr_t vgAppendPathData;             /* void (*)(uint32_t, int32_t, const uint8_t *, const void *) */
    uintptr_t vgDrawPath;                   /* void (*)(uint32_t, uint32_t) */
    uintptr_t vgCreatePaint;                /* uint32_t (*)(void) */
    uintptr_t vgDestroyPaint;               /* void (*)(uint32_t) */
    uintptr_t vgSetPaint;                   /* void (*)(uint32_t, uint32_t) */
    uintptr_t vgGetPaint;                   /* uint32_t (*)(uint32_t) */
    uintptr_t vgCreateImage;                /* uint32_t (*)(uint32_t, int32_t, int32_t, uint32_t) */
    uintptr_t vgDestroyImage;               /* void (*)(uint32_t) */
    uintptr_t vgImageSubData;               /* void (*)(uint32_t, const void *, int32_t, uint32_t, int32_t, int32_t, int32_t, int32_t) */
    uintptr_t vgSetPixels;                  /* void (*)(int32_t, int32_t, uint32_t, int32_t, int32_t, int32_t, int32_t) */
    uint32_t (*create_path_hook)(uintptr_t vg_create_path_fn);
} Z8AdVgProfile;

#define Z8_AD_VG_BATCH_RECTS 64u

typedef struct Z8AdVgCanvas {
    const Z8AdVgProfile *profile;
    uint32_t             width;
    uint32_t             height;
    uint32_t             backdrop_image; /* Optional saved OpenVG backdrop handle */
    uint32_t             batch_rgba;
    uint32_t             batch_count;
    uint8_t              segments[Z8_AD_VG_BATCH_RECTS * 5u];
    uint32_t             coords[Z8_AD_VG_BATCH_RECTS * 8u];
    /* Diagnostics / leak-gate counters */
    uint32_t             paths_created;
    uint32_t             paths_destroyed;
    uint32_t             paints_created;
    uint32_t             paints_destroyed;
    uint32_t             images_created;
    uint32_t             images_destroyed;
    uint32_t             draws_submitted;
    uint32_t             last_vg_error;
} Z8AdVgCanvas;

void z8_ad_canvas_init_openvg(Z8AdCanvas *out_canvas,
                              Z8AdVgCanvas *state,
                              const Z8AdVgProfile *profile,
                              uint32_t width,
                              uint32_t height,
                              uint32_t target,
                              uint32_t backdrop_image,
                              int keep_backdrop);

/* Dual-screen geometry & coordinate mapping */
void z8_airdrop_ui_default_viewport(uint32_t target,
                                    uint32_t canvas_w,
                                    uint32_t canvas_h,
                                    Z8AdViewport *out_vp);

int z8_airdrop_ui_map_touch_to_logical(uint32_t target,
                                       int32_t touch_x,
                                       int32_t touch_y,
                                       uint32_t touch_space_w,
                                       uint32_t touch_space_h,
                                       int32_t *out_lx,
                                       int32_t *out_ly);

/* Output switch (e.g. Eye Sensor LCD <-> EVF) */
void z8_airdrop_ui_set_output(Z8AirDropSession *sess,
                              uint32_t target,
                              uint32_t new_epoch);

/* Size class of the overlay. A change uncovers photo that must be repainted. */
uint32_t z8_airdrop_ui_shape(const Z8AirDropSession *sess);

/* Input routing: returns 1 if event consumed by AirDrop UI, 0 to pass to stock */
int z8_airdrop_ui_touch(Z8AirDropSession *sess,
                        uint32_t event_epoch,
                        uint32_t down,
                        uint32_t gesture,
                        int32_t touch_x,
                        int32_t touch_y,
                        uint32_t touch_space_w,
                        uint32_t touch_space_h);

int z8_airdrop_ui_key(Z8AirDropSession *sess, uint32_t key_code);

/* Render current AirDrop UI overlay (shortcut when closed, modal dialog when open) */
void z8_airdrop_ui_render(const Z8AirDropSession *sess, Z8AdCanvas *canvas);

/* 5x7 monochrome ASCII glyph bitmap query (row 0..6, bits [4:0]) */
uint8_t z8_airdrop_glyph_5x7(char ch, uint32_t row);

#ifdef __cplusplus
}
#endif

#endif /* Z8_AIRDROP_UI_H */
