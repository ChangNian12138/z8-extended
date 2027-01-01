/* SPDX-License-Identifier: GPL-3.0-only
 * Nikon Z8 (C 3.11) People-Mode Shallow-DoF Pupil PDAF (D_fix) Trampolines for module:pose18.
 *
 * Strictly gated on z8_pose18_pupil_gate (Pose18 mode == On & Z8_SYSTEM_READY) AND
 * AfService L4 subj_type == 0 (Human/People) inside 0x40E09058:
 *   - SAFE.FLAG, No-Card, Pose18 Off, Animals/Birds (1), Vehicles/Airplanes (2), None (3)
 *     replay the exact replaced stock instruction with 0-bit register/flag perturbation.
 *   - Full x0..x30 SAVE_ALL / RESTORE_ALL around every C call so zero caller GPRs are clobbered.
 */
    .macro GOTO_REG reg, address
    movz \reg, #(\address & 0xFFFF)
    movk \reg, #(\address >> 16), lsl #16
    br   \reg
    .endm

    /* Save x16, x17, and NZCV before touching any register/flag for gate check */
    .macro GATE_ENTER sym
    sub  sp, sp, #0x20
    stp  x16, x17, [sp, #0x00]
    mrs  x16, nzcv
    str  x16, [sp, #0x10]
    ldr  x16, =\sym
    ldr  w17, [x16]
    .endm

    .macro GATE_EXIT_KEEP_NZCV
    ldr  x16, [sp, #0x10]
    msr  nzcv, x16
    ldp  x16, x17, [sp, #0x00]
    add  sp, sp, #0x20
    .endm

    .macro GATE_EXIT_NO_NZCV
    ldp  x16, x17, [sp, #0x00]
    add  sp, sp, #0x20
    .endm

    .macro SAVE_ALL
    sub  sp, sp, #0x100
    stp  x0,  x1,  [sp, #0x00]
    stp  x2,  x3,  [sp, #0x10]
    stp  x4,  x5,  [sp, #0x20]
    stp  x6,  x7,  [sp, #0x30]
    stp  x8,  x9,  [sp, #0x40]
    stp  x10, x11, [sp, #0x50]
    stp  x12, x13, [sp, #0x60]
    stp  x14, x15, [sp, #0x70]
    stp  x16, x17, [sp, #0x80]
    stp  x18, x19, [sp, #0x90]
    stp  x20, x21, [sp, #0xa0]
    stp  x22, x23, [sp, #0xb0]
    stp  x24, x25, [sp, #0xc0]
    stp  x26, x27, [sp, #0xd0]
    stp  x28, x29, [sp, #0xe0]
    mrs  x16, nzcv
    stp  x30, x16, [sp, #0xf0]
    .endm

    .macro RESTORE_ALL
    ldp  x30, x16, [sp, #0xf0]
    msr  nzcv, x16
    ldp  x0,  x1,  [sp, #0x00]
    ldp  x2,  x3,  [sp, #0x10]
    ldp  x4,  x5,  [sp, #0x20]
    ldp  x6,  x7,  [sp, #0x30]
    ldp  x8,  x9,  [sp, #0x40]
    ldp  x10, x11, [sp, #0x50]
    ldp  x12, x13, [sp, #0x60]
    ldp  x14, x15, [sp, #0x70]
    ldp  x16, x17, [sp, #0x80]
    ldp  x18, x19, [sp, #0x90]
    ldp  x20, x21, [sp, #0xa0]
    ldp  x22, x23, [sp, #0xb0]
    ldp  x24, x25, [sp, #0xc0]
    ldp  x26, x27, [sp, #0xd0]
    ldp  x28, x29, [sp, #0xe0]
    add  sp, sp, #0x100
    .endm

    .section .text.z8_pose18_pupil_hooks, "ax", %progbits
    .align 2

/* 1: 0x40E09160 ldr w8, [x1, #0xc] -> 0x40E09164 (CFG-proven dead: x12). */
    .global z8_p18_pupil_begin_entry
    .type   z8_p18_pupil_begin_entry, %function
z8_p18_pupil_begin_entry:
    ldr  w8, [x1, #0xc]
    GATE_ENTER z8_pose18_pupil_gate
    cbz  w17, 2f
    cbnz w8, 1f
    GATE_EXIT_KEEP_NZCV
    SAVE_ALL
    mov  x0, x19
    /* x1 is already rec_ptr */
    bl   z8_pose18_pupil_begin_c
    RESTORE_ALL
    ldr  w8, [x1, #0xc]
    GOTO_REG x12, 0x40E09164
1:  ldr  x16, =z8_pose18_pupil_active
    str  wzr, [x16]
2:  GATE_EXIT_KEEP_NZCV
    GOTO_REG x12, 0x40E09164

/* 2: 0x40E0A884 cmp w11, #4 -> 0x40E0A888 (b.gt; CFG-proven dead: x16). */
    .global z8_p18_pupil_fcols_entry
    .type   z8_p18_pupil_fcols_entry, %function
z8_p18_pupil_fcols_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_NO_NZCV
    cmp  w11, #8
    GOTO_REG x16, 0x40E0A888
1:  GATE_EXIT_NO_NZCV
    cmp  w11, #4
    GOTO_REG x16, 0x40E0A888

/* 3: 0x40E0A8B0 orr w27, wzr, #0x7fffffff.
 *    Active -> 0x40E0A914 (add x11, x22, x10; dead: x11).
 *    Inactive -> 0x40E0A8B4 (w16 == 0x3a is LIVE at 0x40E0A8BC! CFG-proven dead: x17). */
    .global z8_p18_pupil_f1_entry
    .type   z8_p18_pupil_f1_entry, %function
z8_p18_pupil_f1_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_KEEP_NZCV
    SAVE_ALL
    mov  x0, x28
    mov  x1, x13
    mov  x2, x15
    sxtb w3, w8
    sxtb w4, w9
    ldr  w5, [sp, #0x10]
    ldr  w6, [sp, #0x18]
    mov  x7, x20
    bl   z8_pose18_pupil_strip_core_c
    str  w0, [sp, #0xd8]
    RESTORE_ALL
    GOTO_REG x11, 0x40E0A914
1:  GATE_EXIT_KEEP_NZCV
    orr  w27, wzr, #0x7fffffff
    GOTO_REG x17, 0x40E0A8B4

/* 4: 0x40E0A96C ldp x13, x14, [x24, #0xe8].
 *    Active -> 0x40E0A9DC (dead: x16). Inactive -> 0x40E0A970 (mov w15, #0x74; dead: x15). */
    .global z8_p18_pupil_f2_entry
    .type   z8_p18_pupil_f2_entry, %function
z8_p18_pupil_f2_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_KEEP_NZCV
    SAVE_ALL
    mov  x0, x28
    ldp  x1, x2, [x24, #0xe8]
    sxtb w3, w8
    sxtb w4, w9
    sxtb w5, w23
    sxtb w6, w25
    mov  x7, x20
    bl   z8_pose18_pupil_strip_core_c
    str  w0, [sp, #0x40]
    RESTORE_ALL
    GOTO_REG x16, 0x40E0A9DC
1:  GATE_EXIT_KEEP_NZCV
    ldp  x13, x14, [x24, #0xe8]
    GOTO_REG x15, 0x40E0A970

/* 5: 0x40E0BEC8 tbz w9, #0, 0x40E0C04C.
 *    x17 is LIVE at 0x40E0BECC; x16 is CFG-proven dead at both 0x40E0BECC and 0x40E0C04C. */
    .global z8_p18_pupil_sbias_entry
    .type   z8_p18_pupil_sbias_entry, %function
z8_p18_pupil_sbias_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_KEEP_NZCV
    GOTO_REG x16, 0x40E0C04C
1:  GATE_EXIT_KEEP_NZCV
    tbz  w9, #0, 2f
    GOTO_REG x16, 0x40E0BECC
2:  GOTO_REG x16, 0x40E0C04C

/* 6: 0x40E0C2DC cmp w11, #4 -> 0x40E0C2E0 (b.gt; CFG-proven dead: x16). */
    .global z8_p18_pupil_scols_entry
    .type   z8_p18_pupil_scols_entry, %function
z8_p18_pupil_scols_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_NO_NZCV
    cmp  w11, #8
    GOTO_REG x16, 0x40E0C2E0
1:  GATE_EXIT_NO_NZCV
    cmp  w11, #4
    GOTO_REG x16, 0x40E0C2E0

/* 7: 0x40E0C314 ldr x11, [sp, #0x70].
 *    Active -> 0x40E0C388 (mov w10, #0x7fffffff; dead: x10).
 *    Inactive -> 0x40E0C318 (mov w13, #0x74; dead: x13). */
    .global z8_p18_pupil_s1_entry
    .type   z8_p18_pupil_s1_entry, %function
z8_p18_pupil_s1_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_KEEP_NZCV
    SAVE_ALL
    add  x16, sp, #0x100
    ldr  x0, [x16, #0x38]
    ldr  x17, [x16, #0x70]
    ldp  x1, x2, [x17, #0xe8]
    sxtb w3, w23
    sxtb w4, w28
    sxtb w5, w10
    sxtb w6, w9
    mov  x7, x22
    bl   z8_pose18_pupil_strip_core_c
    str  w0, [sp, #0xd0]
    RESTORE_ALL
    GOTO_REG x10, 0x40E0C388
1:  GATE_EXIT_KEEP_NZCV
    ldr  x11, [sp, #0x70]
    GOTO_REG x13, 0x40E0C318

/* 8: 0x40E0C3C8 ldr x9, [sp, #0x70].
 *    Active -> 0x40E0C43C (mov w11, #0x7fffffff; dead: x11).
 *    Inactive -> 0x40E0C3CC (mov w12, #0x74; dead: x12). */
    .global z8_p18_pupil_s2_entry
    .type   z8_p18_pupil_s2_entry, %function
z8_p18_pupil_s2_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_KEEP_NZCV
    SAVE_ALL
    add  x16, sp, #0x100
    ldr  x0, [x16, #0x38]
    ldr  x17, [x16, #0x70]
    ldp  x1, x2, [x17, #0xe8]
    sxtb w3, w23
    sxtb w4, w28
    sxtb w5, w19
    sxtb w6, w27
    mov  x7, x22
    bl   z8_pose18_pupil_strip_core_c
    str  w0, [sp, #0xd0]
    RESTORE_ALL
    GOTO_REG x11, 0x40E0C43C
1:  GATE_EXIT_KEEP_NZCV
    ldr  x9, [sp, #0x70]
    GOTO_REG x12, 0x40E0C3CC

/* 9..11: 0x40E09438, 0x40E09C54, 0x40E09E18 str w2, [x24, #0x58] (CFG-proven dead: x16). */
    .global z8_p18_pupil_ema1_entry
    .type   z8_p18_pupil_ema1_entry, %function
z8_p18_pupil_ema1_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_KEEP_NZCV
    SAVE_ALL
    mov  x0, sp
    mov  w1, wzr
    bl   z8_pose18_pupil_ema_hook_c
    RESTORE_ALL
    b    2f
1:  GATE_EXIT_KEEP_NZCV
2:  str  w2, [x24, #0x58]
    GOTO_REG x16, 0x40E0943C

    .global z8_p18_pupil_ema2_entry
    .type   z8_p18_pupil_ema2_entry, %function
z8_p18_pupil_ema2_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_KEEP_NZCV
    SAVE_ALL
    mov  x0, sp
    mov  w1, wzr
    bl   z8_pose18_pupil_ema_hook_c
    RESTORE_ALL
    b    2f
1:  GATE_EXIT_KEEP_NZCV
2:  str  w2, [x24, #0x58]
    GOTO_REG x16, 0x40E09C58

    .global z8_p18_pupil_ema3_entry
    .type   z8_p18_pupil_ema3_entry, %function
z8_p18_pupil_ema3_entry:
    GATE_ENTER z8_pose18_pupil_active
    cbz  w17, 1f
    GATE_EXIT_KEEP_NZCV
    SAVE_ALL
    mov  x0, sp
    mov  w1, #1
    bl   z8_pose18_pupil_ema_hook_c
    RESTORE_ALL
    b    2f
1:  GATE_EXIT_KEEP_NZCV
2:  str  w2, [x24, #0x58]
    GOTO_REG x16, 0x40E09E1C

    .ltorg
