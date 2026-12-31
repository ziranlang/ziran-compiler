"""JSDoc namespace types from checked require bindings."""
from test_typescript_modules import check


def main():
    js = dict(checkJs=True, allowJs=True)
    namespace = 'var ex = require("./ex");\n/** @param {ex.Item} x */ function read(x) { return x.n; }'
    classes_js = {'ex.js': 'export class Item { n = 1; } class Private {}'}
    check(namespace, classes_js, entry='use.js', **js)
    check(namespace.replace('ex.Item', 'ex.Private'), classes_js, ['TS2694:'], entry='use.js', **js)
    check(namespace.replace('ex.Item', 'unknown.Item'), classes_js, ['TS2503:'], entry='use.js', **js)
    check(namespace, {'ex.d.ts': 'export class Item { n: number; }'}, entry='use.js', **js)
    check(namespace, {'ex.ts': 'export type Item = { n: number };'}, entry='use.js', **js)
    check(namespace.replace('var ex', 'const ex'), classes_js, entry='use.js', **js)
    check('function require() { return {}; }\n' + namespace, classes_js,
          ['TS2503:'], entry='use.js', **js)
    js_import = '/** @import { Item } from "./ex" */\n/** @type {Item} */ let x;'
    check(js_import, {'ex.ts': 'export interface Item {}'}, entry='use.js', **js)
    check(js_import, error=[':1:27: TS2307:'], entry='use.js', **js)
    check(js_import, {'ex.ts': 'export interface Different {}'},
          [':1:15: TS2305:'], entry='use.js', **js)
    check(js_import, {'ex.ts': 'export default 1;'}, [':1:15: TS2614:'], entry='use.js', **js)
    star = '/** @import * as f from "./use" */'
    check(star, error=[':1:25: TS2306:'], entry='use.js', **js)
    check(star + '\nexport const x = 1;', entry='use.js', **js)
    check(star.replace('./use', './ex'), {'ex.js': 'const local = 1;'},
          [':1:25: TS2306:'], entry='use.js', **js)
    check(star.replace('./use', './ex'), {'ex.js': 'module.exports = {};'},
          entry='use.js', **js)
    exported = {'ex.js': '/** @enum {string} */\nexport const Kind = { A: "a" };'}
    use = '/** @type {import("./ex").Kind} */ let item;'
    check(use, exported, [':1:27: TS2694:'], entry='use.js', **js)
    check(use.replace('import(', 'typeof import('), exported, entry='use.js', **js)
    check(use, {'ex.js': 'export class Kind {}'}, entry='use.js', **js)
    check(use, {'ex.ts': 'export interface Kind {}'}, entry='use.js', **js)
    print('Checked require namespace tests passed')


if __name__ == '__main__':
    main()
