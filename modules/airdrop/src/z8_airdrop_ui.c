/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Nikon Z8 Dual-Screen AirDrop Playback UI Renderer & Input Router (z8_airdrop_ui.c).
 *
 * Freestanding C11 (-ffreestanding -fno-builtin -mgeneral-regs-only):
 *   - Zero .data, zero .bss, zero floating-point registers!
 *   - Supports Rear LCD (1024x682 physical / 720x480 logical, touch enabled)
 *     and EVF (1280x960 physical / 720x480 logical, touch disabled + physical
 *     D-pad navigation).
 *   - Dual backends:
 *       (a) OpenVG (vgClear / vgDrawPath / vgSetPixels) via Z8AdVgProfile
 *       (b) Pure RGBA8888 software canvas
 */
#include "z8_airdrop_ui.h"

#include "labels.h"

#define BLACK   0x000000FFu
#define WHITE   0xFFFFFFFFu
#define GRAY(v) (((v)*0x01010100u) | 255u)
#define ROW     GRAY(Z8_PANEL_ROW)
#define SILVER  0xBFBFBFFFu
#define RED     0xF04749FFu
#define GLASS   0x000000CCu  /* The photo stays visible at one fifth, as in stock. */
#define PRESSED GRAY(80)
#define YELLOW  ((Z8_PANEL_YELLOW_R<<24) | (Z8_PANEL_YELLOW_G<<16) | (Z8_PANEL_YELLOW_B<<8) | 255u)

