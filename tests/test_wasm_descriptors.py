#!/usr/bin/env python3
"""Check WebAssembly namespace dictionaries and the element types of tag arrays."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
PROGRAM = '''
const table: WebAssembly.TableDescriptor = {element: 'externref', initial: 0};
const options: WebAssembly.ExceptionOptions = {};
const tag: WebAssembly.TagType = {parameters: ['i32', 'i64', 'f32', 'f64', 'v128']};
tag.parameters[0] = 'externref';
options.traceStack = true;
table.initial = 2;
table.address = 'i64';
declare const result: WebAssembly.WebAssemblyInstantiatedSource;
const exportsMap: WebAssembly.Exports = result.instance.exports;
const compiled: WebAssembly.Module = result.module;
const entry: WebAssembly.ModuleImportDescriptor = {name: 'inc', module: 'env', kind: 'function'};
const exported: WebAssembly.ModuleExportDescriptor = {name: 'step', kind: entry.kind};
const compile: WebAssembly.WebAssemblyCompileOptions = {builtins: ['js-string'], importedStringConstants: null};
const vector: keyof WebAssembly.ValueTypeMap = 'v128';
declare const counter: WebAssembly.Global<'i64'>;
const value: bigint = counter.value;
'''
with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / 'descriptors.ts'
    for extra, diagnostic in [
        ('', None),
        ('entry.kind = "unknown";', 'TS2322'),
        ('exported.module;', 'TS2339'),
        ('compile.builtins = [5];', 'TS2322'),
        ('compile.importedStringConstants = 1;', 'TS2322'),
        ('result.instance.exports = exportsMap;', 'TS2540'),
        ('const bad: keyof WebAssembly.ValueTypeMap = "i16";', 'TS2322'),
        ('counter.value = 3;', 'TS2322'),
        ('table.initial = "bad";', 'TS2322'),
        ('table.element = "f64";', 'TS2322'),
        ('table.address = "i16";', 'TS2322'),
        ('const empty: WebAssembly.TableDescriptor = {element: "anyfunc"};', 'TS2741'),
        ('options.traceStack = 3;', 'TS2322'),
        ('const typo: WebAssembly.ExceptionOptions = {traceStacks: true};', 'TS2353'),
        ('tag.parameters[0] = "bad";', 'TS2322'),
        ('const empty: WebAssembly.TagType = {};', 'TS2741'),
        ('const bad: WebAssembly.TagType = {parameters: ["bad"]};', 'TS2322'),
    ]:
        source.write_text(PROGRAM + extra + '\n')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', source],
                                env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True)
        assert result.returncode == int(bool(diagnostic)), (extra, result.stderr[:600])
        if diagnostic:
            assert diagnostic in result.stderr, (extra, result.stderr[:600])
print('PASS WebAssembly module, value, table, tag and exception declarations')
