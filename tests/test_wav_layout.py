# SPDX-License-Identifier: GPL-3.0-only
"""Check the WAV extension with synthetic MAIN buffers. No external checkout."""
from __future__ import annotations

import json
import mmap
import struct
import unittest
from pathlib import Path

from compat.wav.layout import check_layout

BASE = 0x40160000
ROOT = Path(__file__).resolve().parents[1]
RECORDS = """*** Dumping AST Record Layout
    0 | struct state
   92 |   uint32_t used
 1476 |   uint32_t selected
 1508 |   uint32_t cxx_tail_requests
 1512 |   uint32_t[2] reserved_live
 1520 |   uint32_t selection_seq
 1524 |   uint32_t selected_epoch
 1528 |   uint32_t io_busy
 1532 |   uint32_t io_epoch
      | [sizeof=1536, align=8]

*** Dumping AST Record Layout
    0 | struct picker
 4676 |   uint8_t[26][44] rows
 6404 |   uint16_t[20] diagnostic_label
 6444 |   uint32_t card_epoch
      | [sizeof=6448, align=8]
"""
REGULAR = RECORDS.replace('reserved_live', 'reserved_regular')


def _put(image, va, data):
    image[va - BASE:va - BASE + len(data)] = data


def _images(before, after):
    rows = bytes(range(220))
    events = bytes(range(40))
    classes = bytes(i % 253 for i in range(0xC40))
    tail = b'Ver.04.71.xx\0'
    for image in (before, after):
        _put(image, 0x43D64D94, rows)
        _put(image, 0x43D64E70, events)
        _put(image, 0x4320A3CC, classes)
        _put(image, 0x44F64950, tail)

    _put(before, 0x401680E8, struct.pack('<Q', 0x208E000))
    _put(before, 0x44F16050, struct.pack('<IIQQQ', 1, 15, 0xA02AB5000, 0xA02AB5000, 0))
    _put(before, 0x44F16110, struct.pack('<IIQQQ', 2, 13, 0x44F20000, 0x44F64950, 0x44F20000))
    _put(before, 0x44D36040, struct.pack('<QQH6xH6xH', 0x43D64D94, 0x43D64E70, 5, 480, 480))
    _put(before, 0x403EE460, struct.pack('<4I', 0xD2947980, 0xF2A86400, 0xF2C00000, 0xF2E00000))

    _put(after, 0x401680E8, struct.pack('<Q', 0x2090000))
    _put(after, 0x44F16050, struct.pack('<IIQQQ', 2, 15, 0x44F6C000, 0x44F71000, 0x44F6C000))
    _put(after, 0x44F16110, struct.pack('<IIQQQ', 2, 13, 0x44F20000, 0x44F6C000, 0x44F20000))
    _put(after, 0x44D36040, struct.pack('<QQH6xH6xH', 0x43D64D94, 0x43D64E70, 5, 480, 480))
    _put(after, 0x403EE460, struct.pack('<4I', 0xD2896800, 0xF2A89EC0, 0xF2C00000, 0xF2E00000))
    extra = bytearray(rows[-44:])
    struct.pack_into('<H', extra, 0, 0xC54)
    struct.pack_into('<I', extra, 24, 0x7E20)
    _put(after, 0x44F64960, rows + extra)
    _put(after, 0x44F64A70, events + events[:8] * 21)
    _put(after, 0x44F64B40, classes + classes[0x925:0x926] * 41)
    _put(after, 0x44F6C000, b'code')
    after[-13:] = tail


