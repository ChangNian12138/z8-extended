# SPDX-License-Identifier: GPL-3.0-only
"""Exercise disabled menu text checks without a firmware image."""
import struct
import unittest
from unittest.mock import patch

import check_feature_residue as residue


def wide(text):
    return (text + '\0').encode('utf-16-le')


class MenuResidueTests(unittest.TestCase):
    def setUp(self):
        self.va = residue.zone.ZONE[0]
        self.image = bytearray(1024)
        self.base = bytearray(1024)
        self.link_map = f'{self.va + 128:x} {self.va + 128:x} 180 2 <internal>:(.rodata.str2.2)\n'
        self.suffixes = []
        pos = 128
        for i, name in enumerate(('k_fs_wysi', 'k_lt_prev')):
            slot = 32 * i
            address = self.va + slot
            self.link_map += (f'{address:x} {address:x} 20 8 '
                              f'obj/v71nf_ext_ext_menu_ui.c.o:(.rodata.{name})\n')
            for j, text in enumerate(residue.CORE_LABELS[name]):
                struct.pack_into('<Q', self.image, slot + j * 8, self.va + pos)
                self.image[pos:pos + len(text)] = text
                pos += len(text)
                if j == 0:
                    self.assertTrue(text.endswith(wide('Preview')))
                    self.suffixes.append(self.va + pos - len(wide('Preview')))

    def found(self, needle=wide('Preview')):
        with patch.object(residue, 'BASE', self.va):
            labels = residue.linked_core_labels(self.image, self.link_map)
        return residue.has_residue(self.image, self.base, self.image[:768], needle, labels)

    def test_two_longer_labels_do_not_imply_a_voice_option(self):
        self.assertFalse(self.found())

    def test_standalone_option_including_before_the_shared_strings(self):
        for offset in (72, 600):
            with self.subTest(offset=offset):
                text = wide('Preview')
                self.image[offset:offset + len(text)] = text
                self.assertTrue(self.found())
                self.image[offset:offset + len(text)] = bytes(len(text))

    def test_pointer_into_either_suffix_is_not_exempt(self):
        for address in self.suffixes:
            with self.subTest(address=address):
                struct.pack_into('<Q', self.image, 810, address)
                self.assertTrue(self.found())

    def test_duplicated_long_string_without_a_proven_owner(self):
        text = wide('Live View Preview')
        self.image[600:600 + len(text)] = text
        self.assertTrue(self.found())

    def test_exact_label_is_not_a_suffix(self):
        self.assertTrue(self.found(wide('Viewfinder Preview')))

    def test_missing_provenance_is_not_an_exemption(self):
        original = self.link_map
        for part in ('k_fs_wysi', 'v71nf_ext_ext_menu_ui.c.o', '.rodata.str2.2'):
            with self.subTest(part=part):
                self.link_map = original.replace(part, 'other')
                self.assertTrue(self.found())

    def test_wrong_pointer_or_changed_label(self):
        for offset in (0, 8, 128):
            with self.subTest(offset=offset):
                self.image[offset] ^= 2
                self.assertTrue(self.found())
                self.image[offset] ^= 2

    def test_outside_zone_still_counts_against_stock(self):
        text = wide('Preview')
        self.image[810:810 + len(text)] = text
        self.assertTrue(self.found())
        self.base[810:810 + len(text)] = text
        self.assertFalse(self.found())

    def test_magic_and_file_stem_in_zone(self):
        for needle in (b'VAG1', b'AIAGENT\0'):
            with self.subTest(needle=needle):
                self.image[660:660 + len(needle)] = needle
                self.assertTrue(self.found(needle))
