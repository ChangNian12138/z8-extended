# SPDX-License-Identifier: GPL-3.0-only
"""Audit the actual AArch64 objects in a Bird AF build using llvm-objdump."""
from __future__ import annotations

import argparse
from collections import Counter
from pathlib import Path
import re
import subprocess

REGISTER = re.compile(r'\b(?:[bhsdqv]\d+|fpcr|fpsr)\b')
INSTRUCTION = re.compile(r'^\s*[0-9a-f]+:\s+([a-z][a-z0-9.]*)\s*(.*)$')
UNITS = (
    'all.c', 'task.c', 'lens.c', 'focus.c', 'motion.c', 'picture.c', 'cells.c',
    'hooks.c', 'packet.c', 'record.c', 'engine.c', 'soft.c', 'lens_kind.S', 'options.c', 'menu.c',
    'screen.c', 'rates.c', 'modes.c', 'sign.c', 'areas.S',
)


def audit(path: Path) -> Counter:
    data = subprocess.check_output(
        ['llvm-objdump', '-d', '--no-show-raw-insn', '--mcpu=cortex-a53', str(path)],
        text=True,
    )
    counts = Counter()
    for line in data.splitlines():
        if '<unknown>' in line:
            counts['undecoded'] += 1
        match = INSTRUCTION.match(line)
        if not match:
            continue
        op, rest = match.groups()
        args = rest.partition('<')[0].partition('//')[0]
        counts['instructions'] += 1
        if op.startswith('f') or op.startswith(('scvtf', 'ucvtf')):
            counts['fp'] += 1
        if REGISTER.search(args):
            counts['fp_or_vector_register'] += 1
        if '[sp' in args and re.search(r'\bq\d+\b', args):
            counts['stack_q'] += 1
    if not counts['instructions'] or 'elf64-littleaarch64' not in data:
        raise ValueError(f'Not an AArch64 object with executable code: {path}')
    return counts


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build_dir', type=Path)
    folder = parser.parse_args().build_dir / 'stage1' / 'objects'
    objects = {folder / f'v71nf_bird_bird_{unit}.o' for unit in UNITS}
    objects.update(folder.glob('v71nf_bird_*.o'))
    failed = []
    for obj in sorted(objects):
        counts = audit(obj)
        print(obj.name, dict(counts))
        if any(counts[k] for k in counts if k != 'instructions'):
            failed.append(obj.name)
    if failed:
        raise SystemExit('Bird AF integer-only audit failed: ' + ', '.join(failed))


if __name__ == '__main__':
    main()
