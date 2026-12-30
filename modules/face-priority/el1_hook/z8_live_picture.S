/* SPDX-License-Identifier: GPL-3.0-only */

    .section .text.z8_live_picture_stock, "ax", %progbits
    .align 2
    .global z8_live_picture_stock
    .type z8_live_picture_stock, %function
z8_live_picture_stock:
    str     x28, [sp, #-0x50]!
    movz    x16, #0x8df8
    movk    x16, #0x40e9, lsl #16
    br      x16
    .size z8_live_picture_stock, . - z8_live_picture_stock
