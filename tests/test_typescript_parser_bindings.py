"""Binding diagnostics for source expressions and qualified import aliases."""
from test_typescript_modules import check


def main():
    check('import Alias = Missing.Member;', error=":1:16: TS2503: Cannot find namespace 'Missing'.")
    check('namespace N { export const member = 1; } import Alias = N.member;')
    check('const x = Missing.Member;', error='TS2304:')
    check('const x = require("../config");', error=":1:11: TS2591: Cannot find name 'require'.")
    check('declare function require(path: string): number; const x = require("../config");')
    check('function f(require: (s: string) => number) { return require("a"); }')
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
