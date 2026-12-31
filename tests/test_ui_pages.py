# SPDX-License-Identifier: GPL-3.0-only
"""core/ui/pages.def is the one index of menu pages: check the index itself."""
from __future__ import annotations

import re
import unittest

from core.pipeline.builder import check_paths_for_plan, ui_page_sources
from core.pipeline.registry import REPO_ROOT, build_plan

ENTRY = re.compile(r'^Z8UI_(PAGE|LEGACY)\((\w+),\s*(\d+)(?:,\s*(\w+),\s*"([^"]+)")?\)$')


class MenuPageIndexTests(unittest.TestCase):
    def setUp(self):
        text = (REPO_ROOT / 'core/ui/pages.def').read_text(encoding='utf-8')
        self.lines = [line for line in text.splitlines() if line.startswith('Z8UI_')]
        self.entries = [ENTRY.match(line) for line in self.lines]

    def test_every_line_is_understood(self):
        self.assertEqual([l for l, m in zip(self.lines, self.entries) if not m], [])

    def test_ids_and_numbers_are_unique_without_gaps(self):
        ids = [m[2] for m in self.entries]
        self.assertEqual(len(ids), len(set(ids)))
        self.assertEqual(sorted(int(m[3]) for m in self.entries), list(range(len(ids))))

    def test_sources_match_the_files(self):
        listed = set(ui_page_sources(frozenset({'Z8_UI_PLUGIN_MANAGER'})))
        found = {p.relative_to(REPO_ROOT).as_posix()
                 for pattern in ('core/ui/*_page.c', 'modules/*/ui/*_page.c') for p in REPO_ROOT.glob(pattern)}
        self.assertEqual(listed, found, 'pages.def and the *_page.c files differ')
        for m in self.entries:
            if m[1] == 'PAGE':
                source = (REPO_ROOT / m[5]).read_text(encoding='utf-8')
                self.assertIn(f'Z8UI_DEFINE_PAGE({m[4]}, ', source)

    def test_builder_requires_them(self):
        self.assertEqual(check_paths_for_plan(build_plan(profile='full')), [])


if __name__ == '__main__':
    unittest.main()
