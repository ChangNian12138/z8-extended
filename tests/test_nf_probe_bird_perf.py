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


def _count(n: int, last: int, mx: int, total: int) -> bytes:
    return struct.pack("<III4xQ", n, last, mx, total)


def _perf_block(hz: int = 24_000_000, magic: int = probe.MAGIC_BIRD_PERF, version: int = 2,
                read_at: int = 0x80, read: tuple = (4, 12_000, 96_000, 240_000)) -> bytes:
    """Version 2 layout: header, turn, track, rules, padding, read on its own cache line.
    turn: 1000, 2000 us, mean 1500 us.  read: last 500, max 4000, mean 2500 us."""
    raw = struct.pack("<4I", magic, version, hz, 0)
    raw += _count(2, 24_000, 48_000, 72_000)
    raw += _count(0, 0, 0, 0) + _count(0, 0, 0, 0)
    raw += bytes(read_at - len(raw))
    raw += _count(*read)
    raw += bytes(probe.BIRD_PERF_BYTES - len(raw))         # what lies behind is not read
    return raw


def _anchor(mem_ptr: int, magic: int = probe.MAGIC_BIRD_ANCHOR) -> bytes:
    return struct.pack("<IIQ", magic, 0, mem_ptr)


class BirdPerfDecodeTests(unittest.TestCase):
    def test_decodes_counts_and_converts_ticks(self) -> None:
        mem = 0xA1000_0000
        out = probe.decode_bird_perf(_FakeReader({probe.ADDR_BIRD_ANCHOR: _anchor(mem), mem: _perf_block()}))
        self.assertEqual(out["state"], "ok")
        self.assertTrue(out["anchor_ok"])
        self.assertEqual((out["version"], out["counter_hz"]), (2, 24_000_000))
        turn = out["turn"]
        self.assertEqual((turn["n"], turn["last_us"], turn["max_us"], turn["mean_us"]), (2, 1000.0, 2000.0, 1500.0))
        read = out["read"]
        self.assertEqual((read["n"], read["last_us"], read["max_us"], read["mean_us"]), (4, 500.0, 4000.0, 2500.0))
        self.assertTrue(read["consistent"])
        self.assertEqual((out["track"]["n"], out["rules"]["n"]), (0, 0))
        self.assertIsNone(out["track"]["mean_us"])

    def test_read_lies_on_its_own_cache_line(self) -> None:
        # the worker on CPU 1 writes turn, track and rules; the focus task writes read.  They must not share a 64 B line.
        self.assertEqual(probe.BIRD_PERF_OFFSETS[3] // 64, 2)
        self.assertTrue(all(off // 64 < 2 for off in probe.BIRD_PERF_OFFSETS[:3]))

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

    def test_old_version_is_reported_not_decoded(self) -> None:
        # version 1 (before the cache line fix) has `read` at +0x58: decoding it with the v2 offsets would invent numbers
        mem = 0xA1000_0000
        out = probe.decode_bird_perf(_FakeReader({probe.ADDR_BIRD_ANCHOR: _anchor(mem), mem: _perf_block(version=1, read_at=0x58)}))
        self.assertNotIn("turn", out)
        self.assertEqual(out["version"], 1)
        self.assertIn("version 1", out["state"])

    def test_zero_counter_rate_is_rejected(self) -> None:
        mem = 0xA1000_0000
        out = probe.decode_bird_perf(_FakeReader({probe.ADDR_BIRD_ANCHOR: _anchor(mem), mem: _perf_block(hz=0)}))
        self.assertNotIn("turn", out)
        self.assertIn("counter rate", out["state"])

    def test_torn_snapshot_is_flagged(self) -> None:
        # the reader can catch a count half updated (last written before max): then last exceeds max
        mem = 0xA1000_0000
        out = probe.decode_bird_perf(_FakeReader({probe.ADDR_BIRD_ANCHOR: _anchor(mem), mem: _perf_block(read=(4, 96_000, 48_000, 240_000))}))
        self.assertFalse(out["read"]["consistent"])
        self.assertTrue(out["turn"]["consistent"])

    def test_pointer_outside_ram_is_not_read(self) -> None:
        out = probe.decode_bird_perf(_FakeReader({probe.ADDR_BIRD_ANCHOR: _anchor(0x4000_0000)}))
        self.assertIn("no memory", out["state"])


if __name__ == "__main__":
    unittest.main()