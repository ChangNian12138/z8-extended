/* SPDX-License-Identifier: GPL-3.0-only */
/* ============================================================================
 * 1. Verified 16 Physical Body Buttons on Photo f2 (Page 0x1D1)
 * ============================================================================
 * Verified against Z8 C3.11 tables 0x42B0F258 / 0x42B0F3D8 / 0x42B0F568,
 * SettingDB table 0x42B16670, per-button left-icon tables 0x42B0F090, and
 * MCU Key Decoder 0x41020800..0x41020F80 (Hook 6 @ 0x41020F80).
 */
static const Z8FpF2BtnInfo k_fp_f2_buttons[Z8_FP_F2_BTN_COUNT] FP_F2_RODATA = {
    /* bit  0 */ {  0u, 0x3254u, UINT32_C(0x02001745), 0u, UINT32_C(0x00004000), 0x10d4u, 0u, "Fn1"   },
    /* bit  1 */ {  1u, 0x3255u, UINT32_C(0x0200174D), 2u, UINT32_C(0x00004000), 0x10d6u, 0u, "Fn2"   },
    /* bit  2 */ {  2u, 0x3260u, UINT32_C(0x020017C4), 1u, UINT32_C(0x02000000), 0x05fdu, 0u, "V-Fn"  },
    /* bit  3 */ {  4u, 0x358Bu, UINT32_C(0x020017C6), 2u, UINT32_C(0x00002000), 0x10d8u, 0u, "Fn3"   },
    /* bit  4 */ {  5u, 0x3257u, UINT32_C(0x02001755), 0u, UINT32_C(0x00200000), 0x10d3u, 0u, "AF-ON" },
    /* bit  5 */ {  6u, 0x3581u, UINT32_C(0x0200175B), 2u, UINT32_C(0x00008000), 0x05fbu, 0u, "Sub-C" },
    /* bit  6 */ {  7u, 0x3636u, UINT32_C(0x02001C25), 2u, UINT32_C(0x00100000), 0x174cu, 0u, "DISP"  },
    /* bit  7 */ {  9u, 0x36A4u, UINT32_C(0x02006300), 1u, UINT32_C(0x00000002), 0x1767u, 0u, "Play"  },
    /* bit  8 */ { 10u, 0x3262u, UINT32_C(0x02001A20), 1u, UINT32_C(0x00000100), 0x133du, 0u, "V-MS"  },
    /* bit  9 */ { 11u, 0x3261u, UINT32_C(0x020017C8), 0u, UINT32_C(0x00100000), 0x10dbu, 0u, "V-AF"  },
    /* bit 10 */ { 12u, 0x3582u, UINT32_C(0x02001761), 1u, UINT32_C(0x00002000), 0x120au, 0u, "REC"   },
    /* bit 11 */ { 13u, 0x3627u, UINT32_C(0x02001AF8), 0u, UINT32_C(0x00000400), 0x1745u, 0u, "+/-"   },
    /* bit 12 */ { 14u, 0x3628u, UINT32_C(0x02001AF9), 1u, UINT32_C(0x20000000), 0x1746u, 0u, "ISO"   },
    /* bit 13 */ { 16u, 0x36A6u, UINT32_C(0x02006302), 0u, UINT32_C(0x00800000), 0x1765u, 0u, "BKT"   },
    /* bit 14 */ { 17u, 0x36A3u, UINT32_C(0x02006301), 1u, UINT32_C(0x40000000), 0x1305u, 0u, "WB"    },
    /* bit 15 */ { 19u, 0x3711u, UINT32_C(0x02007800), 1u, UINT32_C(0x08000000), 0x184fu, 0u, "Rel"   },
};

#if defined(Z8_BIRD_AF) || defined(Z8_WITH_BIRD_AF)
/* The two buttons on the lens. modules/bird-af reads them on their own way through the camera. */
static const Z8FpF2BtnInfo k_fp_f2_lens_buttons[Z8_BIRD_BUTTONS - Z8_FP_F2_BTN_COUNT] FP_F2_RODATA = {
    { 18u, 0x3258u, UINT32_C(0x02001763), 0u, UINT32_C(0x00000080), 0u, 0u, "L-Fn"  },
    { 21u, 0x3259u, UINT32_C(0x02001767), 0u, UINT32_C(0x00001000), 0u, 0u, "L-Fn2" },
};
FP_F2_TEXT const Z8FpF2BtnInfo *z8_fp_f2_key_info(uint32_t idx) {
    if (idx < Z8_FP_F2_BTN_COUNT) return &k_fp_f2_buttons[idx];
    return idx < Z8_BIRD_BUTTONS ? &k_fp_f2_lens_buttons[idx - Z8_FP_F2_BTN_COUNT] : NULL;
}
#endif
