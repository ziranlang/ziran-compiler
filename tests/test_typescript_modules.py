"""Focused source-project module checks against the current compiler."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def check(source, files=None, error=None, **options):
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        roots = {'main.ts': source, **(files or {})}
        for name, text in roots.items():
            path = work / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        config = {'compilerOptions': {'noEmit': True, 'strict': True,
                                      'moduleResolution': 'bundler', **options},
                  'files': list(roots)}
        (work / 'tsconfig.json').write_text(json.dumps(config))
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', work / 'main.ts'],
                                cwd=work, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True, timeout=10)
        if error is None:
            assert result.returncode == 0, (source, result.stderr)
        else:
            first = result.stderr.splitlines()[0] if result.stderr else ''
            assert result.returncode == 1 and error in first, (source, result.returncode, first)
            if error.startswith('TS'):
                assert first.startswith(str(work / 'main.ts') + ':'), first


def main():
    check('import x from "absent";', error='TS2307:')
    check('export * from "absent";', error='TS2307:')
    check('import x from "absent";', error='invalid package name', noEmit=False)
    check('import {x} from "./missing";', error='TS2307:')
    check('import {x} from "unknown"; declare module "unknown" { let x: number; }',
          error='TS2307:')
    modules = {'types.ts': 'declare module "*.foo" { let shared: string; interface T { p: number } }',
               'extra.ts': 'export {}; declare module "a.foo" { let extra: number; }'}
    check('import {shared, extra} from "a.foo"; import {T} from "b.foo"; '
          'declare let t: T; t.p;', modules)
    check('import {extra} from "a.foo"; import {extra as leak} from "b.foo";',
          modules, 'TS2305:')
    check('import {T} from "b.foo"; declare let t: T; t.other;', modules, 'TS2339:')
    check('import {only} from "a.foo";', {**modules, 'specific.d.ts':
          'declare module "a.foo" { let only: boolean; }'})
    check('import {call} from "./forward"; import * as ns from "./all"; call(ns);',
          {'types.d.ts': 'declare module "opaque";', 'forward.ts': 'export {call} from "opaque";',
           'all.ts': 'export * from "opaque";'})
    package = {'node_modules/pkg/index.d.ts': 'export declare const enum E { A, B }'}
    check('export {E} from "pkg"; export type {E as T} from "pkg";', package)
    check('import {E} from "pkg"; E;', package, 'TS2475:')
    check('import {E} from "pkg"; console.log(E.A);', package, 'TS2584:', lib=['ESNext'])
    subpath = {'node_modules/sub/add.ts': 'export const add = 1;'}
    check('import {add} from "sub/add.ts";', subpath, 'TS5097:')
    check('import {add} from "sub/add.ts";', subpath, allowImportingTsExtensions=True)
    check('import {add} from "sub/add";', subpath)
    check('import type {A} from "./a.ts"; import {} from "./a.ts";',
          {'a.ts': 'export interface A {}'}, 'TS5097:')
    check('import {} from "./missing.ts";', error='TS2307:')
    check('import type {A} from "./a.d.ts"; import {} from "./a.d.ts";',
          {'a.d.ts': 'export interface A {}'}, 'TS2846:')
    check('import type {A} from "./a";', {'a/index.d.ts': 'export interface A {}'})
    check('import {x} from "@scope/pkg";',
          {'node_modules/@types/scope__pkg/index.d.ts': 'export declare const x: number;'})
    check('import {x} from "@scope/pkg";',
          {'node_modules/@scope/pkg/index.ts': 'export const y = 1;',
           'node_modules/@types/scope__pkg/index.d.ts': 'export declare const x: number;'},
          'TS2305:')
    print('TypeScript source-project module checks passed')


if __name__ == '__main__':
    main()
