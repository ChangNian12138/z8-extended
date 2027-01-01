#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Static checks for the optional compat/wav external adapter."""
from __future__ import annotations

import binascii
import hashlib
import json
import struct
import tempfile
import unittest
from pathlib import Path

from compat.wav import livefix, relocate_wav
from core.pipeline.ownership import SpanMap
from core.pipeline.registry import build_plan, load_registry

ROOT = Path(__file__).resolve().parents[1]
WAV = ROOT / 'compat' / 'wav'


class WavAdapterTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.reg = load_registry()

    def test_wav_receipt_keeps_upstream_and_final_artifacts_separate(self):
        from core.pipeline.builder import _wav_receipt

        def module(payload):
            return payload + binascii.crc_hqx(payload, 0).to_bytes(2, 'big')

        upstream = b'upstream-wav'
        original = {
            'payload_bytes': len(upstream), 'payload_sha256': hashlib.sha256(upstream).hexdigest(),
            'module_bytes': len(module(upstream)), 'module_sha256': hashlib.sha256(module(upstream)).hexdigest(),
        }
        guard = b'guard' * 12
        guarded = upstream + guard
        retained = {'eg_before_bytes': 8, 'eg_after_bytes': len(module(guarded)),
                    'safe_guard_bytes': len(guard), 'safe_guard_sha256': hashlib.sha256(guard).hexdigest(),
                    'input_module_sha256': 'a' * 64, 'base_module_sha256': 'b' * 64}
        report = {**original, **retained, 'linked_symbols': {'internal': 1}}
        for payload in (guarded, b'X' + guarded[1:]):  # A later adapter may change bytes in place.
            for eg in (None, module(payload)):
                with self.subTest(payload=payload[:1], main_only=eg is None):
                    receipt = _wav_receipt(report, payload, eg)
                    expected = {**retained, **{'upstream_' + k: v for k, v in original.items()},
                                'payload_bytes': len(payload), 'payload_sha256': hashlib.sha256(payload).hexdigest()}
                    if eg is not None:
                        expected.update(module_bytes=len(payload) + 2, module_sha256=hashlib.sha256(eg).hexdigest())
                    self.assertEqual(receipt, expected)
                    self.assertEqual(report, {**original, **retained, 'linked_symbols': {'internal': 1}})

    def test_wav_receipt_without_optional_upstream_fields(self):
        from core.pipeline.builder import _wav_receipt
        payload = b'final'
        self.assertEqual(_wav_receipt({}, payload, None),
                         {'payload_bytes': len(payload), 'payload_sha256': hashlib.sha256(payload).hexdigest()})

    def test_reject_changed_upstream_adapter_before_patching(self):
        with tempfile.TemporaryDirectory() as t:
            src = Path(t) / 'z8cardwav'
            (src / 'firmware').mkdir(parents=True)
            adapter = src / 'firmware' / 'adapter.c'
            adapter.write_bytes(b'unknown adapter')
            (src / 'source-provenance.json').write_text(json.dumps({
                'files': {'adapter.c': {'adapted_sha256': '0' * 64}}}))
            with self.assertRaisesRegex(ValueError, 'identity changed'):
                livefix.patch_source(Path(t), {})
            self.assertEqual(adapter.read_bytes(), b'unknown adapter')

    def test_live_symbols_are_linker_owned(self):
        for base in (0x4019F020, 0x4145121C):
            owners = SpanMap()
            owners.put(base, base + 0x1000, 'module:live-photo')
            symbols = dict(runtime=base, wanted=base + 0x80, live_shutter_buffer=base + 0x100)
            self.assertEqual(relocate_wav.live_targets(symbols, owners), symbols)
            for key in symbols:
                for va in (0, base - 4, base + 2, base + 0x1000):
                    with self.subTest(name=key, va=va), self.assertRaisesRegex(ValueError, key):
                        relocate_wav.live_targets({**symbols, key: va}, owners)
            owners.put(base + 0x80, base + 0x84, 'module:other')
            self.assertRaisesRegex(ValueError, 'wanted', relocate_wav.live_targets, symbols, owners)

    def test_live_functions_only_from_the_linked_shutter_source(self):
        origins = SpanMap()
        origins.put(0x100, 0x120, 'modules/live-photo/src/audio/live_shutter_z8.c')
        origins.put(0x120, 0x400, 'modules/live-photo/src/audio/other.c')
        symbols = [('runtime', 0x100), ('wanted', 0x104), ('live_shutter_buffer', 0x108)]
        other = [('unknown', 0x110), ('wanted', 0x120), ('runtime', 0x200)]
        self.assertEqual(relocate_wav.live_functions(symbols + other, origins), dict(symbols))
        self.assertEqual(relocate_wav.live_functions(other, origins), {})
        with self.assertRaisesRegex(ValueError, 'Ambiguous.*runtime'):
            relocate_wav.live_functions(symbols + [('runtime', 0x110)], origins)

    def test_disabled_live_hooks_are_both_stock(self):
        off_done = livefix.DONE_VA - livefix.BASE
        off_buffer = livefix.LIVE_BUFFER_SITE - livefix.BASE
        img = bytearray(off_done + 4)
        stock = relocate_wav._encode_b(livefix.LIVE_BUFFER_SITE, livefix.STOCK_BUFFER_TARGET, link=True)
        struct.pack_into('<I', img, off_buffer, stock)
        struct.pack_into('<I', img, off_done, livefix.DONE_PROLOGUE)
        relocate_wav.check_live_disabled(img)
        for offsets in ((off_done,), (off_buffer,), (off_done, off_buffer)):
            for pos in offsets:
                img[pos] ^= 1
            with self.assertRaisesRegex(ValueError, 'Inconsistent Live'):
                relocate_wav.check_live_disabled(img)
            for pos in offsets:
                img[pos] ^= 1

    def test_wav_cannot_claim_live_sites_when_live_is_disabled(self):
        from core.pipeline.resources import areas_for_plan
        for enabled in (False, True):
            plan = build_plan(profile='full', with_wav=True, disable=[] if enabled else ['live-photo'])
            areas = areas_for_plan(plan)
            for site in (livefix.LIVE_BUFFER_SITE, livefix.DONE_VA):
                with self.subTest(enabled=enabled, site=hex(site)):
                    matches = [a for a in areas if a.lo <= site < a.hi and a.allows('compat:wav')]
                    self.assertEqual(len(matches), int(enabled))

    def test_live_hook_preimage_and_destination(self):
        live = dict(runtime=0x4145121C, wanted=0x41451D08, live_shutter_buffer=0x41451420)
        off_done = livefix.DONE_VA - livefix.BASE
        off_buffer = livefix.LIVE_BUFFER_SITE - livefix.BASE
        img = bytearray(off_done + 4)
        targets = dict(m2_done_hook=0x44F6C010, m2_live_buffer_gate=0x44F6C150)
        with self.assertRaisesRegex(SystemExit, 'DONE prologue'):
            livefix.apply_main_hooks(img, targets, live)
        struct.pack_into('<I', img, off_done, livefix.DONE_PROLOGUE)
        with self.assertRaisesRegex(SystemExit, 'buffer callsite'):
            livefix.apply_main_hooks(img, targets, live)
        struct.pack_into('<I', img, off_buffer, relocate_wav._encode_b(
            livefix.LIVE_BUFFER_SITE, live['live_shutter_buffer'], link=True))
        with self.assertRaisesRegex(SystemExit, 'out of range'):
            livefix.apply_main_hooks(img, dict(targets, m2_live_buffer_gate=0x44F6C151), live)
        report = livefix.apply_main_hooks(img, targets, live)
        self.assertEqual(report['live_pcm_limit_bytes'], 65535 * 4)
        self.assertEqual(report['live_buffer_target_va'], hex(live['live_shutter_buffer']))
        self.assertEqual(report['live_wanted_va'], hex(live['wanted']))
        for name, pc, opcode in (('m2_done_hook', livefix.DONE_VA, 0x05),
                                 ('m2_live_buffer_gate', livefix.LIVE_BUFFER_SITE, 0x25)):
            word = struct.unpack_from('<I', img, pc - livefix.BASE)[0]
            self.assertEqual(word >> 26, opcode)
            self.assertEqual(relocate_wav._branch_target(word, pc), targets[name])

    def test_no_unbounded_package_growth(self):
        with self.assertRaisesRegex(ValueError, 'payload size'):
            relocate_wav.verify_grown_package(b'')

    def test_adapter_files_present(self):
        self.assertTrue((WAV / 'relocate_wav.py').is_file())
        self.assertTrue((WAV / 'livefix.py').is_file())
        self.assertTrue((WAV / 'README.md').is_file())
        self.assertTrue((WAV / 'NOTICE.md').is_file())
        for forbidden in ('cardwav.bin', 'adapter.bin', 'cardwav.json', 'patched-eg.bi'):
            self.assertFalse((WAV / forbidden).exists(), f'unexpected checked-in artifact: {forbidden}')

    def test_live_photo_fix_contract(self):
        src = (WAV / 'livefix.py').read_text(encoding='utf-8')
        for needle in ('m2_done_hook', 'm2_live_buffer_gate', '0x40F9D194', '0x40E35138'):
            self.assertIn(needle, src)
        code = (WAV / 'hot.inc').read_text(encoding='utf-8')
        for needle in ('WAV_RUNTIME', 'WAV_WANTED', 'WAV_LIVE_SHUTTER_BUFFER', '262140',
                       'current_pcm()', 'selection_seq', 'live_wanted(void)'):
            self.assertIn(needle, code)
        for stale in ('live_pending', 'live_saved_bytes'):
            self.assertNotIn(stale, code)
        reloc = (WAV / 'relocate_wav.py').read_text(encoding='utf-8')
        self.assertIn('live_fix', reloc)
        self.assertIn('apply_main_hooks', reloc)

    def test_registry_and_plan(self):
        wav = self.reg['compat_adapters']['wav']
        self.assertEqual(wav['upstream_license'], 'GPL-3.0-only')
        self.assertFalse(wav['default_enabled'])
        plan = build_plan(profile='full', with_wav=True)
        self.assertTrue(plan['compat_wav_enabled'])
        plain = build_plan(profile='full')
        self.assertFalse(plain['compat_wav_enabled'])

    def test_adapter_contract(self):
        src = (WAV / 'relocate_wav.py').read_text(encoding='utf-8')
        for needle in ('apply_wav', 'pack_grown', 'read_grown', 'stamp_grown_build_id',
                       '0x4032E130', 'mark2_discovery_label', '0x44F6C000'):
            self.assertIn(needle, src)
        self.assertIn('TEXT_HEAD_VA', src)

    def test_requires_external_checkout(self):
        src = (WAV / 'relocate_wav.py').read_text(encoding='utf-8')
        self.assertIn('--with-wav', (ROOT / 'build.py').read_text(encoding='utf-8'))
        self.assertFalse((WAV / 'z8cardwav').exists())
        self.assertFalse((ROOT / 'z8cardwav').exists())
        self.assertNotIn('z8cardwav/', src)
        self.assertNotIn('z8cardwav/firmware', src)

    def test_required_paths_include_livefix_only_when_wav_enabled(self):
        from core.pipeline.builder import required_paths_for_plan
        livefix = WAV / 'livefix.py'
        for profile in ('full', 'core-no-lut'):
            for with_nfp in (False, True):
                on = required_paths_for_plan(build_plan(profile=profile, with_nfp=with_nfp, with_wav=True))
                off = required_paths_for_plan(build_plan(profile=profile, with_nfp=with_nfp, with_wav=False))
                self.assertIn(livefix, on)
                self.assertNotIn(livefix, off)
                for file in ('layout.py', 'safe_gate.py', 'safe_gate.S', 'hot.py', 'hot.inc', 'abi.c'):
                    self.assertIn(WAV / file, on)
                    self.assertNotIn(WAV / file, off)


if __name__ == '__main__':
    unittest.main()
