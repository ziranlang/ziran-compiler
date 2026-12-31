"""Check JSX declarations across renderer and consumer modules."""
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def check_project(files, checks):
    with tempfile.TemporaryDirectory() as tmp:
        for name, source in files.items():
            (Path(tmp) / name).write_text(source)
        options = {'jsx': 'preserve', 'strict': True, 'noEmit': True, 'module': 'ESNext',
                   'moduleResolution': 'bundler', 'lib': ['ESNext']}
        (Path(tmp) / 'tsconfig.json').write_text(json.dumps({
            'compilerOptions': options, 'files': list(files)}))
        for name, expected in checks.items():
            result = subprocess.run([ROOT / 'build/ziran-compile', 'check', name], cwd=tmp,
                                    env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                    capture_output=True, text=True, timeout=10)
            output = result.stderr + result.stdout
            assert (result.returncode == 0) == (expected is None), (name, output)
            if expected:
                assert re.findall(r'\b(TS\d+):', output)[:1] == [expected], (name, output)
                assert name in output.splitlines()[0], output


def test_augmentation():
    factory = 'export function h(): void;'
    namespace = 'namespace JSX { interface IntrinsicElements { box: { n: number } } }'
    header = 'import { h } from "./factory";\n'
    check_project({
        'factory.d.ts': 'declare global { ' + namespace + ' } ' + factory,
        'standalone.tsx': '<box n={1} />',
        'wrong.tsx': '<box n={false} />',
        'valid.tsx': header + '<box n={1} />',
        'invalid.tsx': header + '<box n="bad" />',
        'unknown.tsx': header + '<other />',
    }, {'factory.d.ts': None, 'valid.tsx': None, 'invalid.tsx': 'TS2322',
        'unknown.tsx': 'TS2339', 'standalone.tsx': None, 'wrong.tsx': 'TS2322'})
    check_project({'factory.d.ts': 'declare ' + namespace + factory,
                   'view.tsx': header + '<box n={1} />',
                   'standalone.tsx': '<box n={1} />'},
                  {'view.tsx': 'TS7026', 'standalone.tsx': 'TS7026'})


def test_script_namespace():
    namespace = 'declare namespace JSX { interface IntrinsicElements { box: { n: number } } }'
    check_project({'globals.tsx': namespace, 'view.tsx': '<box n={1} />',
                   'wrong.tsx': '<box n="bad" />'},
                  {'view.tsx': None, 'wrong.tsx': 'TS2322'})
    check_project({'private.tsx': namespace + ' export const value = 1;',
                   'view.tsx': '<box n={1} />'}, {'view.tsx': 'TS7026'})


def test_factory_types():
    renderer = """export namespace h { namespace JSX {
      interface Element { brand: number }
      interface IntrinsicElements { box: { n: number } }
    } } export function h(): h.JSX.Element;"""
    header = '/** @jsx paint */\nimport {h as paint} from "./renderer";\n'
    check_project({
        'renderer.d.ts': renderer,
        'widget.tsx': header + 'export default <box n={1} />;',
        'valid.tsx': 'import x from "./widget"; const n: number = x.brand;',
        'wrong.tsx': 'import x from "./widget"; const n: string = x.brand;',
        'invalid.tsx': header + '<box n="bad" />;',
        'no-pragma.tsx': '/* @jsxFrag paint */ import {h as paint} from "./renderer"; <box />;',
    }, {'widget.tsx': None, 'valid.tsx': None, 'wrong.tsx': 'TS2322',
        'invalid.tsx': 'TS2322', 'no-pragma.tsx': 'TS7026'})


def test_imported_base():
    prefix = 'import * as UI from "ui"; export class View extends UI.Base<{}> { '
    body = 'tag: "span" = "span"; render() { return '
    check_project({
        'ui.d.ts': 'declare module "ui" { class Base<T> {} }',
        'view.tsx': prefix + body + '<this.tag />; } }',
        'invalid.tsx': prefix + body + '<this />; } }',
    }, {'view.tsx': None, 'invalid.tsx': 'TS2604'})


if __name__ == '__main__':
    test_factory_types()
    test_script_namespace()
    test_imported_base()
    test_augmentation()
