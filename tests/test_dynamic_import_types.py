"""Computed module specifiers use the type at the import call site."""
from test_typescript_modules import check


def main():
    check('declare const name: string; import(name);')
    check('declare const value: any; import(value);')
    check('declare const path: string | undefined; if (path) import(path);')
    check('declare const path: string | undefined; import(path);', error='TS7036:')
    check('declare function getPath(): boolean; import(getPath());', error='TS7036:')
    check('import(42);', error=[':1:8: TS7036:'])
    check('import(["one", "two"]);', error='TS7036:')
    check('const obj = {import: (n: number) => n}; obj.import(42);')


if __name__ == '__main__':
    main()
