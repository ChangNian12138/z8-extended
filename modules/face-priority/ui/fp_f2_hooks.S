/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_input_regs.inc"
    .section .text.fp_f2_hooks, "ax", %progbits
    .align 2

/* ============================================================================
 * Hook 20: 0x40D51974 (bl #0x40fb875c) — Full-Shutter (S2) Enrollment Capture
 *   Standard AAPCS64 BL call: w0 = full_down (1=press, 0=release).
 *   When face enrollment is active (or S2 was latched), triggers enrollment snap
 *   and suppresses real photo release while keeping S1 half-press AF 100% stock!
 * ============================================================================ */
    .global z8_enroll_s2_hook_entry
    .type   z8_enroll_s2_hook_entry, %function
z8_enroll_s2_hook_entry:
    stp x0, x30, [sp, #-16]!
    bl  z8_enroll_s2_intercept_c
    cbnz w0, .Ls2_swallowed
    ldp x0, x30, [sp], #16
    b   z8_enroll_s2_full_req_stock
.Ls2_swallowed:
    ldp x0, x30, [sp], #16
    ret

/* ============================================================================
 * Hook 21: 0x405352FC (mov w1, w22) — Photo f2 Custom Controls (Page 0x1D1) Focus Label
 *   On entry: x0 = x26 (bottom focus-label widget 0x0A81), w20 = focused btn_row_idx (0..24),
 *             w22 = orig text_id. Replaces saved x1 with fp_f2_override_focus_text(w22, w20)
 *             before bl 0x403f645c (ROM_SET_RES).
 * ============================================================================ */
    .global fp_f2_focus_text_entry
    .type   fp_f2_focus_text_entry, %function
fp_f2_focus_text_entry:
    Z8_SAVE_CALLER
    mov w0, w22
    mov w1, w20
    bl  fp_f2_override_focus_text
    str x0, [sp, #8]         /* replace saved x1 (leaving x0=x26 & w22 intact) */
    Z8_RESTORE_CALLER
    b   fp_f2_focus_text_resume
    .size fp_f2_focus_text_entry, . - fp_f2_focus_text_entry
