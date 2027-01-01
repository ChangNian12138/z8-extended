// SPDX-License-Identifier: GPL-3.0-only
// Guards are appended inside the existing card-WAV RX mapping. The hooks at
// the ends of native functions still need their original registers and NZCV.
.text
.p2align 2
// Reserve space below the largest replayed stack frame (0x90). The guard
// must not leave scratch bytes in a newly allocated native stack frame.
.macro start name
    .global guard_\name
guard_\name:
    stp x16, x30, [sp, #-160]!
    bl bypass
.endm
.macro exit_to destination
    ldp x16, x30, [sp], #160
    .global jump_\destination
jump_\destination:
    b \destination
.endm

// Same control block as z8_nf_is_safe_bypass(). Also fail closed while the
// card probe is incomplete. Use only x16 and LR in the caller's saved pair.
bypass:
    str x17, [sp, #-16]!
    ldr x16, =ctrl_base
    ldar w17, [x16]
    ldr w16, =0x31464e5a
    eor w16, w16, w17
    cbnz w16, 1f
    ldr x16, =ctrl_phase
    ldar w17, [x16]
    eor w17, w17, #2
    cbnz w17, 1f
    add x16, x16, #4
    ldar w16, [x16]
    cbnz w16, 1f
    ldr x16, =ctrl_dirty
    ldar w16, [x16]
    and w16, w16, #512  // Z8_NF_ACT_REPROBE
    cbnz w16, 1f
    // Only the probe worker can publish the complemented generation.
    ldr x16, =ctrl_epoch
    ldar w17, [x16]
    ldr x16, =wav_probed
    ldar w16, [x16]
    eon w16, w16, w17
    cbnz w16, 1f
    // The card-change callback may run while reading the publication.
    ldr x16, =ctrl_epoch
    ldar w16, [x16]
    eor w16, w16, w17
    b 2f
1:  mov w16, #1
2:  ldr x17, [sp], #16
    ret

// The caller validates every displaced instruction before emitting this.
.macro replay name, word, drain=0
    start \name
    .if \drain
    // A registered callback may have finished while SAFE was asserted.
    // Permit only the no-I/O registration retirement path in that case.
    cbz w16, 2f
    ldr x16, =wav_used
    ldar w16, [x16]
    cbz w16, 1f
2:
    .else
    cbnz w16, 1f
    .endif
    exit_to wav_\name
1:  ldp x16, x30, [sp], #160
    .inst \word
    .global jump_original_\name
jump_original_\name:
    b original_\name
.endm

// Native START can finish synchronously or defer its callback to STOP.
// Both epilogues overwrite w0 and restore the remaining preserved registers.
.macro finish_notice name, word
    .global guard_\name
guard_\name:
    stp x16, x30, [sp, #-16]!
    ldr x16, =wav_used
    ldar w16, [x16]
    cbz w16, 1f
    bl retire_notice
1:  ldp x16, x30, [sp], #16
    .inst \word
    .global jump_original_\name
jump_original_\name:
    b original_\name
.endm

.macro redirect name
    start \name
    cbnz w16, 1f
    exit_to wav_\name
1:  exit_to original_\name
.endm

// Cold boot has exactly the original Type A-E table in initialized RAM.
// The native list creates widgets before calling the Type refresh. Prepare
// the descriptor from the parent sound page, then recheck it on Type refresh.
// Neither callback may discard a valid list from the current generation.
// The picker owns the last published directory generation. A newly
// probed card must never inherit a previous file list or its labels.
.macro check_list stale
    ldr x16, =ctrl_epoch
    ldar w30, [x16]
    ldr x16, =picker_epoch
    ldar w16, [x16]
    eor w16, w16, w30
    cbnz w16, \stale
.endm

start prepare
    bl prepare_type
    // Only the parent callback can run with a parent page context.
    exit_to original_prepare

start refresh
    bl prepare_type
    cbnz w16, fallback_refresh
    exit_to wav_refresh
fallback_refresh:
    exit_to original_refresh

// Both callers already saved x16 and LR. Preserve NZCV throughout.
prepare_type:
    str x30, [sp, #-16]!
    cbnz w16, restore_builtin
    check_list refresh_builtin
    ldr x16, =0xa028cb040
    ldr x30, [x16, #8]
    ldr x16, =wav_events
    eor x30, x30, x16
    cbnz x30, refresh_builtin
    // An audio restore may already have invalidated the picker's count
    // on a replacement card. Never retain an older published row count.
    ldr x16, =picker_count
    ldar w30, [x16]
    add w30, w30, #6
    ldr x16, =0xa028cb040
    ldrh w16, [x16, #16]
    eor w30, w30, w16
    cbz w30, refresh_active
refresh_builtin:
    ldr x16, =0xa028cb040
    mov w30, #5
    strh w30, [x16, #16]
    dmb ishst
    ldr x30, =wav_rows
    str x30, [x16]
    ldr x30, =wav_events
    str x30, [x16, #8]
    mov w30, #416
    strh w30, [x16, #24]
    strh w30, [x16, #32]
    dmb ishst
    mov w30, #6
    strh w30, [x16, #16]
refresh_active:
    mov w16, #0
    ldr x30, [sp], #16
    ret
restore_builtin:
    ldr x16, =0xa028cb040
    mov w30, #5
    strh w30, [x16, #16]
    dmb ishst
    ldr x30, =0x43d64d94
    str x30, [x16]
    ldr x30, =0x43d64e70
    str x30, [x16, #8]
    mov w30, #480
    strh w30, [x16, #24]
    strh w30, [x16, #32]
    dmb ishst
    mov w16, #1
    ldr x30, [sp], #16
    ret

// A stale custom selection has no native equivalent. Do not let the stock
// handler read it after the row count has shrunk back to five.
start submit
    cbnz w16, fallback_submit
    exit_to wav_submit
fallback_submit:
    cbz x0, skip
    ldr x16, [x0]
    cbz x16, skip
    ldr x30, [x16, #0x50]
    ldr x16, =0xa028cb030
    eor x16, x16, x30
    cbnz x16, skip
    ldr x16, [x0]
    ldrh w30, [x16, #0x32]
    ldrh w16, [x16, #0x58]
    add w16, w16, w30
    sub w16, w16, #5
    tbz w16, #31, skip
    // Honor an explicit A-E selection without persisting anything. A new
    // card epoch (or explicit bind) will make its profile eligible again.
    ldr x16, =ctrl_epoch
    ldar w30, [x16]
    ldr x16, =wav_selected_epoch
    stlr w30, [x16]
    ldr x16, =wav_selected
    mov w30, #2
    stlr w30, [x16]
    exit_to original_submit
skip:
    ldp x16, x30, [sp], #160
    ret

// Keep the previous text chain for all native and z8x IDs. A stale custom
// label is outside the stock table, so return an empty result in bypass.
start label
    cbnz w16, fallback_label
    sub w16, w1, #0xc55
    tbnz w16, #31, active_label
    sub w16, w16, #20
    tbz w16, #31, active_label
    check_list fallback_label
active_label:
    exit_to wav_label
fallback_label:
    sub w16, w1, #0xc54
    tbnz w16, #31, old_label
    sub w16, w16, #21
    tbz w16, #31, old_label
    cbz x2, 1f
    str xzr, [x2]
1:  cbz x3, skip
    str wzr, [x3]
    b skip
old_label:
    exit_to original_label
