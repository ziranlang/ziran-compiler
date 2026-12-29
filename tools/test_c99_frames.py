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
SWAPS = '''#include <stdint.h>
_Static_assert(__builtin_bswap16(0x123456) == 0x5634, "truncate before swap");
_Static_assert(__builtin_bswap32(0x12345678) == 0x78563412, "swap32");
_Static_assert(__builtin_bswap64(0x0123456789abcdefULL) == 0xefcdab8967452301ULL, "swap64");
static uint32_t swapped = __builtin_bswap32(0x01020304);
int main(void) {
  volatile uint64_t values[] = {0xFEDCBA9876543210ULL, 0x80000001, 0x123480ff};
  int i = 0;
  if (__builtin_bswap64(values[i++]) != 0x1032547698BADCFEULL || i != 1) return 1;
  if (__builtin_bswap32(values[i++]) != 0x01000080 || i != 2) return 2;
  if (__builtin_bswap16(values[i++]) != 0xff80 || i != 3) return 3;
  if (sizeof(__builtin_bswap16(i++)) != 2 || i != 3) return 4;
  return swapped != 0x04030201 || __builtin_bswap32(-1) != UINT32_MAX;
}
'''
COUNTS = '''#include <stdint.h>
_Static_assert(__builtin_popcount(-1) == 32, "unsigned conversion");
_Static_assert(__builtin_popcount(0x100000001ULL) == 1, "truncate before count");
_Static_assert(__builtin_ctzll(1ULL << 63) == 63, "high bit");
_Static_assert(__builtin_popcountl(~0UL) == 64, "unsigned long");
static int zeros = __builtin_ctzl(0x100000000UL);
int main(void) {
  volatile uint64_t values[] = {0, UINT64_MAX, 0x8000000100000000ULL, 0x80000004};
  int i = 0;
  if (__builtin_popcount(values[i++]) || i != 1) return 1;
  if (__builtin_popcountll(values[i++]) != 64 || i != 2) return 2;
  if (__builtin_ctzl(values[i++]) != zeros || i != 3 || zeros != 32) return 3;
  if (__builtin_ctz(values[i++]) != 2 || i != 4) return 4;
  if (sizeof(__builtin_popcountl(i++)) != sizeof(int) || i != 4) return 5;
  for (unsigned j = 0; j < 64; ++j) {
    uint64_t bit = UINT64_C(1) << j;
    if (__builtin_ctzll(bit) != j || __builtin_popcountl(bit - 1) != j) return 6;
    if (j < 32 && (__builtin_ctz(bit) != j || __builtin_popcount(bit - 1) != j)) return 7;
  }
  return __builtin_popcount(values[2]) != 0 || __builtin_popcountll(values[2]) != 2;
}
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
ATOMICS = '''#include <stdint.h>
static _Thread_local unsigned visits;
static unsigned visit(void) { return ++visits; }
int main(void) {
  if (visit() != 1 || visit() != 2) return 10;
  __atomic_signal_fence(__ATOMIC_SEQ_CST);
  if (!__atomic_always_lock_free(8, 0) || __atomic_always_lock_free(3, 0)) return 9;
  uint8_t a[2] = {0, 7}; uint8_t *p = a;
  __atomic_store_n(p++, 511, __ATOMIC_RELEASE);
  if (p != a+1 || __atomic_fetch_add(a, 1, 0) != 255 || a[0]) return 1;
  if (__atomic_fetch_sub(p, 2, 1) != 7 || __atomic_fetch_or(p, 8, 2) != 5) return 2;
  if (__atomic_fetch_and(p, 9, 3) != 13 || __atomic_fetch_xor(p, 2, 4) != 9) return 3;
  if (__atomic_exchange_n(p, 1, 5) != 11 || *p != 1) return 4;
  uint8_t *cursor = a;
  unsigned step = 1;
  if (__atomic_sub_fetch(cursor++, step++, __ATOMIC_ACQ_REL) != 255 ||
      a[0] != 255 || cursor != a+1 || step != 2) return 13;
  if (__atomic_add_fetch(a, 2, 0) != 1 || a[0] != 1) return 14;
  if (__atomic_or_fetch(a, 14, 1) != 15 || __atomic_and_fetch(a, 7, 2) != 7 ||
      __atomic_xor_fetch(a, 6, 3) != 1 || a[0] != 1) return 15;
  uint64_t count = UINT64_MAX;
  if (__atomic_add_fetch(&count, 1, 5) || count) return 16;
  if (__atomic_sub_fetch(&count, 1, 4) != UINT64_MAX || count != UINT64_MAX) return 17;
  volatile int word = 1;
  int prior = 1;
  if (!__atomic_compare_exchange_n(&word, &prior, 2, 0, 5, 5) || word != 2) return 11;
  if (__atomic_compare_exchange_n(&word, &prior, 3, 0, 5, 5) || prior != 2) return 12;
  uint64_t x = UINT64_MAX, expected = 0;
  if (__atomic_compare_exchange_n(&x, &expected, 6, 0, 5, 5)) return 5;
  if (expected != UINT64_MAX || x != UINT64_MAX) return 6;
  if (!__atomic_compare_exchange_n(&x, &expected, 6, 1, 4, 2)) return 7;
  if (x != 6 || expected != UINT64_MAX) return 8;
  __atomic_store_n(&p, a, 0);
  return __atomic_exchange_n(&p, a+1, 5) != a || p != a+1;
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
        for text, needs_parents in [(FRAMES, False), (SWAPS, False), (COUNTS, False), (LOADS, False), (ATOMICS, False), (MAP, True)]:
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
        for op in ('bswap32', 'popcountll', 'ctzl'):
            source.write_text('int main(void) { return __builtin_' + op + '("x"); }')
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            assert result.returncode != 0 and 'requires a number' in result.stderr, result.stderr
        for order in ('__ATOMIC_RELEASE', '__ATOMIC_ACQ_REL', '12'):
            source.write_text(LOADS.replace('__ATOMIC_RELAXED', order))
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            assert result.returncode != 0 and 'invalid atomic load order' in result.stderr, result.stderr
        for before, after, error in [('unsigned visit(', '_Thread_local unsigned visit(', 'requires an object'),
                                     ('__ATOMIC_RELEASE', '2', 'store order'),
                                     ('signal_fence(__ATOMIC_SEQ_CST)', 'signal_fence(8)', 'fence order'),
                                     ('1, 4, 2)', '1, 4, 3)', 'failure order'),
                                     ('volatile int word', 'const int word', 'writable object'),
                                     ('sub_fetch(cursor++', 'sub_fetch(&cursor', 'invalid object'),
                                     ('add_fetch(a, 2, 0)', 'add_fetch(a, 2, -1)', 'invalid atomic order'),
                                     ('int prior', 'volatile int prior', 'expected pointer'),
                                     ('int prior', 'const int prior', 'expected pointer'),
                                     ('&expected, 6', 'p, 6', 'expected pointer')]:
            source.write_text(ATOMICS.replace(before, after))
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            assert result.returncode != 0 and error in result.stderr, result.stderr
        for level in ('1', '0.5', 'depth'):
            source.write_text(FRAMES.replace('frame_address(0)', f'frame_address({level})'))
            result = subprocess.run(command, env=env, capture_output=True, text=True)
            assert result.returncode != 0 and ('level zero' in result.stderr or
                                               'constant expression' in result.stderr), result.stderr
    print('C99 alignment, byte swaps, bit counts, atomic operations, frame addresses, invalid levels and value-parent discovery passed')


if __name__ == '__main__':
    main()
