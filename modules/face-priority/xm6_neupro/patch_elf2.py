# SPDX-License-Identifier: GPL-3.0-only
"""Install the face/HD inference kernels in the stock Z8 C3.11 XM6 Core 2 ELF.

The prebuilt 16-byte-reversed payload (`text_z8c2reid_0x42124500.bin`) is built
from the freestanding C/C++ sources and linker script in `src/`.
The optional pose variant uses the same sources with Z8_WITH_POSE18 defined.
"""
import hashlib
from pathlib import Path
import struct

OFFSET = 0x1635120
SIZE = 0x57BD08
STOCK = 'c7787ceda602a291dea500b778aefa682a20a7c6345363d33a3b24fa3bfd041f'
PATCHED = 'd93ddd5152ae26edb9a140a403f0b9f0eef98ae471dfcf7a84d3892522b84d15'
TEXT = Path(__file__).with_name('text_z8c2reid_0x42124500.bin')
TEXT_SHA = 'f34eb90ba69e4cee94b04cee35f720a775a93367596938b301f2b8195a26fe15'
TEXT_SIZE = 26272
POSE_TEXT = TEXT.with_name('text_z8c2pose_0x42124500.bin')
POSE_SHA = '0da717a3b0090ca5dfe59c5b34f59e4222c7ecc3f5e72a2eee920ff05667dc2f'
POSE_SIZE = 28512
POSE_PATCHED = '447ca3ade332fb8571a3c47c68e66d2b14ff1c145d4ffc01b431fb745321c049'
PHOFF = 0x48BFE0
CODE = PHOFF + 12 * 32
SLOTS = 0x468EB4
ENTRIES = (0x42124500, 0x42126000)


def verify(main, enabled=True, *, pose=False):
    elf = main[OFFSET:OFFSET + SIZE]
    digest = hashlib.sha256(elf).hexdigest()
    expected = POSE_PATCHED if pose else PATCHED
    if digest != (expected if enabled else STOCK):
        raise ValueError(f'Unexpected XM6 Core 2 ELF digest: {digest}')
    slots = struct.unpack_from('<II', elf, SLOTS)
    if slots != (ENTRIES if enabled else (0x41D19080,) * 2):
        raise ValueError('Unexpected Core 2 slots 35/36')
    return {'sha256': digest, 'slots_35_36': list(map(hex, slots))}


def apply(main, *, pose=False):
    verify(main, False)
    path, size, checksum = (POSE_TEXT, POSE_SIZE, POSE_SHA) if pose else (TEXT, TEXT_SIZE, TEXT_SHA)
    text = path.read_bytes()
    if len(text) != size or hashlib.sha256(text).hexdigest() != checksum:
        raise ValueError('Invalid Core 2 face inference payload')
    elf = main[OFFSET:OFFSET + SIZE]
    # Relocate the eleven original ELF32 program headers to make room for
    # one additional RX segment. The loader does not need section headers.
    elf[PHOFF:CODE - 32] = elf[52:404]
    elf[52:404] = bytes(352)
    struct.pack_into('<8I', elf, CODE - 32, 1, CODE, ENTRIES[0], ENTRIES[0],
                     size, size, 5, 32)
    struct.pack_into('<II', elf, 28, PHOFF, 0)
    struct.pack_into('<H', elf, 44, 12)
    struct.pack_into('<HH', elf, 48, 0, 0)
    struct.pack_into('<II', elf, SLOTS, *ENTRIES)
    elf[CODE:CODE + size] = text
    if hashlib.sha256(elf).hexdigest() != (POSE_PATCHED if pose else PATCHED):
        raise ValueError('Core 2 relocation failed validation')
    main[OFFSET:OFFSET + SIZE] = elf
