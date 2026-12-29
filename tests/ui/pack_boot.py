# SPDX-License-Identifier: GPL-3.0-only
"""Reopen the card in a new process without linking any presentation design."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
exe = Path(sys.argv[1]).resolve()
spec = json.loads((root / 'plugins/slate/slate.json').read_text())
with tempfile.TemporaryDirectory() as td:
    work = Path(td)
    directory = work / 'FWEXT'
    directory.mkdir()

    def install(doc):
        path = work / 'ui.json'
        path.write_text(json.dumps(doc))
        subprocess.run([sys.executable, '-B', root/'tools/ui_pack.py', path, directory], check=True)

    def boot(action, *ids):
        subprocess.run([exe, directory, action, *map(str, ids)], cwd=directory, check=True)

    install(spec)
    if len(sys.argv) > 2:
        custom = 1
        blob = Path(sys.argv[2]).read_bytes()
    else:
        custom = 32
        spec.update(id=custom, name='Test', duration_ms=350)
        for page in spec['pages'].values():
            page['layers'][0]['color'] = '#112233'
            page['events'].update(ok='back', up='previous', down='next', left='back',
                                  right='activate', rear_dial='move', front_dial='move', drag='scroll')
        spec['pages']['photo']['events']['front_dial'] = 'consume'
        install(spec)
        blob = (directory/'UI32.ZUI').read_bytes()
    path = directory / f'UI{custom:02}.ZUI'
    path.write_bytes(blob)
    for a in (0, 4, custom):
        for b in (0, 4, custom):
            boot('save', a, b, a, b)
            boot('read', a, b, a, b)
    boot('save', custom, 4, custom, 4)
    snapshot = [(directory/f'UISET{i}.CFG').read_bytes() for i in (0, 1)]
    path.unlink()
    boot('read', custom, 4, 0, 4)
    path.write_bytes(blob[:-1])
    boot('read', custom, 4, 0, 4)
    path.write_bytes(blob)
    boot('read', custom, 4, custom, 4)
    (directory/'UI04.ZUI').unlink()
    boot('read', custom, 4, custom, 0)
    path.unlink()
    boot('read', custom, 4, 0, 0)
    assert snapshot == [(directory/f'UISET{i}.CFG').read_bytes() for i in (0, 1)]
    print('24 process starts: 9 pairs saved/reopened, missing, truncated and reinstalled OK')