/* ---- Clean-room 5x7 ASCII glyph table in .rodata (0 B .data/.bss) ---- */
static const uint8_t k_ad_glyph_5x7[95][7] = {
    /* ' ' */ { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
    /* '!' */ { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 },
    /* '"' */ { 0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00 },
    /* '#' */ { 0x0A, 0x1F, 0x0A, 0x0A, 0x1F, 0x0A, 0x00 },
    /* '$' */ { 0x04, 0x0F, 0x14, 0x0E, 0x05, 0x1E, 0x04 },
    /* '%' */ { 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03 },
    /* '&' */ { 0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D },
    /* '\''*/ { 0x04, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 },
    /* '(' */ { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 },
    /* ')' */ { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 },
    /* '*' */ { 0x00, 0x0A, 0x04, 0x1F, 0x04, 0x0A, 0x00 },
    /* '+' */ { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 },
    /* ',' */ { 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x08 },
    /* '-' */ { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 },
    /* '.' */ { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C },
    /* '/' */ { 0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10 },
    /* '0' */ { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E },
    /* '1' */ { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },
    /* '2' */ { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F },
    /* '3' */ { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E },
    /* '4' */ { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 },
    /* '5' */ { 0x1F, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x1E },
    /* '6' */ { 0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E },
    /* '7' */ { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },
    /* '8' */ { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },
    /* '9' */ { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E },
    /* ':' */ { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00 },
    /* ';' */ { 0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x08 },
    /* '<' */ { 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 },
    /* '=' */ { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 },
    /* '>' */ { 0x10, 0x08, 0x04, 0x02, 0x04, 0x08, 0x10 },
    /* '?' */ { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04 },
    /* '@' */ { 0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0E },
    /* 'A' */ { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 },
    /* 'B' */ { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E },
    /* 'C' */ { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E },
    /* 'D' */ { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E },
    /* 'E' */ { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F },
    /* 'F' */ { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 },
    /* 'G' */ { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F },
    /* 'H' */ { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 },
    /* 'I' */ { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E },
    /* 'J' */ { 0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C },
    /* 'K' */ { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 },
    /* 'L' */ { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F },
    /* 'M' */ { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 },
    /* 'N' */ { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 },
    /* 'O' */ { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },
    /* 'P' */ { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 },
    /* 'Q' */ { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D },
    /* 'R' */ { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 },
    /* 'S' */ { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E },
    /* 'T' */ { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 },
    /* 'U' */ { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },
    /* 'V' */ { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 },
    /* 'W' */ { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A },
    /* 'X' */ { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 },
    /* 'Y' */ { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 },
    /* 'Z' */ { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F },
    /* '[' */ { 0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E },
    /* '\\'*/ { 0x10, 0x08, 0x08, 0x04, 0x02, 0x02, 0x01 },
    /* ']' */ { 0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E },
    /* '^' */ { 0x04, 0x0A, 0x11, 0x00, 0x00, 0x00, 0x00 },
    /* '_' */ { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F },
    /* '`' */ { 0x08, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 },
    /* 'a' */ { 0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F },
    /* 'b' */ { 0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x1E },
    /* 'c' */ { 0x00, 0x00, 0x0E, 0x10, 0x10, 0x11, 0x0E },
    /* 'd' */ { 0x01, 0x01, 0x0D, 0x13, 0x11, 0x11, 0x0F },
    /* 'e' */ { 0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E },
    /* 'f' */ { 0x06, 0x09, 0x08, 0x1C, 0x08, 0x08, 0x08 },
    /* 'g' */ { 0x00, 0x0F, 0x11, 0x11, 0x0F, 0x01, 0x0E },
    /* 'h' */ { 0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x11 },
    /* 'i' */ { 0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E },
    /* 'j' */ { 0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0C },
    /* 'k' */ { 0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12 },
    /* 'l' */ { 0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E },
    /* 'm' */ { 0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11 },
    /* 'n' */ { 0x00, 0x00, 0x16, 0x19, 0x11, 0x11, 0x11 },
    /* 'o' */ { 0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E },
    /* 'p' */ { 0x00, 0x00, 0x1E, 0x11, 0x1E, 0x10, 0x10 },
    /* 'q' */ { 0x00, 0x00, 0x0F, 0x11, 0x0F, 0x01, 0x01 },
    /* 'r' */ { 0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10 },
    /* 's' */ { 0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E },
    /* 't' */ { 0x08, 0x08, 0x1C, 0x08, 0x08, 0x09, 0x06 },
    /* 'u' */ { 0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D },
    /* 'v' */ { 0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04 },
    /* 'w' */ { 0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A },
    /* 'x' */ { 0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11 },
    /* 'y' */ { 0x00, 0x00, 0x11, 0x11, 0x0F, 0x01, 0x0E },
    /* 'z' */ { 0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F },
    /* '{' */ { 0x02, 0x04, 0x04, 0x08, 0x04, 0x04, 0x02 },
    /* '|' */ { 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 },
    /* '}' */ { 0x08, 0x04, 0x04, 0x02, 0x04, 0x04, 0x08 },
    /* '~' */ { 0x00, 0x00, 0x08, 0x15, 0x02, 0x00, 0x00 }
};

uint8_t z8_airdrop_glyph_5x7(char ch, uint32_t row)
{
    uint32_t code = (uint8_t)ch;
    if (row >= 7u) return 0u;
    if (code < 0x20u || code > 0x7Eu) code = (uint32_t)'?';
    return k_ad_glyph_5x7[code - 0x20u][row];
}

static void ui_memzero(void *dst, size_t n)
{
    uint8_t *p = (uint8_t *)dst;
    for (size_t i = 0u; i < n; ++i) p[i] = 0u;
}

/* ---- Backend B: Pure RGBA8888 Software Canvas ---- */

static void rgba_begin_frame(void *ctx, uint32_t clear_rgba, int keep_backdrop)
{
    Z8AdRgbaCanvas *c = (Z8AdRgbaCanvas *)ctx;
    if (!c || !c->pixels || keep_backdrop) return;
    uint8_t r = (uint8_t)((clear_rgba >> 24) & 0xFFu);
    uint8_t g = (uint8_t)((clear_rgba >> 16) & 0xFFu);
    uint8_t b = (uint8_t)((clear_rgba >> 8) & 0xFFu);
    uint8_t a = (uint8_t)(clear_rgba & 0xFFu);
    for (uint32_t y = 0u; y < c->height; ++y) {
        uint8_t *row = c->pixels + y * c->stride_bytes;
        for (uint32_t x = 0u; x < c->width; ++x) {
            row[x * 4u + 0u] = r;
            row[x * 4u + 1u] = g;
            row[x * 4u + 2u] = b;
            row[x * 4u + 3u] = a;
        }
    }
}

static void rgba_fill_rect(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgba)
{
    Z8AdRgbaCanvas *c = (Z8AdRgbaCanvas *)ctx;
    if (!c || !c->pixels || w <= 0 || h <= 0) return;

    int32_t x0 = (x < 0) ? 0 : x;
    int32_t y0 = (y < 0) ? 0 : y;
    int32_t x1 = ((x + w) > (int32_t)c->width) ? (int32_t)c->width : (x + w);
    int32_t y1 = ((y + h) > (int32_t)c->height) ? (int32_t)c->height : (y + h);
    if (x1 <= x0 || y1 <= y0) return;

    uint32_t sr = (rgba >> 24) & 0xFFu;
    uint32_t sg = (rgba >> 16) & 0xFFu;
    uint32_t sb = (rgba >> 8) & 0xFFu;
    uint32_t sa = rgba & 0xFFu;
    if (sa == 0u) return;

    ++c->rects_drawn;
    for (int32_t py = y0; py < y1; ++py) {
        uint8_t *row = c->pixels + (uint32_t)py * c->stride_bytes;
        if (sa == 255u) {
            for (int32_t px = x0; px < x1; ++px) {
                uint8_t *p = row + (uint32_t)px * 4u;
                p[0] = (uint8_t)sr;
                p[1] = (uint8_t)sg;
                p[2] = (uint8_t)sb;
                p[3] = 255u;
            }
        } else {
            uint32_t inv = 255u - sa;
            for (int32_t px = x0; px < x1; ++px) {
                uint8_t *p = row + (uint32_t)px * 4u;
                p[0] = (uint8_t)((sr * sa + (uint32_t)p[0] * inv + 127u) / 255u);
                p[1] = (uint8_t)((sg * sa + (uint32_t)p[1] * inv + 127u) / 255u);
                p[2] = (uint8_t)((sb * sa + (uint32_t)p[2] * inv + 127u) / 255u);
                p[3] = 255u;
            }
        }
    }
}

static void rgba_blit(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h,
                      const uint8_t *src_rgba, int32_t src_stride)
{
    Z8AdRgbaCanvas *c = (Z8AdRgbaCanvas *)ctx;
    if (!c || !c->pixels || !src_rgba || w <= 0 || h <= 0 || src_stride < w * 4) return;

    ++c->blits_drawn;
    for (int32_t sy = 0; sy < h; ++sy) {
        int32_t dy = y + sy;
        if (dy < 0 || dy >= (int32_t)c->height) continue;
        uint8_t *drow = c->pixels + (uint32_t)dy * c->stride_bytes;
        const uint8_t *srow = src_rgba + (uint32_t)sy * (uint32_t)src_stride;
        for (int32_t sx = 0; sx < w; ++sx) {
            int32_t dx = x + sx;
            if (dx < 0 || dx >= (int32_t)c->width) continue;
            const uint8_t *sp = srow + (uint32_t)sx * 4u;
            uint32_t sa = sp[3];
            if (!sa) continue;
            uint8_t *dp = drow + (uint32_t)dx * 4u;
            if (sa == 255u) {
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255u;
            } else {
                uint32_t inv = 255u - sa;
                dp[0] = (uint8_t)(((uint32_t)sp[0] * sa + (uint32_t)dp[0] * inv + 127u) / 255u);
                dp[1] = (uint8_t)(((uint32_t)sp[1] * sa + (uint32_t)dp[1] * inv + 127u) / 255u);
                dp[2] = (uint8_t)(((uint32_t)sp[2] * sa + (uint32_t)dp[2] * inv + 127u) / 255u);
                dp[3] = 255u;
            }
        }
    }
}

static void rgba_end_frame(void *ctx)
{
    (void)ctx;
}

static const Z8AdCanvasOps k_rgba_canvas_ops = {
    .begin_frame = rgba_begin_frame,
    .fill_rect   = rgba_fill_rect,
    .blit_rgba   = rgba_blit,
    .end_frame   = rgba_end_frame
};

void z8_ad_canvas_init_rgba(Z8AdCanvas *out_canvas,
                            Z8AdRgbaCanvas *state,
                            uint8_t *rgba_buf,
                            uint32_t width,
                            uint32_t height,
                            uint32_t target,
                            int keep_backdrop)
{
    if (!out_canvas || !state) return;
    ui_memzero(state, sizeof(*state));
    state->pixels       = rgba_buf;
    state->width        = width;
    state->height       = height;
    state->stride_bytes = width * 4u;

    out_canvas->ctx           = state;
    out_canvas->ops           = &k_rgba_canvas_ops;
    out_canvas->width         = width;
    out_canvas->height        = height;
    out_canvas->language      = 1u;
    out_canvas->keep_backdrop = keep_backdrop;
    z8_airdrop_ui_default_viewport(target, width, height, &out_canvas->viewport);
}

/* ---- Backend A: Nikon Z8 C3.11 OpenVG Display Adapter (zero FP registers!) ---- */

#define VG_FN(p, member, type) ((type)(uintptr_t)((p)->member))

/* Exact integer -> IEEE-754 float32 bits without using AArch64 FP registers */
static uint32_t vg_u32_to_f32_bits(uint32_t v)
{
    if (v == 0u) return 0u;
    uint32_t exp = 31u - (uint32_t)__builtin_clz(v);
    uint32_t man = (exp <= 23u) ? (v << (23u - exp)) : (v >> (exp - 23u));
    return ((127u + exp) << 23) | (man & 0x7FFFFFu);
}

/* Exact u8/255.0f -> IEEE-754 float32 bits using pure integer math */
static uint32_t vg_norm_u8_to_f32_bits(uint32_t c)
{
    if (c == 0u) return 0u;
    if (c >= 255u) return 0x3F800000u; /* 1.0f */
    /* Fixed-point Q31: q = round((c << 31) / 255) */
    uint64_t num = ((uint64_t)c << 31) + 127ull;
    uint32_t q   = (uint32_t)(num / 255ull); /* q in (0, 2^31) */
    uint32_t lz  = (uint32_t)__builtin_clz(q);
    /* Most significant bit is at bit (31 - lz), representing 2^(-(lz)) */
    uint32_t exp = 127u - lz;
    uint32_t shifted = q << lz; /* MSB at bit 31 */
    uint32_t man = (shifted >> 8) & 0x7FFFFFu;
    if ((shifted & 0x80u) != 0u && ((shifted & 0x7Fu) != 0u || (man & 1u) != 0u)) {
        ++man;
        if (man == 0x800000u) {
            man = 0u;
            ++exp;
        }
    }
    return (exp << 23) | man;
}

static void vg_rgba_to_f32_4(const Z8AdVgProfile *prof, uint32_t rgba, uint32_t out_f4[4])
{
    if (prof && prof->native_rgba_float_conversion) {
        VG_FN(prof, native_rgba_float_conversion, void (*)(uint32_t, void *))(rgba, out_f4);
        return;
    }
    out_f4[0] = vg_norm_u8_to_f32_bits((rgba >> 24) & 0xFFu);
    out_f4[1] = vg_norm_u8_to_f32_bits((rgba >> 16) & 0xFFu);
    out_f4[2] = vg_norm_u8_to_f32_bits((rgba >> 8) & 0xFFu);
    out_f4[3] = vg_norm_u8_to_f32_bits(rgba & 0xFFu);
}

static uint32_t vg_create_path_safe(const Z8AdVgProfile *p)
{
    if (!p) return 0u;
    if (p->create_path_hook) {
        return p->create_path_hook(p->vgCreatePath);
    }
    if (!p->vgCreatePath) return 0u;
    /* VG_PATH_FORMAT_STANDARD=0, VG_PATH_DATATYPE_F=3, scale=1.0f(0x3f800000), bias=0 */
    typedef uint32_t (*vg_cp_int_fn)(int32_t, int32_t, uint32_t, uint32_t, int32_t, int32_t, uint32_t);
    return VG_FN(p, vgCreatePath, vg_cp_int_fn)(0, 3, 0x3F800000u, 0u, 0, 0, 0xFFFu);
}

static void vg_flush_batch(Z8AdVgCanvas *vc)
{
    if (!vc || !vc->profile || vc->batch_count == 0u) return;
    const Z8AdVgProfile *p = vc->profile;

    uint32_t prev_paint = p->vgGetPaint
                        ? VG_FN(p, vgGetPaint, uint32_t (*)(uint32_t))(2u)
                        : 0u;
    uint32_t path  = vg_create_path_safe(p);
    uint32_t paint = p->vgCreatePaint
                   ? VG_FN(p, vgCreatePaint, uint32_t (*)(void))()
                   : 0u;
    if (path)  ++vc->paths_created;
    if (paint) ++vc->paints_created;

    if (path && paint) {
        uint32_t rgba_f[4];
        vg_rgba_to_f32_4(p, vc->batch_rgba, rgba_f);
        if (p->vgSetParameteri) {
            VG_FN(p, vgSetParameteri, void (*)(uint32_t, uint32_t, int32_t))(paint, 0x1A00u, 0x1B00);
        }
        if (p->vgSetParameterfv) {
            VG_FN(p, vgSetParameterfv, void (*)(uint32_t, uint32_t, int32_t, const void *))(paint, 0x1A01u, 4, rgba_f);
        }
        if (p->vgSetPaint) {
            VG_FN(p, vgSetPaint, void (*)(uint32_t, uint32_t))(paint, 2u);
        }
        if (p->vgAppendPathData) {
            VG_FN(p, vgAppendPathData, void (*)(uint32_t, int32_t, const uint8_t *, const void *))
                (path, (int32_t)(vc->batch_count * 5u), vc->segments, vc->coords);
        }
        if (p->vgDrawPath) {
            VG_FN(p, vgDrawPath, void (*)(uint32_t, uint32_t))(path, 2u); /* VG_FILL_PATH */
            ++vc->draws_submitted;
        }
        if (p->vgClearPath) {
            VG_FN(p, vgClearPath, void (*)(uint32_t, uint32_t))(path, 0xFFFu);
        }
        if (p->vgSetPaint) {
            VG_FN(p, vgSetPaint, void (*)(uint32_t, uint32_t))(prev_paint, 2u);
        }
    }

    if (path && p->vgDestroyPath) {
        VG_FN(p, vgDestroyPath, void (*)(uint32_t))(path);
        ++vc->paths_destroyed;
    }
    if (paint && p->vgDestroyPaint) {
        VG_FN(p, vgDestroyPaint, void (*)(uint32_t))(paint);
        ++vc->paints_destroyed;
    }
    if (p->vgGetError) {
        vc->last_vg_error = VG_FN(p, vgGetError, uint32_t (*)(void))();
    }
    vc->batch_count = 0u;
}

static void vg_begin_frame(void *ctx, uint32_t clear_rgba, int keep_backdrop)
{
    Z8AdVgCanvas *vc = (Z8AdVgCanvas *)ctx;
    if (!vc || !vc->profile) return;
    vc->batch_count = 0u;
    const Z8AdVgProfile *p = vc->profile;

    if (keep_backdrop) {
        if (vc->backdrop_image != 0u && p->vgSetPixels) {
            uint32_t sc = p->vgGeti ? VG_FN(p, vgGeti, uint32_t (*)(uint32_t))(0x1131u) : 0u;
            if (p->vgSeti) VG_FN(p, vgSeti, void (*)(uint32_t, int32_t))(0x1131u, 0);
            VG_FN(p, vgSetPixels, void (*)(int32_t, int32_t, uint32_t, int32_t, int32_t, int32_t, int32_t))
                (0, 0, vc->backdrop_image, 0, 0, (int32_t)vc->width, (int32_t)vc->height);
            if (p->vgSeti) VG_FN(p, vgSeti, void (*)(uint32_t, int32_t))(0x1131u, (int32_t)sc);
        }
        return;
    }

    if (p->vgSetfv) {
        uint32_t clr[4];
        vg_rgba_to_f32_4(p, clear_rgba, clr);
        VG_FN(p, vgSetfv, void (*)(uint32_t, int32_t, const void *))(0x1121u, 4, clr); /* VG_CLEAR_COLOR */
    }
    if (p->vgClear) {
        VG_FN(p, vgClear, void (*)(int32_t, int32_t, int32_t, int32_t))
            (0, 0, (int32_t)vc->width, (int32_t)vc->height);
    }
}

static void vg_fill_rect(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgba)
{
    Z8AdVgCanvas *vc = (Z8AdVgCanvas *)ctx;
    if (!vc || !vc->profile || w <= 0 || h <= 0 || (rgba & 0xFFu) == 0u) return;

    int32_t x0 = (x < 0) ? 0 : x;
    int32_t y0 = (y < 0) ? 0 : y;
    int32_t x1 = ((x + w) > (int32_t)vc->width) ? (int32_t)vc->width : (x + w);
    int32_t y1 = ((y + h) > (int32_t)vc->height) ? (int32_t)vc->height : (y + h);
    if (x1 <= x0 || y1 <= y0) return;

    if (vc->batch_count > 0u && vc->batch_rgba != rgba) {
        vg_flush_batch(vc);
    }
    vc->batch_rgba = rgba;

    /* OpenVG uses bottom-up surface coordinates: flip Y cleanly */
    uint32_t left   = (uint32_t)x0;
    uint32_t right  = (uint32_t)x1;
    uint32_t top    = vc->height - (uint32_t)y0;
    uint32_t bottom = vc->height - (uint32_t)y1;

    uint32_t idx = vc->batch_count;
    uint8_t *seg = vc->segments + idx * 5u;
    seg[0] = 2u; /* VG_MOVE_TO_ABS */
    seg[1] = 4u; /* VG_LINE_TO_ABS */
    seg[2] = 4u;
    seg[3] = 4u;
    seg[4] = 0u; /* VG_CLOSE_PATH */

    uint32_t *crd = vc->coords + idx * 8u;
    crd[0] = vg_u32_to_f32_bits(left);
    crd[1] = vg_u32_to_f32_bits(bottom);
    crd[2] = vg_u32_to_f32_bits(right);
    crd[3] = vg_u32_to_f32_bits(bottom);
    crd[4] = vg_u32_to_f32_bits(right);
    crd[5] = vg_u32_to_f32_bits(top);
    crd[6] = vg_u32_to_f32_bits(left);
    crd[7] = vg_u32_to_f32_bits(top);

    ++vc->batch_count;
    if (vc->batch_count >= Z8_AD_VG_BATCH_RECTS) {
        vg_flush_batch(vc);
    }
}

static void vg_blit_rgba(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h,
                         const uint8_t *rgba_pixels, int32_t stride_bytes)
{
    Z8AdVgCanvas *vc = (Z8AdVgCanvas *)ctx;
    if (!vc || !vc->profile || !rgba_pixels || w <= 0 || h <= 0) return;
    vg_flush_batch(vc);

    const Z8AdVgProfile *p = vc->profile;
    if (!p->vgCreateImage || !p->vgImageSubData || !p->vgSetPixels || !p->vgDestroyImage) {
        return;
    }
    uint32_t img = VG_FN(p, vgCreateImage, uint32_t (*)(uint32_t, int32_t, int32_t, uint32_t))
        (193u, w, h, 1u); /* sABGR_8888 (RGBA bytes on LE) */
    if (!img) return;
    ++vc->images_created;

    const uint8_t *last_row = rgba_pixels + (uint32_t)(h - 1) * (uint32_t)stride_bytes;
    VG_FN(p, vgImageSubData, void (*)(uint32_t, const void *, int32_t, uint32_t, int32_t, int32_t, int32_t, int32_t))
        (img, last_row, -stride_bytes, 193u, 0, 0, w, h);

    int32_t vg_y = (int32_t)vc->height - (y + h);
    VG_FN(p, vgSetPixels, void (*)(int32_t, int32_t, uint32_t, int32_t, int32_t, int32_t, int32_t))
        (x, vg_y, img, 0, 0, w, h);

    VG_FN(p, vgDestroyImage, void (*)(uint32_t))(img);
    ++vc->images_destroyed;
}

static void vg_end_frame(void *ctx)
{
    vg_flush_batch((Z8AdVgCanvas *)ctx);
}

static const Z8AdCanvasOps k_vg_canvas_ops = {
    .begin_frame = vg_begin_frame,
    .fill_rect   = vg_fill_rect,
    .blit_rgba   = vg_blit_rgba,
    .end_frame   = vg_end_frame
};

void z8_ad_canvas_init_openvg(Z8AdCanvas *out_canvas,
                              Z8AdVgCanvas *state,
                              const Z8AdVgProfile *profile,
                              uint32_t width,
                              uint32_t height,
                              uint32_t target,
                              uint32_t backdrop_image,
                              int keep_backdrop)
{
    if (!out_canvas || !state) return;
    ui_memzero(state, sizeof(*state));
    state->profile        = profile;
    state->width          = width;
    state->height         = height;
    state->backdrop_image = backdrop_image;

    out_canvas->ctx           = state;
    out_canvas->ops           = &k_vg_canvas_ops;
    out_canvas->width         = width;
    out_canvas->height        = height;
    out_canvas->language      = 1u;
    out_canvas->keep_backdrop = keep_backdrop;
    z8_airdrop_ui_default_viewport(target, width, height, &out_canvas->viewport);
}

/* ---- Z8 Dual-Screen Viewport & Touch Coordinate Mapping ---- */

void z8_airdrop_ui_default_viewport(uint32_t target,
                                    uint32_t canvas_w,
                                    uint32_t canvas_h,
                                    Z8AdViewport *out_vp)
{
    if (!out_vp) return;
    /* Playback overlays use the 3:2 photo region of a full 1280x960 EVF frame
     * per ui-output.zh-CN.md; shared 720x480 plane and LCD 1024x682 use full plane. */
    if (target == Z8_AD_TARGET_EVF &&
        canvas_w == Z8_AD_EVF_PHYS_W && canvas_h == Z8_AD_EVF_PHYS_H) {
        out_vp->x = (int32_t)Z8_AD_EVF_PHOTO_X;
        out_vp->y = (int32_t)Z8_AD_EVF_PHOTO_Y;
        out_vp->w = (int32_t)Z8_AD_EVF_PHOTO_W;
        out_vp->h = (int32_t)Z8_AD_EVF_PHOTO_H;
        return;
    }
    out_vp->x = 0;
    out_vp->y = 0;
    out_vp->w = (int32_t)canvas_w;
    out_vp->h = (int32_t)canvas_h;
}

int z8_airdrop_ui_map_touch_to_logical(uint32_t target,
                                       int32_t touch_x,
                                       int32_t touch_y,
                                       uint32_t touch_space_w,
                                       uint32_t touch_space_h,
                                       int32_t *out_lx,
                                       int32_t *out_ly)
{
    /* Direct touch is available ONLY on Rear LCD; EVF disables touch! */
    if (target != Z8_AD_TARGET_LCD || !out_lx || !out_ly) return 0;
    uint32_t sw = touch_space_w ? touch_space_w : Z8_AD_LCD_PHYS_W;
    uint32_t sh = touch_space_h ? touch_space_h : Z8_AD_LCD_PHYS_H;
    if (touch_x < 0 || touch_y < 0 ||
        (uint32_t)touch_x >= sw || (uint32_t)touch_y >= sh) {
        return 0;
    }
    /* Exact inverse of floor(logical * extent / logical_size) from z8_output.c */
    *out_lx = (int32_t)((((uint32_t)touch_x + 1u) * Z8_AD_LOGICAL_W - 1u) / sw);
    *out_ly = (int32_t)((((uint32_t)touch_y + 1u) * Z8_AD_LOGICAL_H - 1u) / sh);
    return 1;
}

void z8_airdrop_ui_set_output(Z8AirDropSession *sess,
                              uint32_t target,
                              uint32_t new_epoch)
{
    if (!sess || !sess->initialized) return;
    if (target > Z8_AD_TARGET_EVF) return;
    __atomic_store_n(&sess->output_target, target, __ATOMIC_RELEASE);
    sess->output_epoch      = new_epoch ? new_epoch : (sess->output_epoch + 1u);
    __atomic_store_n(&sess->touch_press_token, 0u, __ATOMIC_RELEASE); /* Cancel any in-flight touch across LCD->EVF switch */
    if (sess->hal.request_ui_redraw) {
        sess->hal.request_ui_redraw(sess->hal.ctx);
    }
}

/* ---- Hit-testing in canonical 720x480 logical space ---- */

/* Hit-test ID 14 = header LIVE/STILL format badge toggle */
#define UI_HIT_LIVE_BADGE 14u

static unsigned peer_count(const Z8AirDropSession *s)
{
    unsigned n = __atomic_load_n(&s->peer_cnt, __ATOMIC_ACQUIRE);
    return n > Z8_AD_MAX_PEERS ? Z8_AD_MAX_PEERS : n;
}

#define UI_HIT_BACK 13u
#define UI_HIT_OK 12u

/* A drag can move focus but cannot activate a row or re-arm a button. */
#define UI_DRAG 0x100u
#define UI_DISARMED 0x200u

static unsigned press_id(unsigned state, unsigned hit)
{
    return 16u + state*16u + hit;
}

static void touch_feedback(Z8AirDropSession *s)
{
    if (s->hal.request_ui_redraw) s->hal.request_ui_redraw(s->hal.ctx);
}

static enum AdLabel status_text(uint32_t stage)
{
    switch (stage) {
    case Z8_AD_STAGE_DRAIN: return AD_FINISH;
    case Z8_AD_STAGE_LOAD_TMO: return AD_TIMEOUT;
    case Z8_AD_STAGE_ERR_NO_PAYLOAD:
    case Z8_AD_STAGE_ERR_CRC:
    case Z8_AD_STAGE_ERR_HDR:
    case Z8_AD_STAGE_ERR_PLACEHOLDER: return AD_PAYLOAD;
    case Z8_AD_STAGE_ERR_WIFI_NOT_RDY:
    case Z8_AD_STAGE_ERR_NOWLAN: return AD_WIFI;
    case Z8_AD_STAGE_SCANNING: return AD_SEARCH;
    default: return stage >= Z8_AD_STAGE_ERR_TASK ? AD_UNAVAILABLE : AD_START;
    }
}

static enum AdLabel ui_status(const Z8AirDropSession *s)
{
    return status_text(__atomic_load_n(&s->stage, __ATOMIC_ACQUIRE));
}

static int status_failed(enum AdLabel status)
{
    return status != AD_START && status != AD_SEARCH && status != AD_FINISH;
}

/* 0 = closed, 1 = receiver list, otherwise a dialog with (shape - 1) lines. */
uint32_t z8_airdrop_ui_shape(const Z8AirDropSession *s)
{
    if (!s) return 0u;
    switch (__atomic_load_n(&s->core.state, __ATOMIC_ACQUIRE)) {
    case Z8_AD_UI_OFF: return 0u;
    case Z8_AD_UI_PICK:
        if (peer_count(s)) return 1u;
        return ui_status(s) == AD_SEARCH || ui_status(s) == AD_PAYLOAD ? 3u : 2u;
    case Z8_AD_UI_SEND: return 4u;
    default: return 3u;
    }
}

typedef struct { int l, t, r, b, hint_r, hint_y, live_l, live_w; } UiBox;

static UiBox ui_box(uint32_t shape)
{
    if (shape == 1u) return (UiBox){Z8_AD_LIST_L, Z8_AD_LIST_T, Z8_AD_LIST_R, Z8_AD_LIST_B,
                                   Z8_AD_LIST_HINT_R, Z8_AD_LIST_HINT_Y, Z8_AD_LIVE_L, 208};
    int h = Z8_AD_DLG_H((int)shape - 1), t = 239 - h/2;
    return (UiBox){Z8_AD_DLG_L, t, Z8_AD_DLG_R, t+h, Z8_AD_DLG_R-5, t+h-26, Z8_AD_DLG_L+6,
                   Z8_AD_LIVE_W};
}

static uint32_t ui_hit_dialog(const Z8AirDropSession *s, int32_t lx, int32_t ly)
{
    unsigned state = s->core.state;
    uint32_t shape = z8_airdrop_ui_shape(s);
    UiBox d = ui_box(shape);
    if (lx < d.l || lx >= d.r || ly < d.t || ly >= d.b) return 15u;
    if (ly >= d.hint_y - Z8_AD_HINT_H/2 && ly <= d.hint_y + Z8_AD_HINT_H/2) {
        if ((state == Z8_AD_UI_PICK || state == Z8_AD_UI_ASK) &&
            s->live.kind != Z8_AD_LIVE_NONE && lx >= d.live_l && lx < d.live_l + d.live_w)
            return UI_HIT_LIVE_BADGE;
        if (lx >= d.hint_r) return 15u;
        if (state == Z8_AD_UI_ASK)
            return lx >= Z8_AD_HINT_SPLIT ? UI_HIT_OK : lx >= Z8_AD_HINT_BACK_L ? UI_HIT_BACK : 15u;
        if (lx < Z8_AD_HINT_ONE_L) return 15u;
        return state == Z8_AD_UI_PICK ? Z8_AD_MAX_PEERS : 0u;
    }
    if (shape == 1u && lx >= Z8_AD_ROW_L && lx < Z8_AD_ROW_R)
        for (unsigned i = 0; i < peer_count(s); ++i)
            if (ly >= Z8_AD_ROW_TOP(i) && ly < Z8_AD_ROW_TOP(i) + Z8_AD_ROW_H) return i;
    return 15u;
}

static int ui_hit_share_pill(int32_t lx, int32_t ly)
{
    return (lx >= Z8_AD_PILL_L && lx < Z8_AD_PILL_R &&
            ly >= Z8_AD_PILL_T && ly < Z8_AD_PILL_B) ? 1 : 0;
}

int z8_airdrop_ui_touch(Z8AirDropSession *sess,
                        uint32_t event_epoch,
                        uint32_t down,
                        uint32_t gesture,
                        int32_t touch_x,
                        int32_t touch_y,
                        uint32_t touch_space_w,
                        uint32_t touch_space_h)
{
    if (!sess || !sess->initialized) return 0;

    /* Sync display target if HAL provides live target probe */
    uint32_t cur_tgt = __atomic_load_n(&sess->output_target, __ATOMIC_ACQUIRE);
    if (sess->hal.get_active_display_target) {
        uint32_t live_tgt = sess->hal.get_active_display_target(sess->hal.ctx);
        if (live_tgt != cur_tgt) {
            z8_airdrop_ui_set_output(sess, live_tgt, sess->output_epoch + 1u);
            cur_tgt = live_tgt;
        }
    }

    /* EVF strictly disables touch; stale-epoch touches are dropped */
    if (cur_tgt != Z8_AD_TARGET_LCD ||
        (event_epoch != 0u && event_epoch != sess->output_epoch)) {
        __atomic_store_n(&sess->touch_press_token, 0u, __ATOMIC_RELEASE);
        return z8_airdrop_is_open(sess) ? 1 : 0;
    }

    int32_t lx = -1, ly = -1;
    int in_bounds = z8_airdrop_ui_map_touch_to_logical(cur_tgt,
                                                       touch_x, touch_y,
                                                       touch_space_w, touch_space_h,
                                                       &lx, &ly);

    if (z8_airdrop_is_open(sess)) {
        unsigned token = __atomic_load_n(&sess->touch_press_token, __ATOMIC_ACQUIRE);
        unsigned state = __atomic_load_n(&sess->core.state, __ATOMIC_ACQUIRE);
        unsigned hit = in_bounds ? ui_hit_dialog(sess, lx, ly) : 15u;
        unsigned id = press_id(state, hit);
        if (gesture == Z8_AD_TOUCH_GESTURE_CANCEL || !down) {
            __atomic_store_n(&sess->touch_press_token, 0u, __ATOMIC_RELEASE);
            if (gesture != Z8_AD_TOUCH_GESTURE_CANCEL && hit < 15u && token == id) {
                if (hit == UI_HIT_BACK) z8_airdrop_back(sess);
                else if (hit == UI_HIT_OK) z8_airdrop_activate_item(sess, 1u); /* Send */
                else if (hit == UI_HIT_LIVE_BADGE) (void)z8_airdrop_toggle_live_mode(sess);
                else z8_airdrop_activate_item(sess, hit);
            } else if (token) touch_feedback(sess);
            return 1;
        }
        if (!token && gesture == Z8_AD_TOUCH_GESTURE_TAP_DOWN) {
            __atomic_store_n(&sess->touch_press_token, id, __ATOMIC_RELEASE);
            if (state == Z8_AD_UI_PICK && hit < peer_count(sess))
                sess->core.focus = (uint8_t)hit;
            touch_feedback(sess);
        } else if (token && token != id && token != UI_DISARMED) {
            if (state == Z8_AD_UI_PICK &&
                (token == UI_DRAG || (token >= press_id(state, 0) &&
                 token < press_id(state, Z8_AD_MAX_PEERS))) &&
                lx >= Z8_AD_ROW_L && lx < Z8_AD_ROW_R &&
                ly >= Z8_AD_ROW_TOP(0) && ly < Z8_AD_ROW_TOP(Z8_AD_MAX_PEERS)) {
                __atomic_store_n(&sess->touch_press_token, UI_DRAG, __ATOMIC_RELEASE);
                if (hit < peer_count(sess)) sess->core.focus = (uint8_t)hit;
            } else __atomic_store_n(&sess->touch_press_token, UI_DISARMED, __ATOMIC_RELEASE);
            touch_feedback(sess);
        }
        return 1;
    }

    /* Hit-test the shortcut above the stock playback footer. */
    uint32_t tok = __atomic_load_n(&sess->touch_press_token, __ATOMIC_ACQUIRE);
    if (!tok && down && gesture == Z8_AD_TOUCH_GESTURE_TAP_DOWN) {
        if (!in_bounds || !ui_hit_share_pill(lx, ly)) {
            return 0;
        }
        Z8AdPbItem item;
        ui_memzero(&item, sizeof(item));
        if (!sess->hal.get_playback_item ||
            sess->hal.get_playback_item(sess->hal.ctx, &item) != 0 ||
            !z8_airdrop_can_open_item(sess, &item)) {
            return 0;
        }
        __atomic_store_n(&sess->touch_press_token, 1u, __ATOMIC_RELEASE);
        touch_feedback(sess);
        return 1;
    }

    if (tok != 0u) {
        if (!down || gesture == Z8_AD_TOUCH_GESTURE_CANCEL) {
            __atomic_store_n(&sess->touch_press_token, 0u, __ATOMIC_RELEASE);
            if (tok == 1u && gesture != Z8_AD_TOUCH_GESTURE_CANCEL &&
                in_bounds && ui_hit_share_pill(lx, ly)) {
                (void)z8_airdrop_open(sess);
            }
            touch_feedback(sess);
        } else if (!in_bounds || !ui_hit_share_pill(lx, ly)) {
            __atomic_store_n(&sess->touch_press_token, UI_DISARMED, __ATOMIC_RELEASE);
            touch_feedback(sess);
        }
        return 1;
    }

    return 0;
}

/* ---- Z8 D-Pad, OK, MENU/Back Router ---- */

int z8_airdrop_ui_key(Z8AirDropSession *sess, uint32_t key_code)
{
    if (!sess || !sess->initialized) return 0;
    const Z8AdKeyMap *km = &sess->hal.keymap;

    if (!z8_airdrop_is_open(sess)) return 0;

    /* Only the open dialog owns the navigation and touch notifications.
     * Leave the remapped zoom event 0x2CB to stock even on confirmation. */
    if (key_code == 0x279u || key_code == 0x303u || key_code == 0x3bbu ||
        key_code == km->touch_tap_event ||
        (key_code >= km->touch_notify_lo && key_code <= km->touch_notify_hi)) return 1;
    if (key_code == 0x29du) key_code = km->up;
    else if (key_code == 0x29eu) key_code = km->down;
    else if (key_code == 0x2a0u) key_code = km->left;
    else if (key_code == 0x29fu) key_code = km->right;

    if (key_code == Z8_AD_KEY_LIVE_TOGGLE &&
        sess->live.kind != Z8_AD_LIVE_NONE &&
        (sess->core.state == Z8_AD_UI_PICK || sess->core.state == Z8_AD_UI_ASK)) {
        /* Changing the attachment invalidates any pending tap on Send. */
        sess->touch_press_token = 0u;
        return z8_airdrop_toggle_live_mode(sess);
    }

    int is_up    = (key_code == km->up);
    int is_down  = (key_code == km->down);
    int is_left  = (key_code == km->left);
    int is_right = (key_code == km->right);
    int is_ok    = (key_code == km->ok_primary) ||
                   (km->ok_alt != 0u && key_code == km->ok_alt) ||
                   (km->ok_decoded != 0u && key_code == km->ok_decoded);
    int is_back  = (key_code == km->back_menu) ||
                   (km->cancel_alt != 0u && key_code == km->cancel_alt);

    Z8AdCore *c = &sess->core;

    /* Keep the touch selection stable until release, including on Send. */
    if (sess->touch_press_token && (is_up || is_down || is_left || is_right)) return 1;
    if (c->state == Z8_AD_UI_PICK && (is_left || is_right)) {
        if (is_left) z8_airdrop_back(sess);
        else if (c->focus < peer_count(sess)) z8_airdrop_activate_item(sess, c->focus);
        return 1;
    }
    if (c->state == Z8_AD_UI_PICK && (is_up || is_down)) {
        uint32_t count = peer_count(sess);
        if (!count) return 1;
        if (c->focus >= count) c->focus = 0u;
        else if (is_up) c->focus = (uint8_t)(c->focus ? c->focus - 1u : count - 1u);
        else c->focus = (uint8_t)(c->focus + 1u < count ? c->focus + 1u : 0u);
        if (sess->hal.request_ui_redraw) sess->hal.request_ui_redraw(sess->hal.ctx);
        return 1;
    }

    if (is_up || is_down || is_left || is_right) return 1;
    if (is_ok) {
        /* OK does only what the key guide on screen says. MENU stops a transfer. */
        if (sess->touch_press_token) return 1;
        if (c->state == Z8_AD_UI_PICK) {
            if (c->focus < peer_count(sess)) z8_airdrop_activate_item(sess, c->focus);
            else if (!peer_count(sess) && status_failed(ui_status(sess)))
                z8_airdrop_activate_item(sess, Z8_AD_MAX_PEERS);
        } else if (c->state == Z8_AD_UI_ASK) {
            /* A held or repeated OK from the list must not confirm as well. */
            if (!sess->hal.now_us || sess->hal.now_us(sess->hal.ctx) - sess->confirm_t0 >=
                Z8_AD_BOUNCE_GUARD_US) z8_airdrop_activate_item(sess, 1u);
        } else if (c->state == Z8_AD_UI_END) {
            z8_airdrop_activate_item(sess, 0u);
        }
        return 1;
    }
    if (is_back) {
        z8_airdrop_back(sess);
        return 1;
    }

    return 0;
}

/* ---- Logical-to-Canvas Scaled Primitives & Typography ---- */

static int32_t map_lx(const Z8AdViewport *vp, int32_t lx)
{
    return vp->x + (lx * vp->w) / (int32_t)Z8_AD_LOGICAL_W;
}

static int32_t map_ly(const Z8AdViewport *vp, int32_t ly)
{
    return vp->y + (ly * vp->h) / (int32_t)Z8_AD_LOGICAL_H;
}

static void draw_lrect(Z8AdCanvas *cv, int32_t lx0, int32_t ly0, int32_t lx1, int32_t ly1, uint32_t rgba)
{
    if (!cv || !cv->ops || !cv->ops->fill_rect || lx1 <= lx0 || ly1 <= ly0) return;
    int32_t x0 = map_lx(&cv->viewport, lx0);
    int32_t y0 = map_ly(&cv->viewport, ly0);
    int32_t x1 = map_lx(&cv->viewport, lx1);
    int32_t y1 = map_ly(&cv->viewport, ly1);
    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;
    cv->ops->fill_rect(cv->ctx, x0, y0, x1 - x0, y1 - y0, rgba);
}

static void ui_format_percent(uint32_t pct, char out[8])
{
    if (pct > 100u) pct = 100u;
    uint32_t i = 0u;
    if (pct == 100u) {
        out[i++] = '1'; out[i++] = '0'; out[i++] = '0';
    } else if (pct >= 10u) {
        out[i++] = (char)('0' + (pct / 10u));
        out[i++] = (char)('0' + (pct % 10u));
    } else {
        out[i++] = (char)('0' + pct);
    }
    out[i++] = '%';
    out[i]   = '\0';
}

/* The stock language IDs match the ones in the setup menu. */
static const char *label(const Z8AdCanvas *cv, enum AdLabel id)
{
    unsigned lang = cv->language;
    return ad_labels[id][lang == 8 ? 1 : lang == 9 ? 2 : lang == 0 ? 3 : 0];
}

/* Only show phases published for the active request. Unknown or partial
 * companion messages never imply that the receiver accepted a photo. */
static int ui_detail_is(const char *text, const char *expected)
{
    for (unsigned i = 0; i < 17; ++i) {
        if (text[i] != expected[i]) return 0;
        if (!expected[i]) return 1;
    }
    return 0;
}

static const char *ui_transfer_line(const Z8AdCanvas *cv, const Z8AirDropSession *s, char out[32])
{
    const Z8AdCore *c = &s->core;
    int current = c->live && c->req.id == c->live && !c->cancel;
    if (c->state == Z8_AD_UI_WAIT) {
        if (current) {
            if (ui_detail_is(s->err_detail, "LIVE CONNECT")) return label(cv, AD_CONNECTING);
            if (ui_detail_is(s->err_detail, "SYNTH LIVE")) return label(cv, AD_COMPOSING);
            if (ui_detail_is(s->err_detail, "ASK WRITE")) return label(cv, AD_REQUESTING);
            if (ui_detail_is(s->err_detail, "ASK WAIT HDR") ||
                s->hal.backend_mode == Z8_AD_BACKEND_SIM) return label(cv, AD_WAIT);
        }
        return label(cv, AD_PREPARING);
    }
    if (c->state != Z8_AD_UI_SEND || !current || !c->req.size) return label(cv, AD_SENDING);
    if (ui_detail_is(s->err_detail, "UPLOAD REPLY")) return label(cv, AD_RECEIPT);

    /* Hide the byte counter when rounded amounts coincide or exceed the
     * three-digit field. A byte count alone cannot signal completion. */
    if (c->sent >= c->req.size || c->req.size >= 1000ull * 1048576ull) return label(cv, AD_SENDING);
    uint32_t s_tenths = (uint32_t)((c->sent * 10ull + 524288ull) / 1048576ull);
    uint32_t t_tenths = (uint32_t)((c->req.size * 10ull + 524288ull) / 1048576ull);
    if (s_tenths == t_tenths || t_tenths >= 10000u) return label(cv, AD_SENDING);
    uint32_t i = 0u;

    uint32_t sw = s_tenths / 10u, sf = s_tenths % 10u;
    if (sw >= 100u) out[i++] = (char)('0' + (sw / 100u) % 10u);
    if (sw >= 10u)  out[i++] = (char)('0' + (sw / 10u) % 10u);
    out[i++] = (char)('0' + (sw % 10u));
    out[i++] = '.';
    out[i++] = (char)('0' + sf);

    out[i++] = ' '; out[i++] = '/'; out[i++] = ' ';

    uint32_t tw = t_tenths / 10u, tf = t_tenths % 10u;
    if (tw >= 100u) out[i++] = (char)('0' + (tw / 100u) % 10u);
    if (tw >= 10u)  out[i++] = (char)('0' + (tw / 10u) % 10u);
    out[i++] = (char)('0' + (tw % 10u));
    out[i++] = '.';
    out[i++] = (char)('0' + tf);
    out[i++] = ' '; out[i++] = 'M'; out[i++] = 'i'; out[i++] = 'B';
    out[i] = '\0';
    return out;
}

#ifdef Z8_AD_HIF
#define HIF_DRAW
#define HIF_COLS 80
#define HIF_ROWS 16
#include "../../../core/include/z8_hif_raster.h"
typedef struct {
    uint16_t code;
    uint8_t advance, contours;
    const uint8_t *record;
} AdGlyph;
#include "airdrop_hif.h"
#else
typedef struct {
    uint16_t code, offset;
    uint8_t advance;
    int8_t left, top;
    uint8_t width, height;
} AdGlyph;
#include "airdrop_font.inc"
#endif

/* Playback item names and receiver names are ASCII. The static labels use BMP UTF-8. */
static const AdGlyph *next_glyph(const char **text)
{
    const unsigned char *p = (const unsigned char *)*text;
    unsigned cp = *p++;
    if (cp >= 128u) {
        if (cp >= 0xe0u && cp <= 0xefu && (p[0] & 192u) == 128u && (p[1] & 192u) == 128u) {
            cp = ((cp & 15u) << 12) | ((p[0] & 63u) << 6) | (p[1] & 63u);
            p += 2;
        } else if (cp >= 0xc2u && cp <= 0xdfu && (p[0] & 192u) == 128u) {
            cp = ((cp & 31u) << 6) | (*p++ & 63u);
        } else {
            cp = '?';
        }
    }
    *text = (const char *)p;
    if (cp >= 32 && cp < 127) return &ad_glyphs[cp - 32];
    unsigned lo = 95u, hi = sizeof ad_glyphs / sizeof *ad_glyphs;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2u;
        if (ad_glyphs[mid].code == cp) return &ad_glyphs[mid];
        if (ad_glyphs[mid].code < cp) lo = mid + 1u;
        else hi = mid;
    }
    return &ad_glyphs['?' - 32];
}

