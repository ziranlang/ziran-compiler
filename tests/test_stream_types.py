#!/usr/bin/env python3
"""Check generic stream constructors, controller callbacks and async iteration."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
PROGRAM = '''
const Read = window.ReadableStream;
const source = new Read<number>({start(controller) { controller.enqueue(1); }});
const writable = globalThis.WritableStream;
const another = new writable<string>();
const sink = new WritableStream<number>({write(chunk) { const n: number = chunk; }});
const map = new window.TransformStream<number, string>({
    transform(value, controller) { controller.enqueue(String(value)); }
});
let bytes!: ReadableByteStreamController;
const stream = new Read({type: "bytes", start(c) { bytes = c; }}, {highWaterMark: 4});
const byob: ReadableStreamBYOBReader = stream.getReader({mode: "byob"});
const mixed: UnderlyingSource<number> = {pull(c) {
    if (!(c instanceof window.ReadableStreamDefaultController)) throw Error();
    c.enqueue(21);
}};
const byteOptions: UnderlyingSource<Uint8Array> = {type: "bytes", autoAllocateChunkSize: 8};
const allocated = new Read(byteOptions);
const writer = sink.getWriter();
const iter = source[Symbol.asyncIterator]({preventCancel: true});
async function consume() {
    const result: number | undefined = (await iter.next()).value;
    const text: string | undefined = (await map.readable.getReader().read()).value;
}
'''
with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / 'streams.ts'
    for extra, diagnostic in [
        ('', None),
        ('const bad: UnderlyingSource<number> = {pull(c) { if (c instanceof ReadableStreamDefaultController) c.enqueue("bad"); }};', 'TS2345'),
        ('another.getWriter().write(1);', 'TS2345'),
        ('const fake = {"[Symbol.asyncIterator]": 1}; fake[Symbol.asyncIterator];', 'TS7053'),
        ('writer.write("bad");', 'TS2345'),
        ('new Read<number>({start(c) { c.enqueue("bad"); }});', 'TS2345'),
        ('source.values({preventCancel: "bad"});', 'TS2322'),
        ('source.nonexistent;', 'TS2339'),
        ('async function bad() { const v: string = (await iter.next()).value; }', 'TS2322'),
        ('new Read<number, string>();', 'TS2558'),
    ]:
        source.write_text(PROGRAM + extra + '\n')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', source],
                                env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True)
        assert result.returncode == int(bool(diagnostic)), (extra, result.stderr[:600])
        if diagnostic:
            assert diagnostic in result.stderr, (extra, result.stderr[:600])
print('PASS generic stream constructors and async iteration')
