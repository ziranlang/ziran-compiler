"""A C-only producer must preserve declared types for a separate tree consumer."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def check(work):
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT))

    def run(*command):
        return subprocess.check_output(command, cwd=ROOT, env=env)

    run('make', '-s', '-j1', 'build/ziran-compile', 'compiler-languages', 'LANGUAGES=c99')
    run(sys.executable, 'tests/compiler/typed_imports.py', '--prepare', work)
    image = work / 'api.zx'
    reference = image.read_bytes()
    image.unlink()
    run('build/ziran-compile-c99', 'source', work / 'api.c', '-o', image)
    assert image.read_bytes() == reference
    run('spec/zx-spec/build/zx01-check', image)
    consumer = work / 'direct.zx'
    run('build/ziran-compile', 'source', work / 'consumer-zx.ts', '-o', consumer)
    run('spec/zx-spec/build/zx01-check', consumer)
    assert run('build/ziran-run', consumer) == b'42\n'

    # Native build publishes all editor views even for a single input language.
    for compiler, name in [('ziran-compile', 'full'), ('ziran-compile-c99', 'direct')]:
        run('build/' + compiler, 'build', work / 'api.c', '--target', 'zx',
            '-o', work / (name + '.zx'))
    for suffix in ('', '.h', '.lua', '.pyi', '.d.ts'):
        expected = (work / ('full.zx' + suffix)).read_bytes()
        assert expected and (work / ('direct.zx' + suffix)).read_bytes() == expected, suffix

    manual = work / 'manual.c'
    manual.write_text('#include <ziran_value.h>\n'
                      'static void zx_module_init(void) { '
                      'zxv_type_source("export type Item = number;"); }\n')
    output = work / 'manual.zx'
    reject = subprocess.run(['build/ziran-compile-c99', 'source', manual, '-o', output],
                            cwd=ROOT, env=env, capture_output=True, text=True)
    assert reject.returncode and not output.exists()
    assert 'zxv_type_source requires TypeScript' in reject.stderr, reject.stderr

    exports = {
        'json': 'zxv_json_stringify(zxv_string("value"))',
        'regexp': 'zxv_import("ziran/javascript/regexp.c", "installRegExp")',
    }
    for name in ('json', 'regexp', 'both'):
        source = work / (name + '.c')
        body = ''.join('zxv_export("' + (key if name == 'both' else 'value') + '", ' + expr + ');'
                       for key, expr in exports.items() if name in (key, 'both'))
        source.write_text('#include <ziran_value.h>\n'
                          'static void zx_module_init(void) { ' + body + ' }\n')
        full = work / (name + '.zx')
        direct = work / (name + '-direct.zx')
        run('build/ziran-compile', 'source', source, '-o', full)
        run('build/ziran-compile-c99', 'source', source, '-o', direct)
        assert full.read_bytes() == direct.read_bytes(), name
        run('spec/zx-spec/build/zx01-check', direct)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='direct-declarations-') as directory:
        check(Path(directory) / 'typed')