class TestWavLayout(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Only populated pages consume physical memory.
        cls.before = mmap.mmap(-1, 0x44F6495D - BASE)
        cls.addClassCleanup(cls.before.close)
        cls.after = mmap.mmap(-1, 0x44F70A25 - BASE)
        cls.addClassCleanup(cls.after.close)
        _images(cls.before, cls.after)
        registry = json.loads((ROOT / 'modules/registry.json').read_text(encoding='utf-8'))
        resources = json.loads((ROOT / 'modules/resources.json').read_text(encoding='utf-8'))
        cls.banks = {b['name']: (int(b['lo'], 16), int(b['hi'], 16))
                     for b in registry['compat_adapters']['wav']['relocated_banks']}
        cls.state, = [d for d in resources['dram'] if d['owner'] == 'compat:wav']

    def check(self, **changes):
        kwargs = dict(image=self.after, before=self.before, banks=self.banks, state=self.state,
                      record_layouts=RECORDS, live=True)
        return check_layout(**{**kwargs, **changes})

    def reject_mutation(self, image, va, message):
        at = va - BASE
        with self.subTest(va=hex(va), before=image is self.before):
            image[at] ^= 1
            try:
                with self.assertRaisesRegex(ValueError, message):
                    self.check()
            finally:
                image[at] ^= 1

    def test_live_and_regular(self):
        receipt = self.check()
        self.assertEqual(receipt['bss_bytes'], 8192)
        self.assertEqual(receipt['ttbr'], '0xa04b8c000')
        self.assertEqual((receipt['state_free_bytes'], receipt['picker_free_bytes']), (0, 204))
        self.assertEqual(receipt['tables_end'], '0x44f657a9')
        self.assertEqual(receipt['rx_end'], '0x44f71000')
        self.assertTrue(receipt['preimage_checked'] and receipt['records_checked'])
        self.assertEqual(self.check(live=False, record_layouts=REGULAR)['state_free_bytes'], 0)
        self.assertEqual(self.check(record_layouts=RECORDS.replace('\n', '\r\n')), receipt)
        json.dumps(receipt)

    def test_readback_without_compiler_evidence(self):
        receipt = check_layout(self.after, banks=self.banks, state=self.state)
        self.assertFalse(receipt['preimage_checked'] or receipt['records_checked'])
        self.assertNotIn('state_bytes', receipt)
        with self.assertRaisesRegex(ValueError, 'Clang'):
            self.check(record_layouts=None)

    def test_records_are_unambiguous_and_fit_their_own_slots(self):
        for text in ('', RECORDS * 2, REGULAR, RECORDS.replace('1512', '1516'),
                     RECORDS.replace('1524', '1528'), RECORDS.replace('6444', '6446'),
                     RECORDS.replace('1536', '1544'), RECORDS.replace('6448', '6656'),
                     RECORDS.replace('1520', '1512'), RECORDS.replace('1520', '1544'),
                     RECORDS.replace('6448', '6664'), RECORDS.replace('6448', '6440'),
                     RECORDS.replace('align=8', 'align=4'), RECORDS.replace('4676', '5400'),
                     RECORDS.replace('[26]', '[25]'), RECORDS.replace('6404', '63999')):
            with self.subTest(layout=text), self.assertRaises(ValueError):
                self.check(record_layouts=text)
        with self.assertRaisesRegex(ValueError, 'Live Photo state'):
            self.check(live=False)

    def test_sixth_page_and_trailer_share_the_bank(self):
        limit = 0x44F72000
        with mmap.mmap(-1, limit - BASE + 1) as buf:
            _images(self.before, buf)
            struct.pack_into('<Q', buf, 0x44F16060 - BASE, limit)
            # Last aligned code word followed by the 13-byte identity.
            with memoryview(buf)[:-4] as last:
                last[-13:] = self.after[-13:]
                self.assertEqual(self.check(image=last)['rx_end'], hex(limit))
            with self.assertRaisesRegex(ValueError, 'extent'):
                self.check(image=buf)
            with memoryview(buf)[:-1] as unaligned, self.assertRaisesRegex(ValueError, 'extent'):
                self.check(image=unaligned)
            struct.pack_into('<Q', buf, 0x44D36040 - BASE, 0x44F64960)
            with memoryview(buf)[:-4] as last, self.assertRaisesRegex(ValueError, 'menu'):
                self.check(image=last)

    def test_registered_owners_and_bounds(self):
        for bad in (dict(owner='core'), dict(lo='0xA04B88FF8'), dict(hi='0xA04B8B008'),
                    dict(fields=[]), dict(fields=['0xA04B89608'])):
            with self.subTest(change=bad), self.assertRaisesRegex(ValueError, 'state reservation'):
                self.check(state={**self.state, **bad})
        for bad in (dict(wav_tables=(0x44F6495D, 0x44F657AC)),
                    dict(wav_tables=(0x44F64960, 0x44F657A8)),
                    dict(wav_adapter=(0x44F6C004, 0x44F71000)),
                    dict(wav_adapter=(0x44F6C000, 0x44F71000)),
                    dict(wav_adapter=(0x44F6C000, 0x44F73000)),
                    dict(wav_adapter=(0x44F6C000, 0x44F70000))):
            with self.subTest(change=bad), self.assertRaises(ValueError):
                self.check(banks={**self.banks, **bad})

    def test_bss_mapping_and_preimages(self):
        for image in (self.before, self.after):
            self.reject_mutation(image, 0x401680E8, 'BSS')
            for va, kind in ((0x44F16050, 'RX'), (0x44F16110, 'RO')):
                for field in (0, 4, 8, 16, 24):
                    self.reject_mutation(image, va + field, kind)
            for field in (0, 8, 16, 24, 32):
                self.reject_mutation(image, 0x44D36040 + field, 'menu')
            for field in range(0, 16, 4):
                self.reject_mutation(image, 0x403EE460 + field, 'classifier')
        for va in (0x44D36052, 0x44D3605A, 0x44D36062):
            self.reject_mutation(self.after, va, 'neighbors')
        for va in (0x43D64D94, 0x43D64E70, 0x4320A3CC):
            self.reject_mutation(self.before, va, 'preimage')

    def test_mapping_rounds_only_the_code_to_pages(self):
        # If the code ends exactly on a page, its trailing 13 bytes must not
        # silently turn the following page into executable memory.
        at = 0x44F16060 - BASE
        rx_end = self.after[at:at + 8]
        with memoryview(self.after)[:0x44F70000 - BASE + 13] as shorter:
            tail = bytes(shorter[-13:])
            shorter[-13:] = self.after[-13:]
            try:
                with self.assertRaisesRegex(ValueError, 'RX'):
                    self.check(image=shorter)
                struct.pack_into('<Q', shorter, at, 0x44F70000)
                self.assertEqual(self.check(image=shorter)['rx_end'], '0x44f70000')
            finally:
                shorter[-13:] = tail
                shorter[at:at + 8] = rx_end

    def test_original_and_extended_tables(self):
        for va in (0x44F64960, 0x44F64960 + 220, 0x44F64960 + 244, 0x44F64A67):
            self.reject_mutation(self.after, va, 'sound rows')
        for va in (0x44F64A70, 0x44F64A70 + 40, 0x44F64B3F):
            self.reject_mutation(self.after, va, 'event bindings')
        for va in (0x44F64B40, 0x44F64B40 + 0xC40, 0x44F657A8):
            self.reject_mutation(self.after, va, 'classifier')

    def test_all_padding_and_tail(self):
        for va in (0x44F6495D, 0x44F6495F, 0x44F64A68, 0x44F64A6F,
                   0x44F657A9, 0x44F657AB, 0x44F657AC, 0x44F6BFFF):
            self.reject_mutation(self.after, va, 'padding')
        self.reject_mutation(self.after, 0x44F70A24, 'trailer')
        with self.assertRaisesRegex(ValueError, 'extent'):
            self.check(image=b'')
        with self.assertRaisesRegex(ValueError, 'input MAIN'):
            self.check(before=b'')


if __name__ == '__main__':
    unittest.main()
