/* SPDX-License-Identifier: GPL-3.0-only
 * Host ASan/UBSan test for standalone core/font/z8_font.c against real Z8 HIF blobs.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "z8_font.h"

static uint8_t *read_all(const char *path, size_t *out_sz)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) { fprintf(stderr, "cannot open %s\n", path); exit(1); }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    assert(buf && fread(buf, 1, (size_t)sz, fp) == (size_t)sz);
    fclose(fp);
    *out_sz = (size_t)sz;
    return buf;
}

static uint32_t rd_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t rd_u64_le(const uint8_t *p)
{
    return (uint64_t)rd_u32_le(p) | ((uint64_t)rd_u32_le(p + 4) << 32);
}

static int count_ink(const uint8_t *buf, uint32_t stride, uint16_t w, uint16_t h)
{
    int ink = 0;
    for (uint16_t y = 0; y < h; ++y)
        for (uint16_t x = 0; x < w; ++x)
            if (buf[(size_t)y * stride + x] > 16u) ++ink;
    return ink;
}

static void check_cp(const z8_font_chain_t *ch, z8_font_scratch_t *sc, uint32_t cp, const char *tag)
{
    z8_font_metrics_t m;
    if (!z8_font_get_metrics(ch, cp, &m)) {
        fprintf(stderr, "FAIL %s: missing U+%04X\n", tag, cp);
        exit(1);
    }
    assert(m.adv_w >= 4 && m.box_w > 0 && m.box_h > 0);
    uint8_t buf[48 * 48];
    memset(buf, 0xA5, sizeof(buf));
    assert(z8_font_rasterize_a8(ch, sc, cp, buf, 48, m.box_w, m.box_h));
    int ink = count_ink(buf, 48, m.box_w, m.box_h);
    if (ink == 0) {
        fprintf(stderr, "FAIL %s: zero ink U+%04X\n", tag, cp);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <stock.main> <cjk_ext_1.hif> <cjk_ext_2.hif>\n", argv[0]);
        return 2;
    }
    size_t main_sz = 0, c1_sz = 0, c2_sz = 0;
    uint8_t *mb = read_all(argv[1], &main_sz);
    uint8_t *c1 = read_all(argv[2], &c1_sz);
    uint8_t *c2 = read_all(argv[3], &c2_sz);

    const uint64_t BASE = UINT64_C(0x40160000);
    const uint64_t PTR_TBL = UINT64_C(0x42DEC310) - BASE;
    const uint64_t SZ_TBL  = UINT64_C(0x42DEC3D0) - BASE;

    #define STOCK_BLOB(idx) (mb + (rd_u64_le(mb + PTR_TBL + (idx)*8) - BASE))
    #define STOCK_SIZE(idx) ((size_t)rd_u32_le(mb + SZ_TBL + (idx)*4))

    z8_font_scratch_t *sc = (z8_font_scratch_t *)calloc(1, sizeof(*sc));
    assert(sc != NULL);

    /* 1. Entry table sanity */
    const z8_font_entry_table_t *tbl = z8_font_entry_get();
    assert(tbl && tbl->magic == Z8_FONT_ENTRY_MAGIC && tbl->version == Z8_FONT_ENTRY_VERSION);

    /* 2. zh-CN chain (Font20 + Font18 + Font2 + CJK_EXT_1 + CJK_EXT_2) at 19px */
    z8_font_chain_t ch_cn;
    z8_font_chain_init(&ch_cn, 19);
    assert(z8_font_chain_add_face(&ch_cn, STOCK_BLOB(20), STOCK_SIZE(20)));
    assert(z8_font_chain_add_face(&ch_cn, STOCK_BLOB(18), STOCK_SIZE(18)));
    assert(z8_font_chain_add_face(&ch_cn, STOCK_BLOB(2),  STOCK_SIZE(2)));
    assert(z8_font_chain_add_face(&ch_cn, c1, c1_sz));
    assert(z8_font_chain_add_face(&ch_cn, c2, c2_sz));

    /* Proportional ASCII test: 'i' narrower than 'W' */
    z8_font_metrics_t mi, mw;
    assert(z8_font_get_metrics(&ch_cn, 'i', &mi));
    assert(z8_font_get_metrics(&ch_cn, 'W', &mw));
    assert(mi.adv_w < mw.adv_w);

    /* Check ASCII, zh-CN stock, zh-CN CJK_EXT, punctuation, checkmark */
    const uint32_t cn_cps[] = { 'Z', '8', '?', '>', 0x5B9E, 0x51B5, 0x80F6, 0x7247, 0x6269, 0x5C55, 0x8BBE, 0x7F6E, 0x2713, 0x21A9 };
    for (size_t i = 0; i < sizeof(cn_cps)/sizeof(cn_cps[0]); ++i) {
        check_cp(&ch_cn, sc, cn_cps[i], "zh-CN");
    }
    assert(z8_font_measure_utf8(&ch_cn, "Z8 扩展设置") > 60u);

    /* 3. zh-TW chain (Font0 including npts > 255 + previously KNOWN_MISSING_TC) */
    z8_font_chain_t ch_tw;
    z8_font_chain_init(&ch_tw, 22);
    assert(z8_font_chain_add_face(&ch_tw, STOCK_BLOB(20), STOCK_SIZE(20)));
    assert(z8_font_chain_add_face(&ch_tw, STOCK_BLOB(0),  STOCK_SIZE(0)));
    assert(z8_font_chain_add_face(&ch_tw, c1, c1_sz));
    assert(z8_font_chain_add_face(&ch_tw, c2, c2_sz));
    const uint32_t tw_cps[] = { 0x4E82, 0x4F54, 0x518A, 0x7E6A, 0x9B06, 0x9ECF, 0xFF1B, 0x4E45, 0x8DDF };
    for (size_t i = 0; i < sizeof(tw_cps)/sizeof(tw_cps[0]); ++i) {
        check_cp(&ch_tw, sc, tw_cps[i], "zh-TW");
    }

    /* 4. JA chain (Font13 kana + previously KNOWN_MISSING_JA) */
    z8_font_chain_t ch_ja;
    z8_font_chain_init(&ch_ja, 15);
    assert(z8_font_chain_add_face(&ch_ja, STOCK_BLOB(20), STOCK_SIZE(20)));
    assert(z8_font_chain_add_face(&ch_ja, STOCK_BLOB(13), STOCK_SIZE(13)));
    assert(z8_font_chain_add_face(&ch_ja, c1, c1_sz));
    assert(z8_font_chain_add_face(&ch_ja, c2, c2_sz));
    const uint32_t ja_cps[] = { 0x3042, 0x30A2, 0x301C, 0x5177, 0x5B66, 0x63C3, 0x96D1, 0xFF06, 0x6DF7 };
    for (size_t i = 0; i < sizeof(ja_cps)/sizeof(ja_cps[0]); ++i) {
        check_cp(&ch_ja, sc, ja_cps[i], "JA");
    }

    /* 5. Stress test EVERY glyph in Font[0] (including the 2 npts>255 glyphs!) */
    const z8_font_face_t *f0 = &ch_tw.faces[1];
    uint32_t tested_f0 = 0;
    const uint8_t *cm = f0->blob + f0->cmap_off + 2;
    for (uint16_t i = 0; i < f0->cmap_cnt; ++i) {
        uint16_t first = (uint16_t)(cm[i*6] | (cm[i*6+1] << 8));
        uint16_t run   = (uint16_t)(cm[i*6+4] | (cm[i*6+5] << 8));
        for (uint16_t k = 0; k < run; ++k) {
            uint32_t cp = (uint32_t)first + k;
            if (cp == 0x20 || cp == 0x3000) continue;
            z8_font_metrics_t m;
            if (z8_font_get_metrics(&ch_tw, cp, &m) && m.box_w > 0 && m.box_h > 0) {
                uint8_t buf[40 * 40];
                assert(z8_font_rasterize_a8(&ch_tw, sc, cp, buf, 40, m.box_w, m.box_h));
                ++tested_f0;
            }
        }
    }
    printf("z8_font host tests PASSED! (Font[0] full sweep: %u glyphs, 0 ASan/UBSan issues)\n", tested_f0);

    free(sc);
    free(mb);
    free(c1);
    free(c2);
    return 0;
}
