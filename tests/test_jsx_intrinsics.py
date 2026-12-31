"""Focused JSX checker regression cases. Run after make build/ziran-compile."""
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
DECL = '''declare namespace JSX {
  interface Element {}
  interface IntrinsicElements {
    panel: { title: string; count?: number; onPick?: (id: number) => void };
    div: any;
  }
}
'''
CASES = [
    ('<panel title="ok" {...{onPick: id => id.bad}} />', 'TS2339'),
    ('function f<T extends {title: string}>(p: T) { return <panel {...p} /> }', None),
    ('function f<T extends {title: number}>(p: T) { return <panel {...p} /> }', 'TS2322'),
    ('<panel title="ok" data-test={true} onPick={id => { const x: number = id; }} />', None),
    ('<panel title="ok" count="bad" />', 'TS2322'),
    ('<panel title="ok" extra />', 'TS2322'),
    ('<panel />', 'TS2741'),
    ('<bogus />', 'TS2339'),
    ('const props = { title: "ok" }; <panel {...props} />', None),
    ('const props = { title: 1 }; <panel {...props} />', 'TS2322'),
    ('const props = { title: 1 }; <panel {...props} title="ok" />', None),
    ('declare var props: any; <panel {...props} />', None),
    ('var Tag: "panel" = "panel"; <Tag title="ok" />', None),
    ('var Tag: "panel" = "panel"; <Tag title={1} />', 'TS2322'),
    ('var Tag: "missing" = "missing"; <Tag />', 'TS2339'),
    ('var Tag: string = "missing"; <Tag />', None),
    ('const t = { tag: "h1" }; <t.tag />', None),
    ('const Tag = 1; <Tag />', 'TS2604'),
    ('<div arbitrary />', None),
]


CLASS = """declare namespace JSX {
  interface Element {}
  interface IntrinsicClassAttributes<T> { ref: T }
}
interface Instance { id: number }
declare var Widget: { new(props: {name: string}): Instance };
"""

MANAGED = """declare namespace JSX {
  type LibraryManagedAttributes<C, P> = P & { renderer: string };
}
declare function Item(props: { id: number }): any;
declare var Panel: { new(props: { id: number }): {} };
"""

NATIVE = [
    (MANAGED + '<Item id={1} renderer="html" />', None),
    (MANAGED + '<Item id={1} />', 'TS2322'),
    (MANAGED + '<Panel id={1} renderer="html" />', None),
    (MANAGED + '<Panel id={1} renderer={2} />', 'TS2322'),
    (MANAGED + '<Panel renderer="html" />', 'TS2322'),
    (CLASS + '<Widget name="ok" ref={{id: 1}} />', None),
    (CLASS + '<Widget name="ok" />', 'TS2322'),
    (CLASS + '<Widget name="ok" ref={1} />', 'TS2322'),
    (CLASS + '<Widget ref={{id: 1}} />', 'TS2322'),
    (CLASS + 'declare var Other: { new(value: string): Instance }; <Other />', 'TS2741'),
    ('const values = [1, 2]; <>{...values}</>', None),
    ('const values: any = []; <>{...values}</>', None),
    ('declare const xs: never; <>{...xs}</>', 'TS2609'),
    ('declare const obj: {}; <>{...obj.missing}</>', 'TS2609'),
    ('declare const obj: any; <>{...obj.items}</>', None),
    ('<div>{...<span />}</div>', 'TS2609'),
    ('<>{..."abc"}</>', 'TS2609'),
    ('<div />', None),
    ('<unregistered />', 'TS7026'),
    ('var Tag = "h1"; <Tag />', None),
    ('<Missing />', 'TS2304'),
]


def test_intrinsics():
    errors = []
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'case.tsx'
        for source, expected in NATIVE + [(DECL + text, code) for text, code in CASES]:
            path.write_text(source)
            result = subprocess.run([ROOT / 'build/ziran-compile', 'check', path.name],
                                    cwd=tmp, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                    capture_output=True, text=True, timeout=10)
            output = result.stderr + result.stdout
            codes = re.findall(r'\bTS\d+:', output)
            accepted = result.returncode == 0
            if accepted != (expected is None) or (expected and codes[:1] != [expected + ':']):
                errors.append(f'{source} expected {expected}: {output}')
        path.write_text("import { print } from 'ziran'; const xs = ['b', 'c']; "
                        "const result = <>a{...xs}d</> as any; print(result.join(''));")
        run = subprocess.run([ROOT / 'build/ziran-compile', 'run', path.name],
                             cwd=tmp, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                             capture_output=True, text=True, timeout=10, check=True)
        assert run.stdout.strip() == 'abcd', run.stdout
    assert not errors, '\n'.join(errors)


def test_preserve():
    namespace = 'declare namespace JSX { interface IntrinsicElements { "A:box": { "a:b": number } } }'
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'view.tsx'
        for strict, source, expected in [
            (True, '<div />', 'TS7026'),
            (False, '<div />', None),
            (True, '<svg:path />', 'TS7026'),
            (True, namespace + '<A:box a:b={1} />', None),
            (True, namespace + '<A:box a:b="bad" />', 'TS2322'),
            (True, namespace + '<A:missing />', 'TS2339'),
        ]:
            options = {'jsx': 'preserve', 'noImplicitAny': strict}
            (path.parent / 'tsconfig.json').write_text(json.dumps({'compilerOptions': options}))
            path.write_text(source)
            result = subprocess.run([ROOT / 'build/ziran-compile', 'check', path.name],
                                    cwd=tmp, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                    capture_output=True, text=True, timeout=10)
            output = result.stderr + result.stdout
            assert (result.returncode == 0) == (expected is None), (source, output)
            if expected:
                assert re.findall(r'\b(TS\d+):', output)[:1] == [expected], (source, output)


if __name__ == '__main__':
    test_preserve()
    test_intrinsics()
