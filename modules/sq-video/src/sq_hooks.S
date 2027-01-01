/* SPDX-License-Identifier: GPL-3.0-only
 * Nikon Z8 C 4.09 Pure-EL1 Slow & Quick Motion (S&Q) AArch64 ROM Hook Trampolines.
 *
 * Linked into the automatically placed S&Q code.
 * ZERO FP/SIMD instructions, ZERO Q-spills, ZERO Split LL/SC, ZERO writable globals.
 *
 * Stock hook numbering retained. Hooks 6, 10 and 11 belong to core.
 * Hooks 20 and 21 belong to Face Priority.
 *    1. 0x40D09094 (29bf40b9: ldr w9, [x25, #0xbc])      -> sq_muxer_fps_entry      (Pipeline A H.264/H.265)
 *    2. 0x402F72F8 (f37b48a9: ldp x19, x30, [sp, #0x80]) -> sq_vui_fps_entry        (Wave5 VPS + SPS VUI)
 *    3. 0x407269BC (5f050071: cmp w10, #0x1)             -> sq_audio_mute_entry     (Pipeline A audio mute)
 *    4. 0x40D08514 (79040034: cbz w25, 0x40d085a0)       -> sq_isp_gate_entry       (Pipeline A ISP decimation)
 *    5. 0x402F66F4 (3d0740f9: ldr x29, [x25, #0x8])      -> sq_w5_tail_pad_entry    (Wave5 4-frame tail-pad)
 *    7. 0x404D8CD4 (09250839: strb w9, [x8, #521])       -> sq_imenu_enable_entry
 *    8. 0x404CC4C8 (55d94029: ldp w21, w22, [x10,#4])    -> sq_imenu_tile0_entry
 *    9. 0x404D3128 (150940b9: ldr w21, [x8, #8])         -> sq_imenu_banner_entry
 *   12. 0x4038D510 (f75bbda9: stp x23,x22,[sp,#-0x30]!)  -> sq_rec_orient_lock_entry
 *   13. 0x40D212A4 (a20640f9: ldr x2, [x21, #0x8])       -> sq_muxer_b_fps_entry    (Pipeline B ProRes/N-RAW)
 *   14. 0x40727C0C (083140b9: ldr w8, [x8, #0x30])       -> sq_audio_mute_b_entry   (Pipeline B audio mute)
 *   15. 0x40D201DC (bd080034: cbz w29, 0x40d202f0)       -> sq_isp_gate_b_entry     (Pipeline B ISP decimation)
 *   16.  0x406D2900 (28a41029: stp w8, w9, [x1, #0x84])   -> sq_nctg_fps_entry       (NCTG Tag 0x0016 FPS)
 *   16b. 0x406D29D4 (28a41129: stp w8, w9, [x1, #0x8c])   -> sq_nctg_cap_fps_entry   (NCTG Tag 0x0017 FPS match)
 *   17.  0x4053C728 (e103162a: mov w1, w22)               -> sq_g2_focus_text_entry  (g2 Page 0x1F6 focus label)
 *   18.  0x40523ED8 (61620091: add x1, x19, #24)          -> sq_g1_banner_text_entry (g1 Page 0x1F4 focus banner)
 *   19.  0x4071AFF0 (03641794: bl #0x40cf3ffc)            -> sq_pb_cfg_fix_entry     (MoviePlayCfg slow-mo sanitizer)
 *   22.  0x40CF9A04 (88020039: strb w8, [x20])            -> sq_pb_group_fix_entry   (Playback reorder group fix)
 *   23.  0x4048B2BC (ffc300d1: sub sp, sp, #0x30)         -> sq_imenu_activate_entry (Video i-menu touch/OK S&Q switch)
 *   24.  0x402F3EB8 (0a791f53: lsl w10, w8, #1)           -> sq_pb_ring_entry       (AVC/HEVC playback bitstream allocation)
 *   25.  0x4048BCE0 (e90340b9: ldr w9, [sp])              -> sq_imenu_release_entry  (Video i-menu tile tap, finger released)
 *   26.  0x40CFA3D8 (1f1c0071: cmp w0, #0x7)              -> sq_pb_prores_1080p_entry (ProRes 422 1080p 24/25/30p open)
 */
    .section .text.sq_hooks, "ax", %progbits
    .align 2