static uint32_t text_blend(uint32_t fg, uint32_t bg, uint32_t part)
{
    if ((bg & 255u) != 255u) return (fg & ~255u) | part; /* Over the dimmed photo. */
    uint32_t out = 255u;
    for (unsigned shift = 8; shift <= 24; shift += 8) {
        uint32_t f = (fg >> shift) & 255u, b = (bg >> shift) & 255u;
        out |= ((f * part + b * (255u - part) + 127u) / 255u) << shift;
    }
    return out;
}

/* Alpha masks are sampled at physical pixel centers in Q8. Only the
 * bundled font is packed (four 2-bit samples per byte). Stock masks stay L8. */
static unsigned sample(const uint8_t *row, unsigned x, int packed)
{
    return packed ? ((row[x/4] >> (2*(x%4))) & 3u)*85u : row[x];
}

static void mask(Z8AdCanvas *cv, int left, int top, int w, int h,
                 const uint8_t *data, int sw, int sh, int packed, uint32_t fg, uint32_t bg)
{
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return;
    int stride = packed ? (sw+3)/4 : sw;
    int step_x = (sw*256 + w/2)/w;
    for (int j = 0; j < h; ++j) {
        int v = (2*j+1)*128*sh/h-128;
        if (v < 0) v = 0;
        int y = v/256, fy = v%256;
        const uint8_t *a = data + y*stride;
        const uint8_t *b = y+1 < sh ? a+stride : a;
        unsigned last = 0;
        int start = 0;
        for (int i = 0; i <= w; ++i) {
            unsigned alpha = 0;
            if (i < w) {
                int u = (i*step_x + step_x/2)-128;
                if (u < 0) u = 0;
                if (u > (sw-1)*256) u = (sw-1)*256;
                int x = u/256, fx = u%256, next = x+1 < sw ? x+1 : x;
                unsigned up = sample(a,x,packed)*(256-fx) + sample(a,next,packed)*fx;
                unsigned dn = sample(b,x,packed)*(256-fx) + sample(b,next,packed)*fx;
                alpha = (up*(256-fy) + dn*fy + 32768u) >> 16;
            }
            if (alpha == last) continue;
            if (last) cv->ops->fill_rect(cv->ctx, left+start, top+j, i-start, 1,
                                         text_blend(fg, bg, last));
            start = i;
            last = alpha;
        }
    }
}

