"""Type-only star forwarding through checked TypeScript source projects."""
from test_typescript_modules import check


def main():
    classes = {'lib.ts': 'export class Box { n = 1; } export class Other {}'}
    star = 'export type * from "./lib";'
    namespace = 'export type * as model from "./lib";'
    check(star, classes)
    check(namespace, classes)
    barrel = {**classes, 'barrel.ts': star}
    check('import {Box} from "./barrel"; let b: Box = {n: 1};', barrel)
    check('import {Box} from "./barrel"; let b: Box = {};', barrel, 'TS2741:')
    check('import {Box as B} from "./barrel"; new B();', barrel, ['TS1362:'])
    check('import {Box} from "./relay"; new Box();',
          {**barrel, 'relay.ts': 'export * from "./barrel";'}, ['TS1362:'])
    check('import * as ns from "./barrel"; let b: ns.Box = new ns.Box();', barrel, 'TS2339:')
    named = {**classes, 'barrel.ts': namespace}
    check('import {model as ns} from "./barrel"; let b: ns.Box = {n: 1};', named)
    check('import {model} from "./barrel"; new model.Box();', named, ['TS1362:'])
    check('import {Box} from "./barrel";', named, 'TS2305:')
    check('import {Box} from "./barrel"; new Box();',
          {**classes, 'barrel.ts': star + ' export {Box} from "./lib";'})
    check('import {Box} from "./barrel"; new Box();',
          {**classes, 'barrel.ts': star + ' export * from "./lib";'})
    check(star + ' export * from "./second";',
          {**classes, 'second.ts': 'export class Box {}'}, ['TS2308:'])
    merged = {'a.ts': 'export type A = number;', 'b.ts': 'export type * from "./a";',
              'c.ts': 'import {A} from "./b"; const A = 1; export {A};'}
    check('import {A} from "./c"; const a: A = A;', merged)
    check('export * from "./val"; export type * from "./a";',
          {**merged, 'val.ts': 'export const A = 1;'}, ['TS2308:'])
    check('import {A} from "./b"; A;',
          {'a.js': 'export class A {}', 'b.js': 'export type * from "./a";'},
          ['TS1362:'], entry='main.js', checkJs=True, allowJs=True)
    print('TypeScript type-only star export checks passed')


if __name__ == '__main__':
    main()
