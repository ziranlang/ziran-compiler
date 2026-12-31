"""JSX class diagnostics checked against the pinned strict TypeScript oracle."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
IMPORTED = '''declare global {
  namespace JSX {
    interface Element {}
    interface ElementAttributesProperty { props: {} }
    interface IntrinsicAttributes { key?: string }
  }
}
import {Panel} from "./panel";
'''
# The constructor deliberately disagrees with the declared instance attributes.
PANEL = 'export declare class Panel { constructor(input: number); props: {label: string}; }'


def test_jsx_classes():
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        (root / 'panel.ts').write_text(PANEL)

        def check(source, expected=None, name='app.tsx'):
            (root / name).write_text(source)
            result = subprocess.run([ROOT / 'build/ziran-compile', 'check', name],
                                    cwd=root, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                    capture_output=True, text=True, timeout=10)
            output = result.stderr + result.stdout
            if expected is None:
                assert result.returncode == 0, (source, output)
            else:
                first = re.search(r'([^/\n]+):\d+:\d+: TS(\d+):', output)
                assert result.returncode and first and first.groups() == (name, str(expected)), (source, output)

        check(PANEL, name='panel.ts')
        check(IMPORTED + '<Panel label="ok" key="a" />')
        check(IMPORTED + '<Panel label={1} />', 2322)
        check(IMPORTED + '<Panel label="ok" key={1} />', 2322)
        check(IMPORTED + '<Panel {...{label: 1}} />', 2322)
        check(IMPORTED + '<Panel />', 2741)
        check(IMPORTED + '<Panel unknown />', 2322)

        def component(marker, declaration, use, expected=None):
            check('declare namespace JSX { interface Element {} ' + marker + ' }\n'
                  + declaration + '\n' + use, expected)

        named = 'interface ElementAttributesProperty { props: {} }'
        component(named, 'declare class A {}', '<A />')
        component(named, 'declare class A {}', '<A {...{}} />', 2607)
        component(named, 'declare class A {}', '<A a />', 2607)
        component(named, 'declare class A { props: any }', '<A a />')
        component('interface ElementAttributesProperty {}', 'declare class A { x: string }',
                  '<A x="yes" />')
        component('interface ElementAttributesProperty { a: {}; b: {} }',
                  'declare class A {}', '<A x />', 2608)
        component('interface ElementClass { render: any }', 'declare class A {}', '<A />', 2786)
        component('', 'declare class A { constructor(p: {x: string}) }', '<A x={2} />', 2322)
        component('', '', '<div />', 7026)
        component('interface IntrinsicElements { div: { n: string } }', '', '<div q />', 2322)


if __name__ == '__main__':
    test_jsx_classes()