#ifdef Z8_AD_STOCK_KEYS
static void stock_key(Z8AdCanvas *cv, int x, int y, int height, const uint8_t *data,
                      int sw, int sh, uint32_t fg, uint32_t bg)
{
    int h = (height*cv->viewport.h + 240)/480;
    int w = (h*sw + sh/2)/sh;
    mask(cv, map_lx(&cv->viewport,x)-w/2, map_ly(&cv->viewport,y)-h/2,
         w, h, data, sw, sh, 0, fg, bg);
}
#define KEY(id,x,y,h,fg,bg) stock_key(cv,x,y,h,&ad_##id[0][0],sizeof(ad_##id[0]), \
                                     sizeof(ad_##id)/sizeof(ad_##id[0]),fg,bg)
#else
static void type_line(Z8AdCanvas *cv, int left, int right, int cy, const char *text,
                      int centered, uint32_t fg, uint32_t bg);
/* Standalone tests without a licensed firmware file use text placeholders. */
#define KEY(id,x,y,h,fg,bg) type_line(cv,(x)-(h),(x)+(h),y,#id,1,fg,bg)
#endif

#ifdef Z8_AD_HIF
static void draw_outline(Z8AdCanvas *cv, const AdGlyph *g, int x, int y, int em,
                         uint32_t fg, uint32_t bg)
{
    if (!g->contours) return;
    HifMask m;
    for (int top = 0; top < em; top += HIF_ROWS) {
        ui_memzero(&m, sizeof m);
        hif_trace(&m, g->record, g->contours, em, top);
        for (int j = 0; j < HIF_ROWS && top+j < em; ++j) {
            int sum = 0, start = 0;
            unsigned last = 0;
            for (int i = 0; i <= em; ++i) {
                if (i < em) sum += m.area[j][i];
                unsigned alpha = i == em ? 0 : hif_alpha(sum);
                if (alpha == last) continue;
                if (last) cv->ops->fill_rect(cv->ctx, x+start, y+top+j, i-start, 1,
                                              text_blend(fg, bg, last));
                start = i;
                last = alpha;
            }
        }
    }
}
#endif

static int text_width(const char *text)
{
    int width = 0;
    while (*text) width += next_glyph(&text)->advance;
    return width;
}

static void type_line(Z8AdCanvas *cv, int left, int right, int cy, const char *text,
                      int centered, uint32_t fg, uint32_t bg)
{
    int start = map_lx(&cv->viewport, left);
    int space = map_lx(&cv->viewport, right) - start;
    int em = (cv->viewport.w * Z8_AD_TEXT_EM + 360) / 720;
    int width = text_width(text);
    if (em > 72) em = 72;
    if (space <= 0 || width <= 0) return;
    if (width * em > space * 32) em = space * 32 / width;
    if (em <= 0) return;
    if (centered) start += (space - (width*em+16)/32)/2;
    int y = map_ly(&cv->viewport, cy) - em/2;
    int cursor = 0;
    while (*text) {
        const AdGlyph *g = next_glyph(&text);
        int x = start+(cursor*em+16)/32;
#ifdef Z8_AD_HIF
        draw_outline(cv, g, x, y, em, fg, bg);
#else
        mask(cv, x+(g->left*em+16)/32, y+(26+g->top)*em/32,
             (g->width*em+16)/32, (g->height*em+16)/32,
             ad_pixels+g->offset, g->width, g->height, 1, fg, bg);
#endif
        cursor += g->advance;
    }
}

static enum AdLabel result_text(uint8_t result)
{
    switch (result) {
    case Z8_AD_RES_DONE: return AD_SENT;
    case Z8_AD_RES_TIMEOUT: return AD_TIMEOUT;
    case Z8_AD_RES_DECLINED: return AD_DECLINED;
    case Z8_AD_RES_CANCELLED: return AD_CANCELLED;
    case Z8_AD_RES_CARD: return AD_CARD;
    case Z8_AD_RES_LINK: return AD_NO_LINK;
    case Z8_AD_RES_PEER_CHANGED: return AD_CHANGED;
    case Z8_AD_RES_NEEDS_LIVE_PAYLOAD: return AD_PAYLOAD;
    default: return AD_FAILED;
    }
}

/* The playback mark has no backing plate. The three open arcs and the
 * pointer each have their own black keyline. Sample at output resolution
 * so the outline stays continuous across the LCD and EVF pixel grids. */
/* Four subpixels per axis. Coordinates are in eighths of a reference
 * pixel, so the open arc ends and the diagonal pointer get equal coverage. */
static uint32_t mark_pixel(int i, int j, int r, int busy)
{
    unsigned hits = 0, white = 0;
    for (int sy = -3; sy <= 3; sy += 2) {
        int y = (j*8+sy)*27/r;
        for (int sx = -3; sx <= 3; sx += 2) {
            int x = (i*8+sx)*27/r;
            if (x < 0) x = -x;
            if (y >= 8 && y <= 200 && 3*x <= 2*y+8) {
                ++hits;
                white += y >= 48 && y <= 184 && 3*x <= 2*y-80;
                continue;
            }
            if (y > 0 && x*4 < y*3) continue;
            int d = x*x + y*y;
            int radius = 112;
            if (d > 148*148) radius = 184;
            else if (d < 76*76) radius = 40;
            if (d < (radius-32)*(radius-32) || d > (radius+32)*(radius+32)) continue;
            ++hits;
            white += (y <= 0 || x*4 >= y*3+72) &&
                     d >= (radius-16)*(radius-16) && d <= (radius+16)*(radius+16);
        }
    }
    if (!hits) return 0;
    unsigned ink = (white*(busy ? 128u : 255u) + hits/2)/hits;
    return ink*0x01010100u | ((hits*255u+8)/16);
}

/* A tick inside the ring of the stock (!) icon. Same subpixel grid as the mark. */
static uint32_t tick_pixel(int i, int j, int r)
{
    unsigned hits = 0;
    for (int sy = -3; sy <= 3; sy += 2) {
        int y = (j*8+sy)*24/r;
        for (int sx = -3; sx <= 3; sx += 2) {
            int x = (i*8+sx)*24/r, d = x*x + y*y;
            int u = x+80, v = y-8, p = x+24, q = y-64;
            int left = (u-v)*(u-v) <= 2*16*16 && u+v >= 0 && u+v <= 112;
            int cross = p*120 + q*104, along = p*104 - q*120;
            int right = cross >= -2540 && cross <= 2540 && along >= 0 && along <= 25216;
            hits += (d >= 170*170 && d <= 190*190) || left || right || p*p + q*q <= 256;
        }
    }
    return hits ? (SILVER & ~255u) | (hits*255u+8)/16 : 0;
}

enum { MARK_IDLE, MARK_BUSY, MARK_TICK };

static void mark(Z8AdCanvas *cv, int x, int y, int radius, int kind)
{
    int cx = map_lx(&cv->viewport, x), cy = map_ly(&cv->viewport, y);
    int r = map_lx(&cv->viewport, x+radius) - cx;
    if (r <= 0) return;
    for (int j = -r; j <= r; ++j) {
        int first = -r;
        uint32_t last = 0;
        for (int i = -r; i <= r+1; ++i) {
            uint32_t col = i > r ? 0 : kind == MARK_TICK ? tick_pixel(i, j, r) :
                           mark_pixel(i, j, r, kind == MARK_BUSY);
            if (col == last) continue;
            if (last) cv->ops->fill_rect(cv->ctx, cx+first, cy+j, i-first, 1, last);
            first = i;
            last = col;
        }
    }
}

/* Rounded box as in the stock popups. The soft edge is measured in eighths of
 * a pixel: it starts 5/8 inside the box and is 2.75 LCD pixels wide. */
static void round_box(Z8AdCanvas *cv, int l, int t, int r, int b, uint32_t edge, uint32_t fill)
{
    int x0 = map_lx(&cv->viewport, l), x1 = map_lx(&cv->viewport, r);
    int y0 = map_ly(&cv->viewport, t), y1 = map_ly(&cv->viewport, b);
    int n = (cv->viewport.w*13 + 512)/1024, in = 5 + (cv->viewport.w*22 + 512)/1024;
    int w = x1-x0-2*n, h = y1-y0-2*n, outer_r = 8*n-5, inner_r = 8*n-in;
    void (*rect)(void *, int32_t, int32_t, int32_t, int32_t, uint32_t) = cv->ops->fill_rect;
    if (w <= 0 || h <= 0 || inner_r <= 0) return;
    if (fill & 255u) {
        rect(cv->ctx, x0+n, y0+1, w, y1-y0-2, fill);
        rect(cv->ctx, x0+1, y0+n, n-1, h, fill);
        rect(cv->ctx, x1-n, y0+n, n-1, h, fill);
    }
    for (int k = 0; 8*k < in; ++k) {
        int lo = k ? 8*k : 5, hi = 8*k+8 < in ? 8*k+8 : in;
        uint32_t c = (edge & ~255u) | (uint32_t)(hi-lo)*255u/8u;
        rect(cv->ctx, x0+n, y0+k, w, 1, c);
        rect(cv->ctx, x0+n, y1-1-k, w, 1, c);
        rect(cv->ctx, x0+k, y0+n, 1, h, c);
        rect(cv->ctx, x1-1-k, y0+n, 1, h, c);
    }
    for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
        unsigned outer = 0, inner = 0;
        for (int sy = 1; sy < 8; sy += 2) for (int sx = 1; sx < 8; sx += 2) {
            int x = (n-i)*8-sx, y = (n-j)*8-sy, d = x*x + y*y;
            outer += d <= outer_r*outer_r;
            inner += d <= inner_r*inner_r;
        }
        uint32_t paint[2] = { (fill & ~255u) | (fill & 255u)*outer/16u,
                              (edge & ~255u) | 255u*(outer-inner)/16u };
        for (int k = 0; k < 2; ++k) {
            if (!(paint[k] & 255u)) continue;
            rect(cv->ctx, x0+i, y0+j, 1, 1, paint[k]);
            rect(cv->ctx, x1-1-i, y0+j, 1, 1, paint[k]);
            rect(cv->ctx, x0+i, y1-1-j, 1, 1, paint[k]);
            rect(cv->ctx, x1-1-i, y1-1-j, 1, 1, paint[k]);
        }
    }
}

