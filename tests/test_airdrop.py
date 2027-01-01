# SPDX-License-Identifier: GPL-3.0-only
"""AirDrop profile, target and offline hardware-mock tests. No camera or radio needed."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from arm64_asm import find_tool
from core.pipeline import zone
from core.pipeline.registry import REPO_ROOT, build_plan

MODULE = REPO_ROOT / 'modules/airdrop'
MANIFEST = zone.load_manifests(REPO_ROOT)['airdrop']


def stock_flags(directory):
    source = os.environ.get('Z8_STOCK_MAIN')
    if not source:
        return []
    header = Path(directory, 'airdrop_keys.h')
    subprocess.run([sys.executable, '-B', MODULE / 'stock_keys.py', source, header], check=True)
    flags = ['-include', str(header)]
    fonts = os.environ.get('Z8_AD_HIF_DIR')
    if fonts:
        subprocess.run([sys.executable, '-B', MODULE / 'hif_font.py', source, fonts,
                        Path(directory, 'airdrop_hif.h')], check=True)
        flags += ['-DZ8_AD_HIF', '-I', directory]
    return flags


class AirDropTests(unittest.TestCase):
    def test_profiles_and_safe_default(self):
        self.assertIn('airdrop', build_plan()['zone_modules'])
        self.assertNotIn('airdrop', build_plan(disable=['airdrop'])['zone_modules'])
        for profile in ('core-no-lut', 'bird-only'):
            self.assertNotIn('airdrop', build_plan(profile=profile)['zone_modules'])
            self.assertIn('airdrop', build_plan(profile=profile, enable=['airdrop'])['zone_modules'])
        self.assertEqual(MANIFEST['config']['magic'], 'ZAD2')
        self.assertEqual(MANIFEST['config']['values'], [{'key': 'mode', 'max': 1}])
        self.assertEqual(MANIFEST['menu']['key'], 'mode')
        self.assertNotIn('choices', MANIFEST['menu'])  # standard Off/On choices

    def test_overlay_glyph_coverage_and_fit(self):
        # Every label must fit one dialog line at the common text size, without shrinking.
        header = (MODULE / 'include/z8_airdrop_ui.h').read_text(encoding='utf-8')
        left, right, em = (int(re.search(rf'#define Z8_AD_{name}\s+(\d+)', header)[1])
                           for name in ('DLG_TEXT_L', 'DLG_TEXT_R', 'TEXT_EM'))
        labels = (MODULE / 'src/labels.h').read_text(encoding='utf-8')
        font = (MODULE / 'src/airdrop_font.inc').read_text(encoding='ascii')
        widths = {chr(int(cp)): int(advance) for cp, advance in
                  re.findall(r'\{(\d+), \d+, (\d+),', font)}
        self.assertTrue(all(chr(c) in widths for c in range(32, 127)))
        for line in re.findall(r'"([^"]+)"', labels):
            self.assertLessEqual(sum(widths[c] for c in line), (right-left) * 32 // em, line)

    def test_freestanding_target(self):
        clang = find_tool('clang')
        if not clang:
            self.skipTest('needs clang')
        with tempfile.TemporaryDirectory() as d:
            for unit in MANIFEST['units']:
                out = Path(d, zone.unit_object('airdrop', unit))
                cmd = zone.compile_command(clang, MODULE, MANIFEST, unit, REPO_ROOT / 'core/include', out)
                if unit == 'src/z8_airdrop_ui.c':
                    cmd[1:1] = stock_flags(d)
                subprocess.run(cmd, check=True)
                self.assertEqual(zone.check_sections('airdrop', zone.object_sections(out.read_bytes())), [])

    def test_body_chunk_target(self):
        clang = find_tool('clang')
        if not clang:
            self.skipTest('needs clang')
        with tempfile.TemporaryDirectory() as d:
            out = Path(d, 'ctrl.o')
            cmd = zone.compile_command(clang, MODULE, MANIFEST, 'src/z8_airdrop_ctrl.c',
                                       REPO_ROOT / 'core/include', out)
            for credit in (False, True):
                flags = ['-DZ8_AD_EARLY_CREDIT'] if credit else []
                objects = {}
                for cap in (None, 128, 160, 192):
                    with self.subTest(cap=cap, credit=credit):
                        define = [] if cap is None else [f'-DZ8_AD_BODY_CHUNK_KIB={cap}']
                        subprocess.run([*cmd, *flags, *define], check=True)
                        objects[cap] = out.read_bytes()
                        self.assertEqual(zone.check_sections('airdrop', zone.object_sections(objects[cap])), [])
                self.assertEqual(objects[None], objects[192])
                self.assertEqual(len(set(objects.values())), 3)
            for cap in (-1, 0, 127, 129, 159, 161, 191, 193, 256, 'invalid'):
                with self.subTest(invalid=cap):
                    result = subprocess.run([*cmd, f'-DZ8_AD_BODY_CHUNK_KIB={cap}'],
                                            capture_output=True, text=True)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn('Z8_AD_BODY_CHUNK_KIB must be', result.stderr)

    def test_sessions_and_ui(self):
        self._run_sessions('address,undefined')

    def test_session_concurrency(self):
        self._run_sessions('thread')

    def test_early_credit(self):
        self._run_sessions('address,undefined', '-DZ8_AD_EARLY_CREDIT')

    def test_internal_payload_precedence(self):
        self._run_sessions('address,undefined', '-DZ8_INTERNAL_FWEXT')

    def test_internal_early_credit(self):
        self._run_sessions('address,undefined', '-DZ8_INTERNAL_FWEXT', '-DZ8_AD_EARLY_CREDIT')

    def test_internal_early_credit_concurrency(self):
        self._run_sessions('thread', '-DZ8_INTERNAL_FWEXT', '-DZ8_AD_EARLY_CREDIT')

    def test_alternate_body_chunks(self):
        for cap in (128, 160):
            for credit in (False, True):
                with self.subTest(cap=cap, credit=credit):
                    flags = ['-DZ8_AD_EARLY_CREDIT'] if credit else []
                    self._run_sessions('address,undefined', f'-DZ8_AD_BODY_CHUNK_KIB={cap}', *flags)

    def _run_sessions(self, sanitizer, *defines):
        cc = shutil.which(os.environ.get('CC', 'clang'))
        if not cc:
            self.skipTest(f'needs a C compiler with -fsanitize={sanitizer}')
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d, 'test_airdrop')
            subprocess.run([cc, *stock_flags(d), '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                            f'-fsanitize={sanitizer}', '-fno-sanitize-recover=all',
                            '-fno-omit-frame-pointer', '-DZ8_AIRDROP_HOST_TEST', *defines,
                            '-I', MODULE / 'include', MODULE / 'src/z8_airdrop_ctrl.c', MODULE / 'src/z8_airdrop_ui.c',
                            REPO_ROOT / 'tests/test_z8_airdrop_host.c', '-pthread', '-o', exe], check=True)
            subprocess.run([exe], cwd=d, check=True, timeout=90)
            self.assertGreaterEqual(len(list(Path(d, 'previews').glob('*.png'))), 11)


if __name__ == '__main__':
    unittest.main()
