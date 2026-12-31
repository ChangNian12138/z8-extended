/* SPDX-License-Identifier: GPL-3.0-only */

    .equ LENS_KIND, 0x2C

    .section .text.z8_bird_lens_kind, "ax", %progbits
    .align 2
    .global z8_bird_lens_kind
    .type z8_bird_lens_kind, %function
z8_bird_lens_kind:
    stp     x0, x9, [sp, #-32]!
    stp     x10, x30, [sp, #16]
    bl      z8_bird_lens_leads
    ldp     x10, x30, [sp, #16]
    ldr     w10, [x10, #LENS_KIND]
    cmp     w0, #0
    csel    w10, wzr, w10, ne
    ldp     x0, x9, [sp], #32
    ret
    .size z8_bird_lens_kind, . - z8_bird_lens_kind