enum UiKey { UI_KEY_OK, UI_KEY_MENU, UI_KEY_INFO };

/* Width of a key guide: key cap, label and the stock padding. */
static int hint_width(enum UiKey key, const char *text)
{
    return 18 + (key == UI_KEY_MENU ? 57 : 41) + (text_width(text)*Z8_AD_TEXT_EM + 31)/32;
}

/* The rear screen boxes its key guides because they can be touched. The
 * viewfinder shows the same guides without boxes. Returns the left edge. */
static int hint(Z8AdCanvas *cv, const Z8AirDropSession *s, int right, int y, enum UiKey key,
                const char *text, unsigned hit, uint32_t bg)
{
    int cap = key == UI_KEY_MENU ? 57 : 41, left = right - hint_width(key, text);
    uint32_t fg = SILVER;
    if (s->output_target == Z8_AD_TARGET_LCD) {
        int down = s->touch_press_token == press_id(s->core.state, hit);
        if (down) { bg = PRESSED; fg = WHITE; }
        round_box(cv, left, y-Z8_AD_HINT_H/2, right, y+Z8_AD_HINT_H/2+1, GRAY(160), down ? bg : 0);
    }
    int x = left + 7 + cap/2;
    if (key == UI_KEY_MENU) KEY(MENU, x, y, 32, fg, bg);
    else if (key == UI_KEY_INFO) KEY(INFO, x, y, 32, fg, bg);
    else KEY(OK, x, y, 32, fg, bg);
    type_line(cv, left+cap+11, right-4, y, text, 0, fg, bg);
    return left - 13;
}

