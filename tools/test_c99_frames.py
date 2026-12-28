"""Verify shadow frames and value-parent discovery with the current SDK compiler."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / 'build/ziran-compile'
FRAMES = '''#include <stdint.h>
static int walk(int depth, uintptr_t parent) {
  uintptr_t here = (uintptr_t)__builtin_frame_address(0);
  if (!here || (parent && here >= parent)) return 1;
  if (depth && walk(depth - 1, here)) return 2;
  return here != (uintptr_t)__builtin_frame_address(1 - 1);
}
int main(void) { return walk(40, 0); }
'''
MAP = '''#include <zx.h>
int main(void) {
  zx_value m = zxv_new_map(zxv_undefined());
  return zxv_value_type(m) == ZXV_UNDEFINED;
}
'''


def main():
    with tempfile.TemporaryDirectory() as directory:
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=directory)
        source = Path(directory) / 'main.c'
        image = Path(directory) / 'main.zx'
        command = [COMPILER, 'build', source, '--target', 'zx', '-o', image]
        for text, needs_parents in [(FRAMES, False), (MAP, True)]:
            source.write_text(text)
            result = subprocess.run(command, env=dict(env, ZIRAN_COMPILER_PROFILE='1'),
                                    capture_output=True, text=True)
            assert result.returncode == 0, result.stderr[:1000]
            parsed = [r['module'] for r in json.loads(result.stderr)['records']
                      if r['phase'] == 'c99.parse']
            assert any(m.endswith('/javascript/parents.c') for m in parsed) == needs_parents, parsed
            info = json.loads(subprocess.check_output([COMPILER, 'inspect', image], env=env))
            assert any(m['id'].endswith('/javascript/parents.c') for m in info['modules']) == needs_parents
            subprocess.run([COMPILER, 'run', image], env=env, check=True)
        for level in ('1', '0.5', 'depth'):
            source.write_text(FRAMES.replace('frame_address(0)', f'frame_address({level})'))
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            assert result.returncode != 0 and ('level zero' in result.stderr or
                                               'constant expression' in result.stderr), result.stderr
    print('C99 frame addresses, invalid levels and value-parent discovery passed')


if __name__ == '__main__':
    main()
