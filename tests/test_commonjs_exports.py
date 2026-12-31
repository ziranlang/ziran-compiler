"""Focused checked-JavaScript export shape tests."""
from test_typescript_modules import check


def checked(source, files=None, error=None):
    check(source, files, error, entry='use.js', checkJs=True, allowJs=True)


def main():
    checked('exports.run(); exports.run = Math.min;')
    checked('exports.missing(); exports.run = Math.min;', error=['TS2339:'])
    checked('exports.missing(); exports.run = Math.min; exports["missing"] = Math.max;')
    checked('const exports = {}; exports.missing(); exports.run = Math.min;')
    checked('exports.toString(); exports.run = Math.min;')
    checked('exports.missing(); exports.run = Math.min; exports[dynamic()] = 1;')
    lib = {'lib.js': 'const item = { grey: {} }; export { item as color };'}
    checked('const x = require("./lib").color; x.grey;', lib)
    checked('const x = require("./lib").color; x.missing.grey;', lib, ['TS2339:'])
    checked('const x = require("./lib").color; x.toString();', lib)
    checked('const x = require("./lib").color; x.missing;',
            {'lib.js': 'export const color = { ...unknown };'})
    print('CommonJS export shape checks passed')


if __name__ == '__main__':
    main()