static void live_hint(Z8AdCanvas *cv, const Z8AirDropSession *s, const UiBox *d, uint32_t bg)
{
    if (s->live.kind == Z8_AD_LIVE_NONE) return;
    const char *format = s->live.send_as_live ? "LIVE" :
                         s->active_format == Z8_AD_FMT_HEIF ? "HEIF" : "JPEG";
    char frames[10] = "LIVE ";
    if (s->live.send_as_live && s->live.kind == Z8_AD_LIVE_BURST) {
        /* The dialog already says that a burst is sent as Live. */
        unsigned n = s->live.burst_count, i = 5;
        if (n >= 10u) frames[i++] = (char)('0' + n / 10u % 10u);
        frames[i++] = (char)('0' + n % 10u);
        frames[i++] = 'F';
        frames[i] = 0;
        format = d->l == Z8_AD_LIST_L ? frames : frames + 5;
    }
    hint(cv, s, d->live_l + hint_width(UI_KEY_INFO, format), d->hint_y, UI_KEY_INFO, format,
         UI_HIT_LIVE_BADGE, bg);
}

static void picker(Z8AdCanvas *cv, const Z8AirDropSession *s)
{
    UiBox d = ui_box(1u);
    round_box(cv, d.l, d.t, d.r, d.b, GRAY(Z8_PANEL_EDGE), BLACK);
    type_line(cv, Z8_AD_ROW_TEXT_L, 660, 32, label(cv, AD_SELECT_DEVICE), 0, WHITE, BLACK);
    type_line(cv, Z8_AD_ROW_TEXT_L, 660, 93, s->active_file_name, 0, SILVER, BLACK);
    for (unsigned i = 0; i < peer_count(s); ++i) {
        int y = Z8_AD_ROW_TOP(i), mid = y + Z8_AD_ROW_H/2;
        uint32_t bg = s->core.focus == i ? YELLOW : ROW, fg = s->core.focus == i ? BLACK : WHITE;
        draw_lrect(cv, Z8_AD_ROW_L, y, Z8_AD_ROW_R, y+Z8_AD_ROW_H, bg);
        type_line(cv, Z8_AD_ROW_TEXT_L, 636, mid, s->peers[i], 0, fg, bg);
#ifdef Z8_AD_STOCK_KEYS
        KEY(NEXT, 655, mid, 18, fg, bg);
#else
        type_line(cv, 645, 665, mid, ">", 1, fg, bg);
#endif
    }
    live_hint(cv, s, &d, BLACK);
    hint(cv, s, d.hint_r, d.hint_y, UI_KEY_MENU, label(cv, AD_CANCEL), Z8_AD_MAX_PEERS, BLACK);
}

