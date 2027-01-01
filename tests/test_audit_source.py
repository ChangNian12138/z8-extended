# SPDX-License-Identifier: GPL-3.0-only
"""Source tree cleanliness, secret guard, and cross-repo decoupling audit test."""
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from verify import audit_adapter_paths, audit_source_tree, audit_text_file_bytes


class SourceAuditTests(unittest.TestCase):
    def test_source_tree_clean(self):
        res = audit_source_tree()
        self.assertTrue(res['passed'], f"Audit violations: {res['violations']}")
        self.assertGreater(res['files_audited'], 100)

    def test_unregistered_composer_is_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            adapter = root / 'compat' / 'example'
            adapter.mkdir(parents=True)
            registry = {'compat_adapters': {'example': {'path': 'compat/example'}}}
            (adapter / 'apply.py').touch()
            self.assertEqual(audit_adapter_paths(root, registry), [])
            other = root / 'compat' / 'prebuilt'
            other.mkdir()
            (other / 'compose.py').touch()
            self.assertEqual(audit_adapter_paths(root, registry),
                             ['Unregistered external adapter directory: compat/prebuilt'])

    def test_crlf_rejected_and_lf_allowed(self):
        self.assertEqual(audit_text_file_bytes('README.md', '.md', b'line1\nline2\n'), [])
        bad = audit_text_file_bytes('README.md', '.md', b'line1\r\nline2\r\n')
        self.assertTrue(any('CRLF' in v for v in bad), f"Expected CRLF violation, got {bad}")


if __name__ == '__main__':
    unittest.main()
