/* SPDX-License-Identifier: GPL-3.0-only */
/* Compile-only contract for the external adapter and the assembly guards. */
#include "z8_nf_shared.h"
_Static_assert(Z8_NF_CTRL_VA == UINT64_C(0xA1171B090) &&
               Z8_NF_CTRL_MAGIC == UINT32_C(0x31464E5A) && Z8_NF_BOOT_ACTIVE == 2 &&
               Z8_NF_ACT_REPROBE == 512, "WAV probe contract");
_Static_assert(offsetof(Z8NfControlState, magic) == 0 &&
               offsetof(Z8NfControlState, boot_phase) == 4 &&
               offsetof(Z8NfControlState, safe_bypass) == 8 &&
               offsetof(Z8NfControlState, save_dirty_mask) == 52 &&
               offsetof(Z8NfControlState, card_change_seen) == 72, "WAV control offsets");
_Static_assert(Z8_NF_WAV_PROBED_VA == UINT64_C(0xA04B8AFFC), "WAV probe publication");
#if WAV_HAS_LIVE
#include "runtime.h"
_Static_assert(offsetof(struct live_runtime, shutter.phase) == 0x5c18 &&
               offsetof(struct live_runtime, shutter.tone) == 0x5c20 &&
               offsetof(struct live_runtime, shutter.wake_generation) == 0x5c28 &&
               offsetof(struct live_runtime, shutter.wake_cancel) == 0x5c2c,
               "Live shutter ownership fields changed");
#endif