enum UiIcon { UI_ICON_AIRDROP, UI_ICON_ASK, UI_ICON_FAILED, UI_ICON_DONE };

static void dialog(Z8AdCanvas *cv, const Z8AirDropSession *s, unsigned state)
{
    uint32_t shape = z8_airdrop_ui_shape(s);
    if (shape < 2u) return; /* The list arrived while this frame was being drawn. */
    UiBox d = ui_box(shape);
    enum UiIcon icon = UI_ICON_AIRDROP;
    const char *text[3] = {"", "", ""};
    char status[32], percent[8];
    int close = 0;

    if (state == Z8_AD_UI_PICK) {
        enum AdLabel now = ui_status(s);
        text[0] = label(cv, now);
        text[1] = now == AD_SEARCH ? label(cv, AD_VISIBLE) : now == AD_PAYLOAD ? "FWEXT/AIRDROP.BIN" : "";
        close = status_failed(now);
        if (close) icon = UI_ICON_FAILED;
    } else if (state == Z8_AD_UI_ASK) {
        text[0] = label(cv, !s->live.send_as_live ? AD_CONFIRM :
                        s->live.kind == Z8_AD_LIVE_BURST ? AD_CONFIRM_BURST : AD_CONFIRM_LIVE);
        text[1] = s->selected_name;
        icon = UI_ICON_ASK;
    } else if (state == Z8_AD_UI_END) {
        uint8_t result = s->core.result;
        text[0] = label(cv, result_text(result));
        text[1] = result == Z8_AD_RES_NEEDS_LIVE_PAYLOAD ? "FWEXT/AIRDROP.BIN" : s->selected_name;
        icon = result == Z8_AD_RES_DONE ? UI_ICON_DONE :
               result == Z8_AD_RES_CANCELLED ? UI_ICON_ASK : UI_ICON_FAILED;
        close = 1;
    } else {
        text[0] = ui_transfer_line(cv, s, status);
        text[1] = s->selected_name;
    }

    round_box(cv, d.l, d.t, d.r, d.b, GRAY(Z8_PANEL_EDGE), GLASS);
    int y = d.t + 28;
    if (icon == UI_ICON_AIRDROP) mark(cv, 360, y, 23, MARK_IDLE);
    else if (icon == UI_ICON_DONE) mark(cv, 360, y, 23, MARK_TICK);
#ifdef Z8_AD_STOCK_KEYS
    else KEY(WARN, 360, y, 47, icon == UI_ICON_FAILED ? RED : SILVER, GLASS);
#else
    else type_line(cv, 340, 380, y, "!", 1, icon == UI_ICON_FAILED ? RED : SILVER, GLASS);
#endif
    for (unsigned i = 0; i + 1u < shape; ++i) {
        y = d.t + 80 + (int)i*Z8_AD_DLG_LINE;
        type_line(cv, Z8_AD_DLG_TEXT_L, Z8_AD_DLG_TEXT_R, y, text[i], 0, WHITE, GLASS);
    }
    if (state == Z8_AD_UI_SEND) {
        /* 100 % is reported only by the receipt, on the result page. */
        unsigned pct = z8_airdrop_percent(&s->core);
        if (pct > 99u) pct = 99u;
        ui_format_percent(pct, percent);
        draw_lrect(cv, 142, y-9, 490, y+9, GRAY(80));
        draw_lrect(cv, 142, y-9, 142+(int)pct*348/100, y+9, YELLOW);
        type_line(cv, 506, Z8_AD_DLG_TEXT_R, y, percent, 0, WHITE, GLASS);
    }

    if (state == Z8_AD_UI_ASK) {
        int next = hint(cv, s, d.hint_r, d.hint_y, UI_KEY_OK, label(cv, AD_SEND), UI_HIT_OK, GLASS);
        hint(cv, s, next, d.hint_y, UI_KEY_MENU, label(cv, AD_BACK), UI_HIT_BACK, GLASS);
    } else {
        hint(cv, s, d.hint_r, d.hint_y, close ? UI_KEY_OK : UI_KEY_MENU,
             label(cv, close ? AD_CLOSE : AD_CANCEL),
             state == Z8_AD_UI_PICK ? Z8_AD_MAX_PEERS : 0u, GLASS);
    }
    if (state == Z8_AD_UI_PICK || state == Z8_AD_UI_ASK) live_hint(cv, s, &d, GLASS);
}

