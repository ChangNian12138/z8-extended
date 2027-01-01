/* SPDX-License-Identifier: GPL-3.0-only */
/* Preserve all integer registers and condition flags at non-call entry hooks.
 * C helpers compile -mgeneral-regs-only, so SIMD/FP state is untouched. */
.text
#include "../../../core/runtime/media/save_all.inc"
.global live_press_entry
live_press_entry:
 save_all
 bl live_press_notify
 restore_all
 b live_old_movie_press
.macro epoch_entry name, resume
.global \name
\name:
 save_all
 bl live_epoch_notify
 restore_all
 ldr w8,[x0,#4]
 b \resume
.endm
epoch_entry live_start_entry, live_start_resume
epoch_entry live_stop_entry, live_stop_resume
epoch_entry live_hold_entry, live_hold_resume
.global live_pool_wrap
live_pool_wrap:
 save_all
 bl live_pool_notify
 restore_all
 b live_old_pool
/* v39: shutter-sound gate. BL replaces the stock `ldrb w8,[x8]` at 0x40f9cb64
 * (x8 = 0xa03bc7008, the stock mute byte; cbnz w8 follows and takes the stock
 * silent path). x30 already holds the return 0x40f9cb68; the stock function
 * saved its own x30 in the prologue. Returns w8 = stock byte, or 1 to mute. */
.global live_shutter_entry
live_shutter_entry:
 save_all
 ldrb w0,[x8]
 bl live_shutter_gate
 str x0,[sp,#64]
 restore_all
 ret

/* v52 passive wrappers at original BL sites, preserving original arguments,
 * every integer register and NZCV before tail-calling the original function. */
.section .live_extra,"ax"
.global live_shutter_prepare_entry
live_shutter_prepare_entry:
 save_all
 ldrb w1,[x0,#8]
 mov w0,#1
 bl live_shutter_diag
 restore_all
 b live_shutter_prepare
.global live_shutter_fire_entry
live_shutter_fire_entry:
 save_all
 mov w1,w0
 mov w0,#2
 bl live_shutter_diag
 restore_all
 b live_stock_shutter_fire
