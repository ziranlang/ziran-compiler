#!/usr/bin/env python3
"""Check credential, media input and clipboard declarations across windows."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
PROGRAM = '''
declare const credential: Credential;
declare const input: InputDeviceInfo;
declare const clipboard: Clipboard;
declare const item: ClipboardItem;
declare const child: Window & typeof globalThis;
const id: string = credential.id;
const device: MediaDeviceInfo = input;
const kind: MediaDeviceKind = input.kind;
const capabilities: MediaTrackCapabilities = input.getCapabilities();
const items: Promise<ClipboardItems> = clipboard.read();
const text: Promise<string> = clipboard.readText();
const written: Promise<void> = clipboard.write([item]);
const data: Promise<Blob> = item.getType('text/plain');
try { throw new child.DOMException(); } catch (e) {
  if (!(e instanceof child.DOMException)) throw e;
  const name: string = e.name;
}
'''
with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / 'devices.ts'
    for extra, diagnostic in [
        ('', None),
        ('credential.type = "other";', 'TS2540'),
        ('input.deviceId = "other";', 'TS2540'),
        ('device.getCapabilities();', 'TS2339'),
        ('clipboard.writeText(42);', 'TS2345'),
        ('clipboard.write(["bad"]);', 'TS2322'),
        ('item.getType();', 'TS2554'),
        ('const wrong: Promise<number> = clipboard.readText();', 'TS2322'),
        ('try {} catch (e) { if (e instanceof child.DOMException) { const wrong: number = e.name; } }', 'TS2322'),
        ('try {} catch (e) { e.name; }', 'TS18046'),
    ]:
        source.write_text(PROGRAM + extra + '\n')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', source],
                                env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True)
        assert result.returncode == int(bool(diagnostic)), (extra, result.stderr[:600])
        if diagnostic:
            assert diagnostic in result.stderr, (extra, result.stderr[:600])
print('PASS credential, media input, clipboard and cross-window DOMException types')