void z8_airdrop_ui_render(const Z8AirDropSession *s, Z8AdCanvas *cv)
{
    if (!s || !s->initialized || !cv || !cv->ops || !cv->ops->fill_rect) return;
    uint8_t state = __atomic_load_n(&s->core.state, __ATOMIC_ACQUIRE);
    uint32_t target = __atomic_load_n(&s->output_target, __ATOMIC_ACQUIRE);
    if (state == Z8_AD_UI_OFF && target != Z8_AD_TARGET_LCD) return;
    if (cv->ops->begin_frame) cv->ops->begin_frame(cv->ctx, 0, cv->keep_backdrop);
    if (state == Z8_AD_UI_OFF) {
        uint32_t press = __atomic_load_n(&s->touch_press_token, __ATOMIC_ACQUIRE);
        mark(cv, (Z8_AD_PILL_L+Z8_AD_PILL_R)/2, (Z8_AD_PILL_T+Z8_AD_PILL_B)/2, 19,
             s->worker.id || press == 1u ? MARK_BUSY : MARK_IDLE);
    }
    else if (state == Z8_AD_UI_PICK && peer_count(s)) picker(cv, s);
    else dialog(cv, s, state);
    if (cv->ops->end_frame) cv->ops->end_frame(cv->ctx);
}
