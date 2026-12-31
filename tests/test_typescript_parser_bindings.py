"""Binding diagnostics for source expressions and qualified import aliases."""
from test_typescript_modules import check


def main():
    check('import Alias = Missing.Member;', error=":1:16: TS2503: Cannot find namespace 'Missing'.")
    check('namespace N { export const member = 1; } import Alias = N.member;')
    check('const x = Missing.Member;', error='TS2304:')
    check('const x = require("../config");', error=":1:11: TS2591: Cannot find name 'require'.")
    check('declare function require(path: string): number; const x = require("../config");')
    check('function f(require: (s: string) => number) { return require("a"); }')
    check('namespace Shapes { export interface Point {} } export { Shapes };')
    check('namespace Shapes { export interface Point {} } export { Shapes as S };')
    check('export { Missing };', error='TS2661:')
    check('import { get as yield } from "./a";', {'a.ts': 'export const get = 1;'},
          error=':1:17: TS1214:')
    check('import { yield as get } from "./a";',
          {'a.ts': 'const n = 1; export { n as yield };'})
    check('import * as yield from "./a";', {'a.ts': 'export const get = 1;'},
          error=':1:13: TS1214:')
    check('declare var obj: any;\n// @ts-ignore\nwith (obj) { var y = obj; }\nexport { y };')
    check('declare var obj: any;\n// @ts-ignore\n; with (obj) { var z = obj; }\nexport { z };')
    check('declare var obj: any;\nwith (obj) {}', error='TS1101:')
    check('// @ts-ignore\r\nconst s: string = 1;')
    check('// @ts-ignore\nconst a: string = 1;\nconst b: string = 2;', error=':3:7: TS2322:')
    check('// @ts-ignore\nconst a = ;', error='TS1109:')
    check('const comment = "// @ts-ignore";\nconst a: string = 1;', error='TS2322:')
    js = dict(entry='main.js', allowJs=True, checkJs=True)
    check('flag ? a => a : b => b;', error=":1:1: TS2304: Cannot find name 'flag'.", **js)
    check('const flag = true; flag ? missing : 0;', error='TS2304:', **js)
    check('const flag = true; flag ? a => a : b => b;', **js)
    check('function f(flag = false) { return flag ? 1 : 0; }', **js)
    check('const f = flag => flag ? 1 : 0;', noImplicitAny=False, **js)
    check('true ? Math : Object;', **js)
    check('flag ? a => a : b => b;', entry='main.js', allowJs=True, checkJs=False)


if __name__ == '__main__':
    main()
