"""Focused source-project module checks against the current compiler."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def check(source, files=None, error=None, *, entry="main.ts", project=True, **options):
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        roots = {entry: source, **(files or {})}
        for name, text in roots.items():
            path = work / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        config = {'compilerOptions': {'noEmit': True, 'strict': True,
                                      'moduleResolution': 'bundler', **options},
                  'files': list(roots)}
        if project:
            (work / 'tsconfig.json').write_text(json.dumps(config))
        result = subprocess.run([os.environ.get('ZIRAN_TEST_COMPILER', ROOT / 'build/ziran-compile'),
                                 'check', work / entry],
                                cwd=work, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True, timeout=10)
        if error is None:
            assert result.returncode == 0, (source, result.stderr)
        elif isinstance(error, list):
            diagnostics = result.stderr.splitlines()
            assert result.returncode == 1 and len(diagnostics) == len(error), (source, diagnostics)
            for line, expected in zip(diagnostics, error):
                assert line.startswith(str(work / entry) + ':') and expected in line, line
        else:
            first = result.stderr.splitlines()[0] if result.stderr else ''
            assert result.returncode == 1 and error in first, (source, result.returncode, first)
            if error.startswith('TS'):
                assert first.startswith(str(work / entry) + ':'), first


def main():
    bad_sum = 'const n: number = "x"; true + true;'
    check('// @ts-nocheck\n' + bad_sum)
    check('/* license */\n// @ts-check\n/// @ts-nocheck\n' + bad_sum)
    check('// @ts-nocheck\n// @ts-check\n' + bad_sum, error='TS2322:')
    check('const x = 1;\n// @ts-nocheck\n' + bad_sum, error='TS2322:')
    check('// @ts-nocheck\nconst x = ;', error='TS1109:')
    check('import {n} from "./lib"; const x: string = n;',
          {'lib.ts': '// @ts-nocheck\nexport const n: number = "x";'}, 'TS2322:')
    check('import x from "absent";', error='TS2307:')
    check('export * from "absent";', error='TS2307:')
    check('import x from "absent";', error='invalid package name', noEmit=False)
    check('import {x} from "./missing";', error='TS2307:')
    check('import {x} from "unknown"; declare module "unknown" { let x: number; }',
          error='TS2307:')
    ambient = {"external.d.ts": (
        'declare module "lib" { export function run(): void; '
        'export namespace run { var alias: typeof run; export {alias as default}; } '
        'export default run; } '
        'declare module "api" { import {run as invoke} from "lib"; export = invoke; }')}
    check('import call from "api"; call();', ambient)
    check(ambient['external.d.ts'], entry='external.d.ts')
    check(ambient['external.d.ts'].replace('run as invoke', 'missing as invoke'),
          error=['TS2305:'], entry='external.d.ts')
    check('declare module "lib" { export const x: number; export namespace x { '
          'var member: number; } }', error='TS2451:', entry='external.d.ts')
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
    classes = {'a.ts': 'export class A { x!: number }'}
    check('import type {A} from "./a"; let ctor: typeof A; let instance: A;', classes)
    check('import type {A} from "./a"; new A();', classes, 'TS1361:')
    check('import type {A} from "./a"; function f(A: number) { return A; }', classes)
    check('import {A} from "./a"; new A();', classes)
    check('import type {A} from "./a"; const a: A = {};', classes, 'TS2741:')
    aliases = {'a.ts': 'class A { x!: number } export type { A as B };',
               'b.ts': 'export type {B as C} from "./a";'}
    check('import {C} from "./b"; new C();', aliases, 'TS1362:')
    check('import type {C} from "./b"; declare let c: C; c.x;', aliases)
    check('import {C} from "./b"; let ctor: typeof C;', aliases)
    check('import type {x} from "./a"; let v: typeof x;',
          {'a.ts': 'const x = 1; export type {x};'})
    check('import type {B} from "./b"; let x: B;',
          {**classes, 'b.ts': 'export {A as B} from "./a";'})
    namespace = {'a.ts': 'class A {} export type {A}; export class B {}'}
    check('import * as ns from "./a"; let ctor: typeof ns.A; let val: typeof ns.B;', namespace)
    check('import * as ns from "./a"; ns.A;', namespace, 'TS2339:')
    check('import * as ns from "./a"; let x: typeof ns = {A: 1, B: ns.B};',
          namespace, 'TS2353:')
    check('import * as ns from "./a"; function f(ns: {A: string}) { '
          'let x: typeof ns.A = "local"; return x; }', namespace)
    forwarded = {'a.ts': 'export class A {}', 'b.ts': 'export * as a from "./a";'}
    forward = 'import type {a} from "./b"; export {a as ns};'
    check(forward, forwarded)
    check('import {ns} from "./c"; new ns.A();', {**forwarded, 'c.ts': forward}, 'TS1361:')
    check('import type {a} from "./b"; export {missing};', forwarded, 'TS2661:')
    defaults = {'a.ts': 'export default class Model { id!: number }'}
    check('import type Model from "./a"; const x: Model = {id: 1};', defaults)
    check('import type Model from "./a"; const x: Model = {};', defaults, 'TS2741:')
    check('import type Model from "./a"; new Model();', defaults, 'TS1361:')
    check('import type Model from "./a"; let ctor: typeof Model;', defaults)
    check('import type obj from "./a"; let v: typeof obj;', {'a.ts': 'export default {x: 1};'})
    check('import Model from "./a"; const x: Model = {id: 1};', defaults)
    check('import type Model from "./a"; const x: Model = {};',
          {'a.ts': 'export default class { id!: number }'}, 'TS2741:')
    check('import type obj from "./a"; const v: typeof obj = {};',
          {'a.ts': 'export default {x: 1};'}, 'TS2741:')
    reserved = {'a.ts': 'const x = 1; export {x as await}; export default x;'}
    check('import {await as allowed} from "./a";', reserved)
    check('import {await} from "./a";', reserved, 'TS1262:')
    check('import {await as await} from "./a";', reserved, 'TS1262:')
    check('import await from "./a";', reserved, 'TS1262:')
    check('export type {A} from "./other";',
          {'other.ts': 'export type {A} from "./main";'}, 'TS2303:')
    check('import type {A} from "./other"; export type {A as B};',
          {'other.ts': 'import type {B} from "./main"; export type {B as A};'}, 'TS2303:')
    check('export type Local = number; export type {Next} from "./other";',
          {'other.ts': 'export type {Local as Next} from "./main";'})
    check('import type {Y} from "./other"; export namespace X {export type T = Y.T;}',
          {'other.ts': 'import type {X} from "./main"; export namespace Y {export type T = X.T;}'},
          'TS2456:')
    check('import type {X as Y} from "./other"; const a: Y.T = 1;',
          {'other.ts': 'export namespace X {export type T = number;}'})
    check('import type {X} from "./other";',
          {'other.ts': 'namespace X {export type T = number;} export {};'}, 'TS2305:')
    erased = {'lib.ts': 'export class Model { id!: number }',
              'barrel.ts': 'import type * as ns from "./lib"; export default ns;'}
    check('import ns from "./barrel"; new ns.Model();', erased, 'TS1361:')
    check('import * as ns from "./barrel"; new ns.default.Model();', erased, 'TS2339:')
    check('import type ns from "./barrel"; const i: ns.Model = {id: 1};', erased)
    check('import type ns from "./barrel"; const i: ns.Model = {};', erased, 'TS2741:')
    live = {**erased, 'barrel.ts': 'import * as ns from "./lib"; export default ns;'}
    check('import type ns from "./barrel"; let ctor: typeof ns.Model;', live)
    check('import type ns from "./barrel"; let ctor: typeof ns.Missing;', live, 'TS2339:')
    check('import ns from "./barrel"; new ns.Model();', live)
    public = {'lib.ts': 'export function assertNever() {} function hiddenName() {}'}
    check('import {assertNevar} from "./lib";', public, ["TS2724:"])
    check('import {hiddenNamo} from "./lib";', public, ['TS2305:'])
    check('import {assertNever} from "./lib"; assertNever();', public)
    stars = {'a.ts': 'export const x = 1; export default 2;', 'b.ts': 'export const x = 3;'}
    both = 'export * from "./a"; export * from "./b";'
    check(both, stars, ["TS2308: Module './a' has already exported a member named 'x'"])
    check(both + ' export {x} from "./a";', stars)
    check(both, {**stars, 'b.ts': 'export {x} from "./a";'})
    check('import value from "./all";', {**stars, 'all.ts': both}, ['TS1192:'])
    check('import {x} from "./all"; const n: number = x;', {**stars, 'all.ts': both})
    swapped = {'lib.ts': 'export const x = 1, y = "yes";',
               'swap.ts': 'import {x, y} from "./lib"; export {x as y, y as x};'}
    check('import {x, y} from "./swap"; const a: string = x; const b: number = y;', swapped)
    check('import {x} from "./swap"; const bad: number = x;', swapped, ['TS2322:'])
    erased_ns = {'lib.ts': 'namespace N {export interface I {}} export {N as Other}; '
                           'export const enum D {A, B}'}
    check('export {Other as N, D} from "./lib";', erased_ns)
    check('import {Other, D} from "./lib"; export {Other, D};', erased_ns)
    check('import {D} from "./lib"; const x = D;', erased_ns, 'TS2475:')
    cyclic_a = 'import run from "./b"; export default class Item {} run();'
    cyclic_b = 'import Item from "./a"; export default function run() { new Item(); } import("./a");'
    check(cyclic_a, {'src/b.ts': cyclic_b}, entry='src/a.ts')
    check(cyclic_b, {'src/a.ts': cyclic_a}, entry='src/b.ts')
    check(cyclic_a, {'src/b.ts': cyclic_b}, 'cyclic module initialization',
          entry='src/a.ts', noEmit=False)
    check(cyclic_a, {'src/b.ts': 'import Item from "./a"; new Item();'}, 'TS1192:', entry='src/a.ts')
    c_file = ('#include <ziran_value.h>\nstatic void zx_module_init(void) {{ {load}'
              'zxv_type_source("{types}"); zxv_export("{name}", zxv_object()); }}\n').format
    tree = c_file(load='', name='Tree', types='import type { Leaf } from \\"./leaf.c\\"; export interface '
                  'Tree { leaves(): Leaf[]; } export declare const Tree: { new(): Tree };')
    leaf = c_file(load='', name='Leaf', types='import type { Tree } from \\"./tree.c\\"; export interface '
                  'Leaf { tree(): Tree; size: number; } export declare const Leaf: { new(): Leaf };')
    each = {'tree.c': tree, 'leaf.c': leaf}
    for first, second in (('Tree', 'Leaf'), ('Leaf', 'Tree')):
        imports = ''.join(f'import {{{n}}} from "./{n.lower()}.c"; ' for n in (first, second))
        check(imports + 'const n: number = new Tree().leaves()[0]!.tree().leaves()[0]!.size;', each)
        check(imports + 'const s: string = new Leaf().tree().leaves()[0]!.size;', each, ['TS2322:'])
    check('import {Leaf} from "./leaf.c"; const t = new Leaf().tree(); const n: number = t;',
          each, ['TS2322:'])
    load = 'zxv_import("./{}.c", "{}"); '.format
    check('import {Tree} from "./tree.c"; new Tree();',
          {'tree.c': tree.replace('{ zxv', '{ ' + load('leaf', 'Leaf') + 'zxv'),
           'leaf.c': leaf.replace('{ zxv', '{ ' + load('tree', 'Tree') + 'zxv')},
          'cyclic module initialization')
    duplicate = 'export default class C {} export default function run() {}'
    check(duplicate, error='TS2323:')
    check('import run from "./lib"; run();', {'lib.ts': duplicate})
    check('import C from "./lib"; C();', {'lib.ts': 'export default class C {}'}, 'TS2348:')
    malformed = 'export default {a: 1 b: 2};'
    check(malformed, error=['TS1005:'])
    check('import obj from "./lib"; obj.a;', {'lib.ts': malformed})
    js = dict(checkJs=True, allowJs=True)
    check('import {nope} from "absent";', error=['TS2307:'], entry='main.js', **js)
    check('/** @typedef {module:locale} hi */\nimport {nope} from "absent";',
          error=['TS1003:', 'TS1005:', 'TS2307:'], entry='main.js', **js)
    check('const x = require("./missing"); x.y; x.z; const y = require("absent");',
          error=["TS2307: Cannot find module './missing'", "TS2307: Cannot find module 'absent'"],
          entry='main.js', **js)
    check('const a = require("./dir"); const b = require("./defs"); const c = require("pkg");',
          {'dir/index.js': 'module.exports = 42;', 'defs.d.ts': 'export const x: number;',
           'node_modules/pkg/index.js': 'module.exports = 1;'}, entry='main.js', **js)
    check('const x = require("virtual");', {'types.d.ts': 'declare module "virtual";'},
          entry='main.js', **js)
    check('function require() { return 1; } const x = require("./missing");', entry='main.js', **js)
    check('// @ts-nocheck\nconst x = require("./missing");', entry='main.js', **js)
    export = {'lib.js': 'class Item { id = 1 } function run() { return 3 }\n'
                        '/** @typedef {{ id: number }} Info */\n'
                        'module.exports = {Record: Item, run, alias: run, text: ""};'}
    check('let i: import("./lib").Info; let f: typeof import("./lib").run;', export, **js)
    check('let f: import("./lib").alias;', export, 'TS2694:', **js)
    check('let i: import("./lib").Info = {};', export, 'TS2741:', **js)
    check('let i: import("./lib").Record;', export, 'TS2694:', **js)
    check('let i: typeof import("./lib").Record;', export, **js)
    check('/** @param {import("./lib").Info} i */ function f(i) { return i.id; }',
          export, entry='main.js', **js)
    check('/** @param {typeof import("./lib").alias} f */ function call(f) { return f(); }',
          export, entry='main.js', **js)
    check('/** @param {import("./lib").run} v */ function f(v) {}',
          export, 'TS2694:', entry='main.js', **js)
    check('function f(x: import("./lib").Record, y: import("./lib").run, '
          'z: typeof import("./lib").Info) { return x.id + y(); }', export,
          ["no exported member 'Record'", "no exported member 'run'", "no exported member 'Info'"], **js)
    check('/** @param {import("./lib").Record} a\n * @param {typeof import("./lib").Info} b */ '
          'function f(a, b) {}', export, ["no exported member 'Record'", "no exported member 'Info'"],
          entry='main.js', **js)
    check('class Model { log() {} } const x = module.exports = new Model(); '
          'x.log(); x.missing = 1; module.exports.other = 2;',
          error=['TS2309:', "Property 'missing'", "Property 'other'"], entry='main.js', **js)
    instance = {'lib.js': 'class Logger { log() {} } const o = module.exports = new Logger();'}
    check('const obj = require("./lib"); obj.log;', instance, entry='main.js', **js)
    bad = 'const obj = require("./lib"); obj.unknown;'
    check(bad, instance, 'TS2339:', entry='main.js', **js)
    check("// @ts-nocheck\n" + bad, instance, entry="main.js", **js)
    check('const log = require("./lib"); log.log(); log.toString();', instance, entry="main.js", **js)
    check('const x = require("./lib").missing;', instance, "TS2339:", entry="main.js", **js)
    check(bad, instance, entry='main.js', project=False)
    check(bad, instance, entry='main.js', checkJs=False)
    print('TypeScript source-project module checks passed')


if __name__ == '__main__':
    main()
