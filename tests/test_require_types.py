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
    print('Checked require namespace tests passed')


if __name__ == '__main__':
    main()
