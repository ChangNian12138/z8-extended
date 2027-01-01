/* SPDX-License-Identifier: GPL-3.0-only */
/* 0x404C6C78 calls x8 with the direction in w0. The next instruction
 * saves w0 and calls another function. Both sites use the normal ABI. */
.section .text.imenu_direction, "ax", %progbits
.balign 4
.global imenu_direction
.type imenu_direction,%function
imenu_direction:
    mov x1, x8
    b imenu_move
