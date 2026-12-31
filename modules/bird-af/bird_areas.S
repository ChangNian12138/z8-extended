/* SPDX-License-Identifier: GPL-3.0-only */

#ifdef Z8_SPAF
.equ GATE_AREAS, 0x305a
#else
.equ GATE_AREAS, 0x3058
#endif
.equ BIRD_DYNAMIC_VA, 0xA1171D390
.equ SHOWS_FOCUS, 2
.equ R_STATE, 4
.equ R_STYLE, 0x14
.equ R_SUBJECTS, 0x324
.equ R_POINTS_AFTER, 0x178
.equ GROUP_STATE, 0x244
.equ SUBJECT_STYLE, 5
.equ SUBJECT_KIND, 7
.equ STYLE_DYNAMIC_S, 2
.equ DYNAMIC_STYLES, 3
.equ STYLE_TRUE_SIZE, 0x11

.macro load_dynamic w, x
    movz    \x, #(BIRD_DYNAMIC_VA & 0xffff)
    movk    \x, #(BIRD_DYNAMIC_VA >> 16 & 0xffff), lsl #16
    movk    \x, #(BIRD_DYNAMIC_VA >> 32), lsl #32
    ldr     \w, [\x]
.endm

.macro entry name
    .section .text.\name, "ax", %progbits
    .align 2
    .global \name
    .type \name, %function
\name:
.endm

.macro subject_areas at, back, n, stock
entry z8_bird_areas_\at
    load_dynamic w\n, x\n
    add     w\n, w\n, #(\stock & 0xfff)
    add     w\n, w\n, #(\stock >> 12), lsl #12
    b       stock_\back
.endm

    subject_areas 4042C044, 4042C048, 10, 0x3878
    subject_areas 40DB64B4, 40DB64B8, 13, 0x3878
    subject_areas 40DFC6B8, 40DFC6BC, 10, 0x3018
    subject_areas 40E2CC14, 40E2CC18, 10, 0x3018
    subject_areas 40E3E698, 40E3E69C, 11, GATE_AREAS
    subject_areas 40F18DE8, 40F18DEC,  9, GATE_AREAS
    subject_areas 40F2CC68, 40F2CC6C, 10, 0x3878
    subject_areas 40F2D450, 40F2D454, 10, 0x3858
    subject_areas 40F2D7CC, 40F2D7D0, 11, 0x3838
    subject_areas 40F2ED7C, 40F2ED80, 10, 0x3018
    subject_areas 40FDBC7C, 40FDBC80,  9, 0x3878
    subject_areas 4102FEE4, 4102FEE8,  9, 0x3ff8
    subject_areas 40DB588C, 40DB5890,  1, 0x387a
    subject_areas 40DB58D0, 40DB58D4,  9, 0x385a
    subject_areas 40DB5C28, 40DB5C2C,  9, 0x301a

entry z8_bird_report_dynamic
    load_dynamic w8, x8
    cbz     w8, 1f
    bl      z8_bird_af_shown
    cbz     w0, 1f
    str     wzr, [x26, #R_POINTS_AFTER]
    b       stock_40E2F7DC
1:  b       stock_40E2F7E4

entry z8_bird_shown_dynamic
    load_dynamic w10, x10
    orr     w10, w10, #SHOWS_FOCUS
    and     w10, w3, w10
    b       stock_40F2CB38

entry z8_bird_frame_dynamic
    load_dynamic w8, x8
    cbz     w8, 1f
    ldr     w8, [x20, #R_SUBJECTS]
    cbz     w8, 1f
    ldr     w23, [x20, #R_STYLE]
    mov     w8, #SUBJECT_STYLE
    str     w8, [x20, #R_STYLE]
    mov     x0, x20
    mov     w1, w22
    mov     w2, #SUBJECT_KIND
    mov     x3, x19
    bl      stock_403805BC
    str     w23, [x20, #R_STYLE]
    mov     w22, w0
    mov     w8, #SUBJECT_KIND
    str     w8, [x21]
    ldr     w8, [x20, #R_STATE]
    sub     w8, w8, #1
    str     w8, [x21, #GROUP_STATE]
    b       stock_40380574
1:  ldr     w8, [x20, #R_STATE]
    b       stock_40380474

entry z8_bird_frame_size
    sub     w8, w23, #STYLE_DYNAMIC_S
    cmp     w8, #DYNAMIC_STYLES
    b.hs    1f
    load_dynamic w8, x8
    cbz     w8, 1f
    mov     w0, #STYLE_TRUE_SIZE
    b       stock_4038786C
1:  sub     w8, w23, #6
    b       stock_4038784C

entry z8_bird_lens_buttons_at
    stp     x0, x30, [sp, #-16]!
    bl      z8_bird_lens_buttons
    ldp     x0, x30, [sp], #16
    str     x20, [sp, #-32]!
    b       stock_40D273A0
