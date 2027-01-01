# SPDX-License-Identifier: GPL-3.0-only
"""Checks for the optional adapter's photo and movie checkbox defaults."""
import os
import struct
import unittest

from compat.spaf import relocate_spaf as s


class MaskLayout(unittest.TestCase):
    def test_validate_preimages_and_placement(self):
        image = bytearray(s.MAIN_BYTES)
        before = s._mask_context()
        code = s._mask_code()
        before.update({va: pair[0] for va, pair in code.items()})
        for va, data in before.items():
            image[va-s.BASE:va-s.BASE+len(data)] = data
        s._check_masks(image, final=False)
        for va in before:
            image[va-s.BASE] ^= 1
            with self.subTest(va=hex(va)), self.assertRaisesRegex(ValueError, 'mask preimage'):
                s._check_masks(image, final=False)
            image[va-s.BASE] ^= 1
        ends = []
        for site in (s.MASK_AF, s.MASK_PHOTO, s.MASK_VIDEO, s.MASK_TOGGLE):
            target = s._branch_target(s._u32(code[site][1], 0), site)
            original, new = code[target]
            self.assertEqual(original, bytes(len(new)))
            end = target + len(new)
            self.assertTrue(s.CORE_VA + 1552 <= target < end <= s.ARENA_VA)
            self.assertEqual(s._branch_target(s._u32(new, len(new) - 4), end - 4), site + 4)
            ends.append((target, end))
        self.assertTrue(all(a[1] <= b[0] for a, b in zip(sorted(ends), sorted(ends)[1:])))


@unittest.skipUnless(os.getenv('Z8_SPAF_ARM64') == '1', 'set Z8_SPAF_ARM64=1 with Unicorn installed')
class MaskExecution(unittest.TestCase):
    """Run just the generated helpers, with synthetic registers and two read-only words."""
    def setUp(self):
        import unicorn as uc
        from unicorn import arm64_const as a
        self.a = a
        self.cpu = u = uc.Uc(uc.UC_ARCH_ARM64, uc.UC_MODE_ARM)
        u.mem_map(s.MASK_AF & ~4095, 4096, uc.UC_PROT_READ | uc.UC_PROT_EXEC)
        u.mem_map(s.BANK_LO, 4096, uc.UC_PROT_READ | uc.UC_PROT_EXEC)
        u.mem_map(s.MASK_BASE & ~4095, 4096, uc.UC_PROT_READ)
        for va, (_, code) in s._mask_code().items():
            u.mem_write(va, code)

    def execute(self, site, inputs, changed):
        a, u = self.a, self.cpu
        regs = [getattr(a, f'UC_ARM64_REG_X{i}') for i in range(31)] + [a.UC_ARM64_REG_SP]
        for i, reg in enumerate(regs):
            u.reg_write(reg, inputs.get(i, 0xA000000000000000 + i))
        u.reg_write(a.UC_ARM64_REG_NZCV, 0x90000000)
        u.emu_start(site, site+4, count=20)
        self.assertEqual(u.reg_read(a.UC_ARM64_REG_PC), site+4)
        for i, reg in enumerate(regs):
            if i != changed:
                self.assertEqual(u.reg_read(reg), inputs.get(i, 0xA000000000000000 + i))
        if site != s.MASK_AF:
            self.assertEqual(u.reg_read(a.UC_ARM64_REG_NZCV), 0x90000000)
        return u.reg_read(regs[changed])

    def test_default_first_toggle_deselect_all_and_reselect(self):
        a, u = self.a, self.cpu
        for movie, default, site, bits in (
            (0, 0x5F0, s.MASK_PHOTO, (1,2,4,8,16,32,64,128,256,1024)),
            (1, 0x6F0, s.MASK_VIDEO, (1,16,32,64,128,512,1024)),
        ):
            addr = s.MASK_BASE + 4 + 4 * movie
            for raw in (0, 1, 0x10, 0x400, 0x80000000, 0x12340510, 0xFFFFFFFF, default):
                with self.subTest(movie=movie, raw=hex(raw)):
                    u.mem_write(s.MASK_BASE+4, struct.pack('<2I', 3, 3))
                    u.mem_write(addr, struct.pack('<I', raw))
                    value = default if raw == 0 else 0 if raw == 0x80000000 else raw
                    self.assertEqual(self.execute(site, {9:s.MASK_BASE}, 20), value)
                    for bit in bits:
                        self.assertEqual(self.execute(s.MASK_AF, {8:bit, 9:raw, 24:movie}, 9), value)
                        self.assertEqual(bool(u.reg_read(a.UC_ARM64_REG_NZCV) & (1 << 30)),
                                         not (value & bit))
                        out = self.execute(s.MASK_TOGGLE, {10:bit, 11:raw, 21:addr}, 11)
                        self.assertEqual(out, (value ^ bit) or 0x80000000)
                    self.assertEqual(u.mem_read(addr, 4), struct.pack('<I', raw))
