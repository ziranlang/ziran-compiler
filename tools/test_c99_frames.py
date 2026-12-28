"""Verify shadow frames and value-parent discovery with the current SDK compiler."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / 'build/ziran-compile'
FRAMES = '''#include <stdint.h>
#include <stddef.h>
typedef int callback(void);
struct allocation { char prefix; max_align_t alignment; unsigned char data[]; };
_Static_assert(_Alignof(max_align_t) == 8, "maximum alignment");
_Static_assert(_Alignof(double[3]) == _Alignof(struct allocation), "array alignment");
_Static_assert(_Alignof(char) == 1 && _Alignof(short) == 2, "scalar alignment");
_Static_assert(offsetof(struct allocation, data) % _Alignof(max_align_t) == 0, "arena");
_Static_assert(sizeof(uintptr_t) == sizeof(void *), "pointer width");
struct layout { _Static_assert(1, "record"); int field; };
static int walk(int depth, uintptr_t parent) {
  _Static_assert(sizeof(struct layout) == sizeof(int), "layout");
  uintptr_t here = (uintptr_t)__builtin_frame_address(0);
  if (!here || (parent && here >= parent)) return 1;
  if (depth && walk(depth - 1, here)) return 2;
  return here != (uintptr_t)__builtin_frame_address(1 - 1);
}
int main(void) { return walk(40, 0); }
'''
LOADS = '''#include <stdint.h>
int main(void) {
  int values[2] = {17, 29};
  int *cursor = values;
  int result = __atomic_load_n(cursor++, __ATOMIC_RELAXED);
  if (result != 17 || __atomic_load_n(&cursor, __ATOMIC_ACQUIRE) != &values[1]) return 1;
  volatile uint64_t wide = UINT64_C(18446744073709551615);
  if (__atomic_load_n(&wide, __ATOMIC_SEQ_CST) != UINT64_MAX) return 2;
  return __atomic_load_n(cursor, __ATOMIC_CONSUME) != 29;
}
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
        for text, needs_parents in [(FRAMES, False), (LOADS, False), (MAP, True)]:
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
        for operand in ('void', 'struct incomplete', 'int[]', 'callback', '1', 'int named'):
            source.write_text(FRAMES.replace('_Alignof(char)', f'_Alignof({operand})'))
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            assert result.returncode != 0 and '_Alignof requires' in result.stderr, result.stderr
        for test, diagnostic in [('0', 'static assertion failed: layout'),
                                 ('depth', 'constant expression'), ('1.5', 'integer expression')]:
            source.write_text(FRAMES.replace('sizeof(struct layout) == sizeof(int)', test))
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            assert result.returncode != 0 and diagnostic in result.stderr, result.stderr
        for order in ('__ATOMIC_RELEASE', '__ATOMIC_ACQ_REL', '12'):
            source.write_text(LOADS.replace('__ATOMIC_RELAXED', order))
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            assert result.returncode != 0 and 'invalid atomic load order' in result.stderr, result.stderr
        for level in ('1', '0.5', 'depth'):
            source.write_text(FRAMES.replace('frame_address(0)', f'frame_address({level})'))
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            assert result.returncode != 0 and ('level zero' in result.stderr or
                                               'constant expression' in result.stderr), result.stderr
    print('C99 alignment, atomic loads, frame addresses, invalid levels and value-parent discovery passed')


if __name__ == '__main__':
    main()
