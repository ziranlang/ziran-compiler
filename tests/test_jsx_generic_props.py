"""Focused generic type checks for JSX props and their non-JSX equivalents."""
from test_jsx_renderers import check_project


def test_filtered_keys():
    mapping = '''type Common<T, U> = { [K in Extract<keyof T, keyof U>]: T[K] };
type Rest<T, U> = { [K in Exclude<keyof T, keyof U>]: T[K] };
type Props = { label: string; id: number };
type Defaults = { label: string };
'''
    check_project({
        'ok.ts': mapping + 'const a: Common<Props, Defaults> = { label: "a" }; '
                           'const b: Rest<Props, Defaults> = { id: 1 };',
        'common.ts': mapping + 'const a: Common<Props, Defaults> = { label: 1 };',
        'rest.ts': mapping + 'const b: Rest<Props, Defaults> = { id: "a" };',
        'foreign.ts': 'type Bad<T,U> = { [K in Extract<keyof U, string>]: T[K] };',
    }, {'ok.ts': None, 'common.ts': 'TS2322', 'rest.ts': 'TS2322', 'foreign.ts': 'TS2536'})


def test_symbol_index():
    types = '''declare const key: unique symbol;
declare const other: unique symbol;
interface Checker<T> { [key]: T }
type Value<T> = Checker<T>[typeof key];
'''
    check_project({
        'ok.ts': types + 'const value: Value<number> = 1;',
        'wrong.ts': types + 'const value: Value<number> = "bad";',
        'other.ts': types + 'type Bad = Checker<number>[typeof other];',
    }, {'ok.ts': None, 'wrong.ts': 'TS2322', 'other.ts': 'TS2538'})


if __name__ == '__main__':
    test_filtered_keys()
    test_symbol_index()
