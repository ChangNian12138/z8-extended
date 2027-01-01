#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Link a Live descriptor wrapper without borrowing ordinary callback slots."""
from __future__ import annotations

import hashlib
import struct
from pathlib import Path

DONE_VA = 0x40F9D194
DONE_PROLOGUE = 0xA9BF7BF3  # stp x19,x30,[sp,#-0x10]! in stock C3.11/C4.71
LIVE_BUFFER_SITE = 0x40E35138
STOCK_BUFFER_TARGET = 0x40E33838
LIVE_PCM_LIMIT = 262140  # 65535 four-byte frames; Live dispatch accepts 1 segment
BASE = 0x40160000


def _sha(b: bytes | bytearray) -> str:
    return hashlib.sha256(bytes(b)).hexdigest()


def _replace_once(text: str, old: str, new: str, name: str) -> str:
    if text.count(old) != 1:
        raise SystemExit(f'card-WAV live-fix anchor {name!r} matched {text.count(old)} times')
    return text.replace(old, new, 1)


def _branch_word(pc: int, target: int) -> int:
    delta = target - pc
    if delta % 4 or not -(1 << 27) <= delta < (1 << 27):
        raise SystemExit(f'card-WAV live branch out of range: {pc:#x} -> {target:#x}')
    return 0x14000000 | ((delta // 4) & 0x3FFFFFF)


def _branch_target(word: int, pc: int) -> int | None:
    if (word >> 26) not in (0x05, 0x25):
        return None
    imm = word & 0x03FFFFFF
    if imm & 0x02000000:
        imm -= 0x04000000
    return pc + imm * 4


def patch_source(root: Path, live: dict[str, int] | None) -> None:
    """Check and adapt only the staged tree, with or without Live Photo."""
    from . import hot
    hot.patch_source(root, live)


def apply_main_hooks(eg: bytearray, symbols: dict[str, int], live: dict[str, int]) -> dict:
    """Install the two extra main-image hooks and return a report fragment."""
    for symbol in ('m2_done_hook', 'm2_live_buffer_gate'):
        if symbol not in symbols:
            raise SystemExit(f'card-WAV Live Photo symbol missing: {symbol}')
    done_off = DONE_VA - BASE
    done_before = struct.unpack_from('<I', eg, done_off)[0]
    if done_before != DONE_PROLOGUE:
        raise SystemExit(f'unexpected stock DONE prologue at {DONE_VA:#x}: {done_before:#010x}')
    live_off = LIVE_BUFFER_SITE - BASE
    live_before = struct.unpack_from('<I', eg, live_off)[0]
    if _branch_target(live_before, LIVE_BUFFER_SITE) != live['live_shutter_buffer']:
        raise SystemExit('stock live shutter buffer callsite target changed')
    if (live_before & 0xFC000000) != 0x94000000:
        raise SystemExit('stock live shutter buffer callsite is not BL')

    done_word = _branch_word(DONE_VA, symbols['m2_done_hook'])
    live_word = _branch_word(LIVE_BUFFER_SITE, symbols['m2_live_buffer_gate']) | 0x80000000
    struct.pack_into('<I', eg, done_off, done_word)
    struct.pack_into('<I', eg, live_off, live_word)
    if _branch_target(struct.unpack_from('<I', eg, done_off)[0], DONE_VA) != symbols['m2_done_hook']:
        raise SystemExit('DONE hook verification failed')
    if _branch_target(struct.unpack_from('<I', eg, live_off)[0], LIVE_BUFFER_SITE) != symbols['m2_live_buffer_gate']:
        raise SystemExit('live shutter buffer hook verification failed')
    return {
        'live_done_hook_va': hex(symbols['m2_done_hook']),
        'live_done_site': hex(DONE_VA),
        'live_buffer_gate_va': hex(symbols['m2_live_buffer_gate']),
        'live_buffer_site': hex(LIVE_BUFFER_SITE),
        'live_pcm_limit_bytes': LIVE_PCM_LIMIT,
        'live_wanted_runtime_va': hex(live['runtime']),
        'live_wanted_va': hex(live['wanted']),
        'live_buffer_target_va': hex(live['live_shutter_buffer']),
    }
