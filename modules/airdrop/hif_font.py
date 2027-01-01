# SPDX-License-Identifier: GPL-3.0-only
"""Index playback text from the same camera and fitted Stage 3 HIF outlines."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'core/font-cjk'))
import build_cjk_hif as hif
from stock_keys import DIGEST
from face_outlines import outline_offset

# Font[2] is the regular face of the stock menus. Font[18] is bold and only
# fills gaps, otherwise Latin text is a third heavier than the Chinese beside it.
FONTS = (2, 0, 13, 16, 18)


def generate(main, extra, output):
    if sha256(main).hexdigest() != DIGEST:
        raise ValueError('Expected stock C3.11 MAIN')
    labels = Path(__file__).with_name('src').joinpath('labels.h').read_text(encoding='utf-8')
    needed = set(range(32, 127)) | {ord(c) for s in re.findall(r'"([^"]+)"', labels) for c in s}
    glyphs = {}
    sources = Counter()
    fixture = bytearray()
    fitted = bytearray()
    for font in (*FONTS, 'cjk_ext_1', 'cjk_ext_2'):
        blob = (hif.extract_stock_font(main, font) if isinstance(font, int)
                else (extra / f'{font}.hif').read_bytes())
        cmap, offsets = hif.parse_stock_hif_cmap_and_glyphs(blob)
        for cp in sorted(needed - glyphs.keys()):
            if cmap.get(cp) not in offsets:
                continue
            pos = offsets[cmap[cp]]
            glyph, end = hif.decode_hif_glyph(blob, pos)
            advance = glyph['advance']
            if advance is None:
                advance, = struct.unpack_from('<H', blob, 24+2*((glyph['flags'] >> 7) & 3))
            if cp == 32:
                glyphs[cp] = ('0', 16, 0)
                continue
            pos = outline_offset(blob, pos, glyph)
            if pos is None:
                continue
            if isinstance(font, int):
                va, = struct.unpack_from('<Q', main, hif.FONT_PTR_TABLE - hif.BASE + font*8)
                ref = f'AD_RECORD({va + pos}u,{len(fixture)}u)'
                fixture.extend(blob[pos:end])
            else:
                # Keep the small set of fitted UI records local to the relocatable
                # module. Never bind a fixed address in a different feature bank.
                ref = f'ad_fitted+{len(fitted)}'
                fitted.extend(blob[pos:end])
            glyphs[cp] = (ref, round(advance/64), len(glyph['contours']))
            sources[font] += 1
    if needed - glyphs.keys():
        raise ValueError(f'Missing playback glyphs: {sorted(needed-glyphs.keys())}')
    lines = ['/* Local generated HIF index. */', '#ifdef Z8_AIRDROP_HOST_TEST',
             'static const uint8_t ad_fixture[] = {']
    lines += [','.join(map(str, fixture[i:i+32]))+',' for i in range(0, len(fixture), 32)]
    lines += ['};', '#define AD_RECORD(va,off) (ad_fixture+(off))', '#else',
              '#define AD_RECORD(va,off) ((const uint8_t *)(uintptr_t)(va))', '#endif',
              'static const uint8_t ad_fitted[] = {']
    lines += [','.join(map(str, fitted[i:i+32]))+',' for i in range(0, len(fitted), 32)]
    lines += ['};', 'static const AdGlyph ad_glyphs[] = {']
    for cp, (ref, advance, count) in sorted(glyphs.items()):
        lines.append(f'{{{cp},{advance},{count},{ref}}},')
    output.write_text('\n'.join(lines)+'\n};\n', encoding='ascii')
    print(f'AirDrop HIF: {len(glyphs)} outlines, glyph sources {dict(sources)}')


if __name__ == '__main__':
    generate(Path(sys.argv[1]).read_bytes(), Path(sys.argv[2]), Path(sys.argv[3]))
