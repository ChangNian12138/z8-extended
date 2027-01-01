/* SPDX-License-Identifier: GPL-3.0-only */
.text
/* Direct Pure-EL1 stock trampolines.
 *   0x4032e130 stock insn: mov x9, #0xac48  -> resumes at 0x4032e134
 *   0x40d60ec8 stock insn: stp x25, x24, [sp, #-0x40]! -> resumes at 0x40d60ecc (pb_system_entry) */
.global live_old_menu_text
live_old_menu_text:
 mov x9,#0xac48
 b live_menu_text_resume
.global live_old_system_dispatch
live_old_system_dispatch:
 stp x25,x24,[sp,#-0x40]!
 b live_system_dispatch_resume

/* C0 submission timestamps and file activity serve Face/AF even without capture. */
#include "save_all.inc"
#if !defined(Z8_NO_LIVE_PHOTO) || !defined(Z8_NO_FACE_PRIORITY)
.global live_irq_entry
live_irq_entry:
 save_all
 bl live_irq_notify
 restore_all
 stp x19,x30,[sp,#-16]!
 b live_irq_resume
#endif
#if !defined(Z8_NO_LIVE_PHOTO) || defined(Z8_AF_RUNTIME) || defined(Z8_PHOTO_PIPELINE)
.global live_closed_entry
live_closed_entry:
 strh wzr,[x29,x28]
 save_all
 mov x0,x21
 bl live_closed_notify
 restore_all
 b live_closed_resume
.global z8_dcf_open
z8_dcf_open:
 b live_open_wrap
.global z8_dcf_finalize
z8_dcf_finalize:
 b live_finalize_wrap
.global z8_dcf_event
z8_dcf_event:
 b live_event_wrap
#endif

#if !defined(Z8_NO_LIVE_PHOTO) || defined(Z8_PHOTO_PIPELINE)
.global live_w5_bringup_entry
live_w5_bringup_entry:
 save_all
 bl live_w5_bringup_notify
 restore_all
 sub sp,sp,#0x80
 b live_w5_bringup_resume
/* v69 HangFix Layer 2B: ProRes HW bring-up entry at 0x40cb0f34 (ProRes REC & PB).
 * 0x40cb0f34 takes 0 args and immediately calls 0x40c001f4 (standard AAPCS64),
 * so only x30 needs preservation around live_prores_bringup_notify (which preserves x19..x29). */
.global live_prores_bringup_entry
live_prores_bringup_entry:
 stp x29,x30,[sp,#-16]!
 bl live_prores_bringup_notify
 ldp x29,x30,[sp],#16
 stp x21,x20,[sp,#-0x20]!
 movz x16,#0x0f38
 movk x16,#0x40cb,lsl #16
 br x16
#endif

#if !defined(Z8_NO_LIVE_PHOTO) && !defined(Z8_PHOTO_PIPELINE)
/* Retain only the exposure observer when no photo effects are linked. */
.global z8_np_hook_resize
z8_np_hook_resize:
 save_all
 bl live_exposure_confirm_notify
 restore_all
 stp x28,x27,[sp,#-0x60]!
 ldr x16,=0x40eaafc4
 br x16
#endif
