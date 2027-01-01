"""Focused checked-JavaScript export shape tests."""
from test_typescript_modules import check


def checked(source, files=None, error=None):
    check(source, files, error, entry='use.js', checkJs=True, allowJs=True)


def main():
    checked('const fn = function() {};\nexports = module.exports = fn;\nexports.version = 1;',
            error=[':2:11: TS2309:'])
    checked('exports = module.exports = {};')
    checked('exports = {}; module.exports = {};')
    checked('exports = {};', error=[':1:1: TS2304:'])
    checked('exports = {}; export {};', error=[':1:1: TS2304:'])
    checked('const module = {}; exports = module.exports = {};', error=['TS2304:'])
    checked('let exports; exports = {};')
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
    package = 'node_modules/untyped/index.js'
    use = "const u = require('untyped');\n"
    checked(use + 'u.assignment.nested = true;\nu.noError();',
            {package: 'module.exports = {};'}, [':2:3: TS2339:', ':3:3: TS2339:'])
    checked(use + 'u.run();', {package: 'module.exports = {run: Math.min};'})
    checked(use + 'u.run();', {package: 'module.exports = {}; module.exports.run = Math.min;'})
    checked(use + 'u.run();', {package: 'module.exports = {...other};'})
    checked('require("./lib").missing;', {'lib.js': 'module.exports = {ok: true};'},
            ['TS2339:'])
    checked('const {part} = require("./lib"); part.ok;',
            {'lib.js': 'module.exports = {part: {ok: true}};'})
    checked(use, error=['TS2307:'])
    props = {'lib.js': 'module.exports.color = {grey: {}};'}
    nested = 'const {color: {grey}} = require("./lib");\ngrey;\n'
    checked(nested, props)
    checked(nested + 'color;', props, [':3:1: TS2304:'])
    checked('const color = {}; ' + nested + 'color;', props)
    checked(nested + 'color;', {**props, 'globals.js': 'var color = {};'})
    checked('module.exports.Item = class {}; new Item();', error=['TS2304:'])
    checked('class Item {} module.exports.Item = Item; new Item();')
    checked('// @ts-nocheck\nmodule.exports.Item = class {}; new Item();')
    use_class = 'const {Item} = require("./lib");\n/** @param {Item} x */\nfunction f(x) { x.run(); }'
    checked(use_class, {'lib.js': 'class Item { run() {} } exports.Item = Item;'})
    checked(use_class.replace('{Item} =', '{Task: Item} ='),
            {'lib.js': 'module.exports.Task = class Task { run() {} };'})
    checked(use_class, {'lib.js': 'exports.Item = 1;'}, ['TS2749:'])
    checked(use_class, {'lib.js': 'exports.Item = class {}; exports.Item = 1;'}, ['TS2749:'])
    print('CommonJS export shape checks passed')


if __name__ == '__main__':
    main()
