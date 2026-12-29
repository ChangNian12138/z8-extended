# SPDX-License-Identifier: GPL-3.0-only
"""Unit tests for --ui-backend scene|lvgl and --with-z8ui build switch."""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from core.pipeline.builder import check_paths_for_plan, validate_z8ui_checkout
from core.pipeline.registry import REPO_ROOT, build_plan


def _make_fake_z8ui(root: Path, *, major: int = 9, minor: int = 6, patch: int = 1,
                    omit: set[str] | None = None) -> Path:
    omit = omit or set()
    for sub in ('lvgl', 'port', 'draw_openvg', 'adapter', 'tests'):
        if sub not in omit:
            (root / sub).mkdir(parents=True, exist_ok=True)
    if 'lvgl' not in omit and 'lv_version.h' not in omit:
        ver_h = root / 'lvgl/include/lvgl/lv_version.h'
        ver_h.parent.mkdir(parents=True, exist_ok=True)
        ver_h.write_text(
            f'#define LVGL_VERSION_MAJOR {major}\n'
            f'#define LVGL_VERSION_MINOR {minor}\n'
            f'#define LVGL_VERSION_PATCH {patch}\n',
            encoding='utf-8',
        )
    return root


class UiBackendSwitchTests(unittest.TestCase):
    def test_default_plan_is_scene_and_lvgl_allocates_temp_bank(self):
        from core.pipeline.registry import Z8UI_TEMP_BANK_HI, Z8UI_TEMP_BANK_LO
        p_scene = build_plan(profile='full')
        self.assertEqual(p_scene['ui_backend'], 'scene')
        self.assertFalse(p_scene['ui_direct_paint'])
        self.assertFalse(any(b['name'] == 'z8ui_lvgl' for b in p_scene['banks']))
        self.assertEqual(check_paths_for_plan(p_scene), [])

        for prof in ('full', 'core-no-lut', 'bird-only'):
            p_lvgl = build_plan(profile=prof, ui_backend='lvgl', with_spaf=True)
            self.assertEqual(p_lvgl['ui_backend'], 'lvgl')
            self.assertTrue(p_lvgl['ui_direct_paint'])
            z_banks = [b for b in p_lvgl['banks'] if b['name'] == 'z8ui_lvgl']
            self.assertEqual(len(z_banks), 1)
            self.assertEqual(int(z_banks[0]['lo'], 16), Z8UI_TEMP_BANK_LO)
            self.assertEqual(int(z_banks[0]['hi'], 16), Z8UI_TEMP_BANK_HI)
            self.assertEqual(z_banks[0]['bytes'], 256 * 1024)

    def test_lvgl_temp_bank_rejects_with_nfp(self):
        with self.assertRaises(ValueError):
            build_plan(profile='full', ui_backend='lvgl', with_nfp=True)

    def test_unknown_ui_backend_rejected(self):
        with self.assertRaises(ValueError):
            build_plan(profile='full', ui_backend='slint')

    def test_validate_z8ui_checkout(self):
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            self.assertEqual(validate_z8ui_checkout(_make_fake_z8ui(base / 'ok')), [])
            errs_dir = validate_z8ui_checkout(_make_fake_z8ui(base / 'no_adp', omit={'adapter'}))
            self.assertTrue(any('adapter' in e for e in errs_dir), errs_dir)
            errs_ver = validate_z8ui_checkout(_make_fake_z8ui(base / 'bad_ver', major=9, minor=5, patch=0))
            self.assertTrue(any('9.6.1' in e for e in errs_ver), errs_ver)
            self.assertTrue(validate_z8ui_checkout(None))
            self.assertTrue(validate_z8ui_checkout(base / 'missing'))

    def test_cli_switch_validation_and_check_paths(self):
        r_def = subprocess.run(
            [sys.executable, '-B', str(REPO_ROOT / 'build.py'), '--plan'],
            capture_output=True, text=True, check=True,
        )
        self.assertEqual(json.loads(r_def.stdout)['ui_backend'], 'scene')

        r_need = subprocess.run(
            [sys.executable, '-B', str(REPO_ROOT / 'build.py'), '--ui-backend', 'lvgl', '--plan'],
            capture_output=True, text=True,
        )
        self.assertNotEqual(r_need.returncode, 0)

        with tempfile.TemporaryDirectory() as td:
            z8ui_dir = _make_fake_z8ui(Path(td) / 'Z8UI')
            r_mis = subprocess.run(
                [sys.executable, '-B', str(REPO_ROOT / 'build.py'), '--with-z8ui', str(z8ui_dir), '--plan'],
                capture_output=True, text=True,
            )
            self.assertNotEqual(r_mis.returncode, 0)

            r_ok = subprocess.run(
                [sys.executable, '-B', str(REPO_ROOT / 'build.py'),
                 '--ui-backend', 'lvgl', '--with-z8ui', str(z8ui_dir), '--check-paths'],
                capture_output=True, text=True, check=True,
            )
            payload = json.loads(r_ok.stdout)
            self.assertTrue(payload['ok'])
            self.assertEqual(payload['ui_backend'], 'lvgl')
            self.assertTrue(payload['ui_direct_paint'])


if __name__ == '__main__':
    unittest.main()
