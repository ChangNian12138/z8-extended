/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Pure-scalar AArch64 EL1 ROM Hook Trampolines for Nikon Z8 C3.11 AirDrop.
 *
 * While z8_ad_gate == 0 (Off / stock mode / SAFE.FLAG / no card), every
 * trampoline immediately replays the replaced stock instruction without
 * touching the stack or clobbering live registers.
 */
    .macro GOTO address
    movz x16, #(\address & 0xFFFF)
    movk x16, #(\address >> 16), lsl #16
    br   x16
    .endm

    .macro CALL_STOCK address
    movz x16, #(\address & 0xFFFF)
    movk x16, #(\address >> 16), lsl #16
    blr  x16
    .endm

    .section .text.z8_airdrop_hooks, "ax", %progbits
    .align 2

/* ============================================================================
 * 1. 0x4067E8F0: sub sp, sp, #144 (Still Playback touch handler; x0 = touch_ev)
 *    Patched with B z8_ad_hook_touch; resumes at 0x4067E8F4.
 * ============================================================================ */
    .global z8_ad_hook_touch
    .type   z8_ad_hook_touch, %function
z8_ad_hook_touch:
    ldr  x16, =z8_ad_gate
    ldr  w17, [x16]
    cbz  w17, 1f
    stp  x29, x30, [sp, #-32]!
    mov  x29, sp
    str  x0, [sp, #16]
    bl   z8_ad_c311_on_touch
    cbnz w0, 2f
    ldr  x0, [sp, #16]
    ldp  x29, x30, [sp], #32
1:  sub  sp, sp, #144
    GOTO 0x4067E8F4
2:  ldp  x29, x30, [sp], #32
    ret
    .size z8_ad_hook_touch, . - z8_ad_hook_touch

/* ============================================================================
 * 2. 0x4065D420: sub sp, sp, #96 (pb55_event prologue; w0 = key_code, x1 = out_flag)
 *    Patched with B z8_ad_hook_key; resumes at 0x4065D424 (covers all 10 callsites,
 *    including 0x4065cf20 physical buttons, 0x4065d75c repeat, 0x4065d7e8 queue).
 * ============================================================================ */
    .global z8_ad_hook_key
    .type   z8_ad_hook_key, %function
z8_ad_hook_key:
    ldr  x16, =z8_ad_gate
    ldr  w17, [x16]
    cbz  w17, 1f
    stp  x29, x30, [sp, #-80]!
    mov  x29, sp
    stp  x0, x1, [sp, #16]
    stp  x2, x3, [sp, #32]
    stp  x4, x5, [sp, #48]
    stp  x6, x7, [sp, #64]
    bl   z8_ad_c311_on_key
    cbnz w0, 2f
    ldp  x0, x1, [sp, #16]
    ldp  x2, x3, [sp, #32]
    ldp  x4, x5, [sp, #48]
    ldp  x6, x7, [sp, #64]
    ldp  x29, x30, [sp], #80
1:  sub  sp, sp, #96
    GOTO 0x4065D424
2:  mov  x0, xzr
    ldp  x29, x30, [sp], #80
    ret
    .size z8_ad_hook_key, . - z8_ad_hook_key

/* ============================================================================
 * 3. 0x40618B6C: bl 0x403886B4 (pb55_stock_loop)
 *    Patched with BL z8_ad_hook_loop.
 * ============================================================================ */
    .global z8_ad_hook_loop
    .type   z8_ad_hook_loop, %function
z8_ad_hook_loop:
    ldr  x16, =z8_ad_gate
    ldr  w17, [x16]
    cbz  w17, 1f
    stp  x29, x30, [sp, #-32]!
    mov  x29, sp
    CALL_STOCK 0x403886B4
    str  x0, [sp, #16]
    bl   z8_ad_c311_on_loop
    ldr  x0, [sp, #16]
    ldp  x29, x30, [sp], #32
    ret
1:  GOTO 0x403886B4
    .size z8_ad_hook_loop, . - z8_ad_hook_loop

/* ============================================================================
 * 4. 0x402AB0DC: ldr x9, [x19, #8] (OSD L0 C2 pre-scanout; x8 = color_ea, x19 = ctx)
 *    Patched with B z8_ad_hook_l0_c2; resumes at 0x402AB0E0.
 * ============================================================================ */
    .global z8_ad_hook_l0_c2
    .type   z8_ad_hook_l0_c2, %function
z8_ad_hook_l0_c2:
    ldr  x16, =z8_ad_gate
    ldr  w17, [x16]
    cbz  w17, 1f
    stp  x29, x30, [sp, #-160]!
    mov  x29, sp
    stp  x0,  x1,  [sp, #16]
    stp  x2,  x3,  [sp, #32]
    stp  x4,  x5,  [sp, #48]
    stp  x6,  x7,  [sp, #64]
    stp  x8,  x9,  [sp, #80]
    stp  x10, x11, [sp, #96]
    stp  x12, x13, [sp, #112]
    stp  x14, x15, [sp, #128]
    str  x18,      [sp, #144]
    mov  x0, x8
    mov  x1, x19
    bl   z8_ad_c311_on_draw_l0_c2
    ldp  x0,  x1,  [sp, #16]
    ldp  x2,  x3,  [sp, #32]
    ldp  x4,  x5,  [sp, #48]
    ldp  x6,  x7,  [sp, #64]
    ldp  x8,  x9,  [sp, #80]
    ldp  x10, x11, [sp, #96]
    ldp  x12, x13, [sp, #112]
    ldp  x14, x15, [sp, #128]
    ldr  x18,      [sp, #144]
    ldp  x29, x30, [sp], #160
1:  ldr  x9, [x19, #8]
    GOTO 0x402AB0E0
    .size z8_ad_hook_l0_c2, . - z8_ad_hook_l0_c2

    .ltorg
