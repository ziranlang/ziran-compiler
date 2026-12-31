"""Compare a C-only compiler's sibling and nested imports on CPU and GPU."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def check(work):
    # The first sibling imports a pending sibling. Their distinct headers and
    # line continuations exercise both the batch and the deferred lexer.
    for name, value in [('first', 40), ('second', 2)]:
        (work / (name + '.h')).write_text(f'#define VALUE {value}\n')
        nested = 'zxv_export("other", zxv_import("./second.c", "n"));' if name == 'first' else ''
        (work / (name + '.c')).write_text(
            f'#include <ziran_value.h>\n#include "{name}.h"\n'
            'static void zx_module_init(void) { zxv_export("n", zxv_num\\\nber(VALUE)); '
            + nested + ' }\n')
    source = work / 'main.c'
    source.write_text('#include <ziran_value.h>\nstatic void zx_module_init(void) {\n'
                      '  zxv_export("a", zxv_import("./first.c", "n"));\n'
                      '  zxv_export("b", zxv_import("./second.c", "n"));\n}\n')
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_GPU_C99_BYTES='0')
    env.pop('ZIRAN_PRELINK_READ', None)
    images = []
    for name, options in [('cpu', []), ('gpu', ['--gpu'])]:
        target = work / (name + '.zx')
        result = subprocess.run(['build/ziran-compile-c99', 'build', source, '--target', 'zx',
                                 '-o', target, *options], cwd=ROOT, env=env, text=True,
                                stderr=subprocess.PIPE)
        assert not result.returncode, result.stderr
        if options:
            assert 'gpu: split ' in result.stderr, result.stderr
        images.append(target.read_bytes())
    assert images[0] == images[1]
    subprocess.run(['spec/zx-spec/build/zx01-check', target], cwd=ROOT, check=True)
    print('PASS identical C99 sibling import images', len(images[0]), 'bytes')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='c99-batch-') as directory:
        check(Path(directory))
