"""Exercise ZX01 optional parameter masks with a supplied ziran-compile."""

from pathlib import Path
import re
import subprocess
import sys
import tempfile


def source(kind, count, optional):
    params = ', '.join(f'p{i}{"?" if i in optional else ""}: number' for i in range(count))
    if kind == 'ts':
        return f'export function wide({params}): number {{ return 1; }}'
    if kind == 'rest':
        return f'export function wide({params}, ...args: number[]): number {{ return 1; }}'
    prototype = ''
    if kind == 'c':
        # C annotations attach to the parameter's source line.
        args = ',\n'.join(('ZX_OPTIONAL ' if i in optional else '') + f'double p{i}'
                          for i in range(count))
        prototype = f'double wide(\n{args});'
        declaration = 'zxv_declared_public();'
    else:
        signature = {
            'text': f'export declare function wide({params}): number;',
            'callback': f'export type Callback = ({params}) => number;',
            'method': f'export interface API {{ wide({params}): number; }}',
            'constructor': f'export interface API {{ new({params}): API; }}',
        }[kind]
        declaration = f'zxv_type_source("{signature}");'
    return f'''#include <ziran_value.h>
{prototype}
static void zx_module_init(void) {{
  {declaration}
  zxv_export("wide", zxv_undefined());
}}
'''


def check(compiler, root, kind, count, optional):
    ts = kind in ('ts', 'rest')
    path = root / ('wide.ts' if ts else 'wide.c')
    path.write_text(source(kind, count, optional))
    args = ['build', path.name, '-o', 'wide.zx'] if ts else ['bindings', path.name]
    result = subprocess.run([compiler, *args], cwd=root, text=True, capture_output=True)
    invalid = sorted(i for i in optional if i >= 32)
    if invalid:
        message = f'ZX01 optional parameter index {invalid[0]} exceeds the mask range 0..31'
        assert result.returncode > 0 and message in result.stderr, (kind, result.stderr)
        return
    assert result.returncode == 0, (kind, result.stderr)
    view = (root / 'wide.zx.d.ts').read_text() if ts else result.stdout
    if kind == 'rest' or (kind == 'ts' and count > 32):
        # A binary import must preserve the exact mask, including a required
        # array slot after bit 31. It must not infer optional bits up to arity.
        (root / 'consumer.ts').write_text(
            'import { wide } from "./wide.zx";\nexport const alias = wide;\n')
        subprocess.run([compiler, 'build', 'consumer.ts', '-o', 'consumer.zx'],
                       cwd=root, check=True, stdout=subprocess.PIPE)
        alias = (root / 'consumer.zx.d.ts').read_text()
        assert re.findall(r'arg(\d+)(\??):', view) == re.findall(r'arg(\d+)(\??):', alias)
    args = re.findall(r'arg(\d+)(\??):', view)
    assert args == [(str(i), '?' if i in optional else '')
                    for i in range(count + (kind == 'rest'))], (kind, view)


if __name__ == '__main__':
    compiler = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        for kind in ('text', 'method', 'constructor', 'callback', 'c', 'ts'):
            check(compiler, root, kind, 32, {31})
            check(compiler, root, kind, 33, {32})
            check(compiler, root, kind, 63, {62})
            check(compiler, root, kind, 63, set())
        check(compiler, root, 'text', 64, {63})
        check(compiler, root, 'text', 64, set())
        check(compiler, root, 'c', 32, {30, 31})
        check(compiler, root, 'rest', 32, {31})
    print('ZX01 optional parameter mask checks passed')
