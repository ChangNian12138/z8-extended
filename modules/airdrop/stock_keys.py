# SPDX-License-Identifier: GPL-3.0-only
"""Prepare grayscale playback controls from the user's C3.11 MAIN in the build directory."""
from hashlib import sha256
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'core/font-cjk'))
from face_outlines import _crop_tight_l8, _extract_stock_bmp, _hstack_l8

DIGEST = '2b43a31c9de838f84b12416de4348a7004e65be07f853ec56ec2b10f3a8e3853'
# Menu's two halves share the middle columns. Crop only after joining them.
KEYS = {'MENU': (0x172, 0x173), 'OK': (0x92,),
        'INFO': (0x37D,), 'NEXT': (0x126F,), 'WARN': (0x1478,)}


def generate(source, output):
    main = source.read_bytes()
    if sha256(main).hexdigest() != DIGEST:
        raise ValueError('AirDrop controls require the unmodified Z8 C3.11 MAIN')
    lines = ['/* Generated from local stock firmware. Do not distribute. */',
             '#define Z8_AD_STOCK_KEYS 1']
    for name, ids in KEYS.items():
        parts = [_extract_stock_bmp(main, i) for i in ids]
        w, h, buf = _crop_tight_l8(*_hstack_l8(parts))
        if not (0 < w <= 64 and 0 < h <= 48):
            raise ValueError(f'Unexpected dimensions for {name}')
        lines.append(f'static const unsigned char ad_{name}[{h}][{w}] = {{')
        for y in range(h):
            lines.append('{' + ','.join(map(str, buf[y*w:(y+1)*w])) + '},')
        lines.append('};')
    output.write_text('\n'.join(lines) + '\n', encoding='ascii')


if __name__ == '__main__':
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
