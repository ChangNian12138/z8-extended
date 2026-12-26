#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 YCX81 (z8-extended)
"""Unit tests for z8_nf_probe.decode_bird_perf (timing of the bird AF worker), with a fake reader."""
from __future__ import annotations

import struct
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "modules" / "usb-diag" / "host"))

import z8_nf_probe as probe  # noqa: E402


class _FakeReader:
    def __init__(self, blocks: dict[int, bytes]) -> None:
        self.blocks = blocks

    def read(self, addr: int, n: int) -> bytes:
        for base, data in self.blocks.items():
            if base <= addr and addr + n <= base + len(data):
                return data[addr - base : addr - base + n]
        raise AssertionError(f"unexpected read {addr:#x}+{n}")


def _perf_block(hz: int = 24_000_000, magic: int = probe.MAGIC_BIRD_PERF) -> bytes:
    raw = struct.pack("<4I", magic, 1, hz, 0)
    raw += struct.pack("<III4xQ", 2, 24_000, 48_000, 72_000)      # turn: 1000, 2000 and a mean of 1500 us
    for _ in range(3):
        raw += struct.pack("<III4xQ", 0, 0, 0, 0)
    assert len(raw) == probe.BIRD_PERF_BYTES
    return raw


def _anchor(mem_ptr: int, magic: int = probe.MAGIC_BIRD_ANCHOR) -> bytes:
    return struct.pack("<IIQ", magic, 0, mem_ptr)


class BirdPerfDecodeTests(unittest.TestCase):
    def test_decodes_counts_and_converts_ticks(self) -> None:
        mem = 0xA1000_0000
        out = probe.decode_bird_perf(_FakeReader({probe.ADDR_BIRD_ANCHOR: _anchor(mem), mem: _perf_block()}))
        self.assertEqual(out["state"], "ok")
        self.assertTrue(out["anchor_ok"])
        self.assertEqual(out["counter_hz"], 24_000_000)
        turn = out["turn"]
        self.assertEqual((turn["n"], turn["last_us"], turn["max_us"], turn["mean_us"]), (2, 1000.0, 2000.0, 1500.0))
        self.assertEqual((out["track"]["n"], out["rules"]["n"], out["read"]["n"]), (0, 0, 0))
        self.assertIsNone(out["read"]["mean_us"])

    def test_no_memory_published_yet(self) -> None:
        out = probe.decode_bird_perf(_FakeReader({probe.ADDR_BIRD_ANCHOR: _anchor(0, magic=0)}))
        self.assertNotIn("turn", out)
        self.assertFalse(out["anchor_ok"])
        self.assertIn("no memory", out["state"])

    def test_pointer_without_the_timing_block(self) -> None:
        mem = 0xA1000_0000
        out = probe.decode_bird_perf(_FakeReader({probe.ADDR_BIRD_ANCHOR: _anchor(mem), mem: _perf_block(magic=0xDEADBEEF)}))
        self.assertNotIn("turn", out)
        self.assertIn("no timing block", out["state"])

    def test_pointer_outside_ram_is_not_read(self) -> None:
        out = probe.decode_bird_perf(_FakeReader({probe.ADDR_BIRD_ANCHOR: _anchor(0x4000_0000)}))
        self.assertIn("no memory", out["state"])


if __name__ == "__main__":
    unittest.main()