#include "z8_input_regs.inc"

/* ============================================================================
 * Hook 1: 0x40D09094 (ldr w9, [x25, #0xbc]) — Muxer Open FPS & Session Init
 * ============================================================================ */
    .global sq_muxer_fps_entry
    .type sq_muxer_fps_entry, %function
sq_muxer_fps_entry:
    Z8_SAVE_CALLER
    mov x0, x21
    mov x1, x20
    mov x2, x25
    bl  sq_on_muxer_open
    Z8_RESTORE_CALLER
    ldr w9, [x25, #0xbc]
    b   sq_muxer_fps_resume

/* ============================================================================
 * Hook 2: 0x402F72F8 (ldp x19, x30, [sp, #0x80]) — Wave5 VPS + SPS VUI Override
 *   Runs at epilogue of 0x402f6c10 after BOTH VPS (+0xB0/+0xB4) and SPS VUI
 *   (+0x1F0/+0x1F4) have been written; x19 (w5_param) & x20 (enc_row) are live.
 * ============================================================================ */
    .global sq_vui_fps_entry
    .type sq_vui_fps_entry, %function
sq_vui_fps_entry:
    Z8_SAVE_CALLER
    mov x0, x19
    mov x1, x20
    bl  sq_on_vui_setup
    Z8_RESTORE_CALLER
    ldp x19, x30, [sp, #0x80]
    b   sq_vui_fps_resume

/* ============================================================================
 * Hook 3: 0x407269BC (cmp w10, #0x1) — Master Audio Format Auto-Mute
 * ============================================================================ */
    .global sq_audio_mute_entry
    .type sq_audio_mute_entry, %function
sq_audio_mute_entry:
    Z8_SAVE_CALLER
    mov w0, w9
    bl  sq_on_audio_mute
    str x0, [sp, #72]        /* replace saved x9 leaving x8 intact */
    Z8_RESTORE_CALLER
    cmp w10, #0x1
    b   sq_audio_mute_resume

/* ============================================================================
 * Hook 4: 0x40D08514 (cbz w25, 0x40d085a0) — ISP->Wave5 Frame Decimation Gate
 * ============================================================================ */
    .global sq_isp_gate_entry
    .type sq_isp_gate_entry, %function
sq_isp_gate_entry:
    cbz w25, .Lsq_isp_drop
    Z8_SAVE_CALLER
    bl  sq_on_isp_frame
    cmp w0, #0
    Z8_RESTORE_CALLER
    b.eq .Lsq_isp_drop
    b   sq_isp_keep_resume
.Lsq_isp_drop:
    b   sq_isp_drop_resume

/* ============================================================================
 * Hook 5: 0x402F66F4 (ldr x29, [x25, #0x8]) — Wave5 4-Frame Batch Flush Tail-Pad
 * ============================================================================ */
    .global sq_w5_tail_pad_entry
    .type sq_w5_tail_pad_entry, %function
sq_w5_tail_pad_entry:
    Z8_SAVE_CALLER
    bl  sq_on_w5_tail_pad
    cmp w0, #0
    Z8_RESTORE_CALLER
    b.ne .Lsq_w5_clean_pad
    ldr x29, [x25, #8]
    b   sq_w5_err_resume
.Lsq_w5_clean_pad:
    ldr x29, [x25, #8]
    ldr x19, [x25, #0x18]
    b   sq_w5_pad_resume

/* ============================================================================
 * Hook 7: 0x404D8CD4 (strb w9, [x8, #521]) — Video i-Menu Slot 10 Enable
 *   x22 = 0xA032F82A4 ([x22] = mode_id: 165 / 0xA5 = Video i-menu)
 *   w21 = slot_idx (0..11)
 *   w9  = disabled flag (0 = enabled, 1 = greyed out)
 * ============================================================================ */
    .global sq_imenu_enable_entry
    .type sq_imenu_enable_entry, %function
sq_imenu_enable_entry:
    Z8_SAVE_CALLER
    mov w0, w9
    ldr w1, [x22]
    mov w2, w21
    bl  sq_imenu_override_disable
    str x0, [sp, #72]        /* replace saved x9 */
    Z8_RESTORE_CALLER
    strb w9, [x8, #521]
    b   sq_imenu_enable_resume

/* ============================================================================
 * Hook 8: 0x404CC4C8 (ldp w21, w22, [x10, #4]) — Video i-Menu Slot 10 Icon
 *   On entry: w21 = slot_idx (0..11), x10 = matched 24B descriptor entry.
 *   If Video i-menu Slot 10 is active: w21 = 1 (PNG kind), w22 = 0x8100 + mode.
 *   Otherwise chains to sq_imenu_tile0_chain (defaults to sq_imenu_tile0_default;
 *   chained to NFP v0.5.2 marks_i_cell when compat/nfp is active).
 * ============================================================================ */
    .global sq_imenu_tile0_entry
    .type sq_imenu_tile0_entry, %function
sq_imenu_tile0_entry:
    Z8_SAVE_CALLER
    mov w0, w21
    bl  sq_imenu_override_tile_bmp
    cbz w0, .Lsq_tile0_stock
    mov w22, w0
    mov w21, #1
    Z8_RESTORE_CALLER
    b   sq_imenu_tile0_resume
.Lsq_tile0_stock:
    Z8_RESTORE_CALLER
    b   sq_imenu_tile0_chain

    .global sq_imenu_tile0_default
    .type sq_imenu_tile0_default, %function
sq_imenu_tile0_default:
    ldp w21, w22, [x10, #4]
    b   sq_imenu_tile0_resume

/* ============================================================================
 * Hook 9: 0x404D3128 (ldr w21, [x8, #8]) — Video i-Menu Slot 10 Banner Title
 *   On entry: x8 = matched 24B entry, x19 = banner text widget.
 *   Replaces w21 with 0x1F60 + mode when Video i-menu Slot 10 is focused.
 *   Otherwise restores caller regs (incl. x8) and chains to sq_imenu_banner_chain
 *   (defaults to sq_imenu_banner_resume 0x404D312C; chained to NFP v0.5.2
 *   marks_i_refresh when compat/nfp is active).
 * ============================================================================ */
    .global sq_imenu_banner_entry
    .type sq_imenu_banner_entry, %function
sq_imenu_banner_entry:
    ldr w21, [x8, #8]
    Z8_SAVE_CALLER
    mov w0, w21
    mov x1, x19
    bl  sq_imenu_override_banner_text
    cmp w0, w21
    b.eq .Lsq_banner_stock
    mov w21, w0
    Z8_RESTORE_CALLER
    b   sq_imenu_banner_resume
.Lsq_banner_stock:
    Z8_RESTORE_CALLER
    b   sq_imenu_banner_chain

/* ============================================================================
 * Hook 12: 0x4038D510 (stp x23, x22, [sp, #-0x30]!) — ● REC Screen UI Orientation Lock
 *   When [0xA031B6038] != 0 in Movie Mode, freezes [0xA03228244] and returns w0 = 0
 *   ("UI orientation unchanged") so viewfinder HUD never flips mid-recording!
 * ============================================================================ */
    .global sq_rec_orient_lock_entry
    .type sq_rec_orient_lock_entry, %function
sq_rec_orient_lock_entry:
    Z8_SAVE_CALLER
    bl  sq_on_ui_pose_update_block
    cmp w0, #0
    Z8_RESTORE_CALLER
    b.ne .Lsq_rec_orient_blocked
    stp x23, x22, [sp, #-0x30]!
    b   sq_rec_orient_lock_resume
.Lsq_rec_orient_blocked:
    mov w0, #0
    ret

/* ============================================================================
 * Hook 13: 0x40D212A4 (ldr x2, [x21, #0x8]) — Pipeline B (ProRes / N-RAW) Muxer Open
 *   x21 = mux_param_b (0xA031C3D40: [+0x10]=W, [+0x14]=H, [+0x18]=den, [+0x1C]=num)
 *   x20 = mov_cfg_b   (0xA031C13C8: [+0x6C]=codec_b: 0=ProRes422HQ, 1=ProResRAW, 2=N-RAW)
 * ============================================================================ */
    .global sq_muxer_b_fps_entry
    .type sq_muxer_b_fps_entry, %function
sq_muxer_b_fps_entry:
    Z8_SAVE_CALLER
    mov x0, x21
    mov x1, x20
    bl  sq_on_muxer_open_b
    Z8_RESTORE_CALLER
    ldr x2, [x21, #0x8]
    b   sq_muxer_b_fps_resume

/* ============================================================================
 * Hook 14: 0x40727C0C (ldr w8, [x8, #0x30]) — Pipeline B (ProRes / N-RAW) Audio Auto-Mute
 *   Caller sp+0x78 holds clamped audio_fmt (0=OFF, 1=AAC, 2=LPCM) just stored by 0x40727C08.
 *   After Z8_SAVE_CALLER (sp -= 176), caller sp+0x78 is at [sp + 176 + 0x78] = [sp + 0x128].
 * ============================================================================ */
    .global sq_audio_mute_b_entry
    .type sq_audio_mute_b_entry, %function
sq_audio_mute_b_entry:
    Z8_SAVE_CALLER
    add x0, sp, #0x128
    bl  sq_on_audio_mute_ptr
    Z8_RESTORE_CALLER
    ldr w8, [x8, #0x30]
    b   sq_audio_mute_b_resume

/* ============================================================================
 * Hook 15: 0x40D201DC (cbz w29, 0x40d202f0) — Pipeline B (ProRes / N-RAW) ISP Frame Gate
 *   Exact All-I mirror of Hook 4 (0x40D08514); uses independent st->isp_seen_b counter.
 * ============================================================================ */
    .global sq_isp_gate_b_entry
    .type sq_isp_gate_b_entry, %function
sq_isp_gate_b_entry:
    cbz w29, .Lsq_isp_b_drop
    Z8_SAVE_CALLER
    bl  sq_on_isp_frame_b
    cmp w0, #0
    Z8_RESTORE_CALLER
    b.eq .Lsq_isp_b_drop
    b   sq_isp_b_keep_resume
.Lsq_isp_b_drop:
    b   sq_isp_b_drop_resume

/* ============================================================================
 * Hook 16: 0x406D2900 (stp w8, w9, [x1, #0x84]) — Nikon NCTG Tag 0x0016 Playback FPS
 *   Writes stock (w8=num, w9=den) to [x1+0x84], then overrides with (out_num, out_den)
 *   when S&Q SLOW mode is active (matching Nikon factory slow-motion Tag 0x0016).
 * ============================================================================ */
    .global sq_nctg_fps_entry
    .type sq_nctg_fps_entry, %function
sq_nctg_fps_entry:
    stp w8, w9, [x1, #0x84]
    Z8_SAVE_CALLER
    add x0, x1, #0x84
    bl  sq_on_nctg_fps
    Z8_RESTORE_CALLER
    b   sq_nctg_fps_resume

/* ============================================================================
 * Hook 17: 0x4053C728 (mov w1, w22) — g2 Custom Controls (Page 0x1F6) Focus Label
 *   On entry: x0 = x25 (text widget), w20 = focused btn_row_idx (0..25), w22 = orig text_id.
 *   Replaces saved x1 with sq_g2_override_focus_text(w22, w20) before bl 0x403f645c.
 * ============================================================================ */
    .global sq_g2_focus_text_entry
    .type sq_g2_focus_text_entry, %function
sq_g2_focus_text_entry:
    Z8_SAVE_CALLER
    mov w0, w22
    mov w1, w20
    bl  sq_g2_override_focus_text
    str x0, [sp, #8]         /* replace saved x1 (leaving x0=x25 & w22 intact) */
    Z8_RESTORE_CALLER
    b   sq_g2_focus_text_resume

/* ============================================================================
 * Hook 18: 0x40523ED8 (add x1, x19, #24) — g1 Custom i-Menu (Page 0x1F4) Focus Banner
 *   On entry: x19 = page ptr ([x19+2]==0x1F4 for Video g1, 0x1CF for Photo f1), w20 = text_id.
 *   Replaces w20 with sq_g1_override_banner_text(w20, x19), then executes add x1, x19, #24.
 * ============================================================================ */
    .global sq_g1_banner_text_entry
    .type sq_g1_banner_text_entry, %function
sq_g1_banner_text_entry:
    Z8_SAVE_CALLER
    mov w0, w20
    mov x1, x19
    bl  sq_g1_override_banner_text
    mov w20, w0
    Z8_RESTORE_CALLER
    add x1, x19, #24
    b   sq_g1_banner_text_resume

/* ============================================================================
 * Hook 16b: 0x406D29D4 (stp w8, w9, [x1, #0x8c]) — Nikon NCTG Tag 0x0017 Capture FPS
 *   Keeps Tag 0x0017 == Tag 0x0016 (out_num/out_den) in S&Q Slow mode so Nikon's
 *   NCTG scanner (0x406CECD8) does not tag 4K/8K/H.265/ProRes/N-RAW clips as
 *   legacy 1080p-only slow-motion (also ensures playback on stock Z8/Z9 bodies).
 * ============================================================================ */
    .global sq_nctg_cap_fps_entry
    .type sq_nctg_cap_fps_entry, %function
sq_nctg_cap_fps_entry:
    stp w8, w9, [x1, #0x8c]
    Z8_SAVE_CALLER
    add x0, x1, #0x8c
    bl  sq_on_nctg_fps
    Z8_RESTORE_CALLER
    b   sq_nctg_cap_fps_resume

/* ============================================================================
 * Hook 19: 0x4071AFF0 (bl #0x40cf3ffc) — MoviePlayCfg Slow-Mo Playback Sanitizer
 *   Standard AAPCS64 BL call: x0 = MoviePlayCfg* (0xA045FA4A0).
 *   Fixes playback of already-recorded r103 S&Q clips & protects all codecs.
 * ============================================================================ */
    .global sq_pb_cfg_fix_entry
    .type sq_pb_cfg_fix_entry, %function
sq_pb_cfg_fix_entry:
    stp x0, x30, [sp, #-16]!
    bl  sq_on_pb_cfg_fix
    ldp x0, x30, [sp], #16
    b   sq_pb_set_cfg_stock

/* ============================================================================
 * Hook 22: 0x40CF9A04 (strb w8, [x20]) — Playback Reorder Group Fix
 *   At tail of 0x40CF9960 (void get_group_gop(u8 *group_out, u8 *gop_out)):
 *   x20 = group_out, x19 = gop_out, w9 = stock_gop (live), w8 & 0xFF = stock_group
 *   (note: 0x40CF99F8 shifts 0x04030101 >> 16 leaving upper byte 0x04 in w8!).
 *   Saves caller-saved w9 & x30, resolves effective group via sq_on_pb_group_fix(),
 *   stores byte to [x20], and resumes at 0x40CF9A08 (strb w9, [x19]).
 * ============================================================================ */
    .global sq_pb_group_fix_entry
    .type   sq_pb_group_fix_entry, %function
sq_pb_group_fix_entry:
    stp x9, x30, [sp, #-16]!
    and w0, w8, #0xff
    bl  sq_on_pb_group_fix
    mov w8, w0
    ldp x9, x30, [sp], #16
    strb w8, [x20]
    b   sq_pb_group_fix_resume
    .size sq_pb_group_fix_entry, . - sq_pb_group_fix_entry

/* ============================================================================
 * Hook 23: 0x4048B2BC (sub sp, sp, #0x30) — Video i-Menu Touch / OK Activate
 *   Invoked via 0x4048BE0C(state=0, ev=0x1c) from rear touchscreen tap-release
 *   (0x4048BAA4 -> 0x4048BDAC) and GUI/virtual OK on Video i-Menu (Pages 0x5D8
 *   landscape & 0x61F portrait). Standard AAPCS64 int fn(void) entry.
 *   When the focused Video i-Menu slot is bound to S&Q via g1 (and Page 0x5D8/
 *   0x61F is on top), sq_imenu_on_activate() cycles S&Q mode (+1) when idle
 *   (or swallows as a safe no-op during active recording), clears touch press
 *   highlight lock-free (0x404CC284), schedules async repaint via imenu_redraw_req,
 *   and returns 1 so we return w0=0 directly (preventing stock 0x4048A6C8(0xE0)
 *   from wiping i-menu state and freezing the camera).
 * ============================================================================ */
    .global sq_imenu_activate_entry
    .type   sq_imenu_activate_entry, %function
sq_imenu_activate_entry:
    stp x29, x30, [sp, #-16]!
    bl  sq_imenu_on_activate
    cbnz w0, .Lsq_imenu_act_handled
    ldp x29, x30, [sp], #16
    sub sp, sp, #0x30
    b   sq_imenu_activate_resume
.Lsq_imenu_act_handled:
    ldp x29, x30, [sp], #16
    mov w0, #0
    ret
    .size sq_imenu_activate_entry, . - sq_imenu_activate_entry

/* Hook 24 in the playback allocator, after the stock Wave5 size query.
 * w0 = query status, w9 = size class, w11 = display pool count.
 * Resume before cmp w9,#0. Stock code publishes w10 to both the allocation
 * request and the decoder. Never change just the decoder's ring limit. */
    .global sq_pb_ring_entry
    .type   sq_pb_ring_entry, %function
sq_pb_ring_entry:
    lsl w10, w8, #1
    cbnz w0, .Lsq_ring_done
    stp x0, x30, [sp, #-32]!
    stp x9, x11, [sp, #16]
    mov x0, x20
    mov w1, w10
    bl  sq_pb_ring_bytes
    mov w10, w0
    ldp x9, x11, [sp, #16]
    ldp x0, x30, [sp], #32
.Lsq_ring_done:
    b   sq_pb_ring_resume
    .size sq_pb_ring_entry, . - sq_pb_ring_entry

/* ============================================================================
 * Hook 25: 0x4048BCE0 (ldr w9, [sp]) — i-Menu Touch Release on the Pressed Widget
 *   [sp] = widget type (0 = tile), [sp, #4] = u16 tile index. Runs before the stock code
 *   selects by type. x8 stays live for one of the cases (0x4048BD80), so all caller
 *   registers are kept. If the tile is bound to S&Q, continue where the stock code goes
 *   after a handled touch (0x4048BE00 sets x9 and w0 again).
 * ============================================================================ */
    .global sq_imenu_release_entry
    .type   sq_imenu_release_entry, %function
sq_imenu_release_entry:
    Z8_SAVE_CALLER
    ldr w0, [sp, #176]
    ldrh w1, [sp, #180]
    bl  sq_imenu_on_release
    cmp w0, #0
    Z8_RESTORE_CALLER
    b.ne .Lsq_imenu_release_handled
    ldr w9, [sp]
    b   sq_imenu_release_resume
.Lsq_imenu_release_handled:
    b   sq_imenu_release_done
    .size sq_imenu_release_entry, . - sq_imenu_release_entry

/* ============================================================================
 * Hook 26: 0x40CFA3D8 (cmp w0, #0x7) — ProRes 422 1080p 24/25/30p Playback Open
 *   Entered from 0x40CFA3D4 (mov w8, #5) with w0 = fps_id (0..6 from 0x40D02BEC)
 *   and x19 = pr_open_param (0xA0319DCF0). Only callee-saved x19/x21/x25 are live
 *   across the switch; caller-saved registers are dead at both 0x40CFA454 and
 *   0x40CFA7B4. Maps fps_id via sq_pb_prores_1080p_fps() (allowing 24/25/30p
 *   unless SAFE.FLAG is set), stores [x19] = 5 and [x19, #4] = hw_fps, and
 *   resumes at 0x40CFA454 (or 0x40CFA7B4 on negative return).
 * ============================================================================ */
    .global sq_pb_prores_1080p_entry
    .type   sq_pb_prores_1080p_entry, %function
sq_pb_prores_1080p_entry:
    str w8, [x19]
    stp x29, x30, [sp, #-16]!
    bl  sq_pb_prores_1080p_fps
    ldp x29, x30, [sp], #16
    tbnz w0, #31, .Lsq_pr1080_reject
    str w0, [x19, #4]
    b   sq_pb_prores_1080p_ok
.Lsq_pr1080_reject:
    b   sq_pb_prores_1080p_reject
    .size sq_pb_prores_1080p_entry, . - sq_pb_prores_1080p_entry
