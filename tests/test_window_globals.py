#!/usr/bin/env python3
"""Check explicit Window globals and the webkitURL constructor alias."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
PROGRAM = '''
const Alias = globalThis.webkitURL;
const url: webkitURL = new Alias('/a', 'https://example.org');
const path: string = url.pathname;
const move: (x: number, y: number) => void = globalThis.moveTo;
const parsed: URL | null = window.webkitURL.parse(url);
'''
with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / 'globals.ts'
    for extra, diagnostic in [
        ('', None),
        ('globalThis.resizeSideways(1, 2);', 'TS7017'),
        ('globalThis["badGlobal"];', 'TS7053'),
        ('globalThis.moveTo("bad", 2);', 'TS2345'),
        ('globalThis.external.badProperty;', 'TS2339'),
        ('globalThis.webkitURL.badProperty;', 'TS2339'),
        ('new Alias("https://example.org").badProperty;', 'TS2339'),
        ('new Alias();', 'TS2554'),
    ]:
        source.write_text(PROGRAM + extra + '\n')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', source],
                                env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True)
        assert result.returncode == int(bool(diagnostic)), (extra, result.stderr[:600])
        if diagnostic:
            assert diagnostic in result.stderr, (extra, result.stderr[:600])
print('PASS typed Window globals and URL aliases')
