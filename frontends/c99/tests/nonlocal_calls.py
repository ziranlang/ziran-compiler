"""Check whole-program nonlocal returns with the SDK driver and independent reader."""
from pathlib import Path
import os
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[5]
SAFE = '''
#ifdef DECLARE_JUMPS
int __zxv_c_setjmp(void *);
#endif
static int odd(int);
static int even(int n) { return n == 0 || odd(n - 1); }
static int odd(int n) { return n && even(n - 1); }
int main(void) { return !even(10) || odd(10); }
'''
MAIN = '''
#include <setjmp.h>
static jmp_buf env;
void escape(int n) { longjmp(env, n); }
void relay(int, void (*)(int));
void direct(void);
int after;
static void start(int n) {
  relay(n, escape);
  after = 1;
}
int main(void) {
  switch (setjmp(env)) {
  case 0: start(3); return 1;
  case 7: direct(); return 2;
  case 9: return after;
  default: return 3;
  }
}
'''
RELAY = '''
void escape(int);
extern int after;
void direct(void) { escape(9); after = 2; }
void relay(int, void (*)(int));
static void next(int n, void (*fn)(int)) {
  if (n) relay(n - 1, fn);
  else fn(7);
  after = 3;
}
void relay(int n, void (*fn)(int)) {
  next(n, fn);
  after = 4;
}
'''


def main():
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT))
    driver = ROOT / 'build/ziran-compile'
    with tempfile.TemporaryDirectory(prefix='nonlocal-calls-') as tmp:
        work = Path(tmp)
        source, relay = work / 'main.c', work / 'relay.c'

        def build(name, *args):
            image = work / (name + '.zx')
            for command in ([driver, 'build', source, *args, '--target', 'zx', '-o', image],
                            [ROOT / 'spec/zx-spec/build/zx01-check', image],
                            [driver, 'run', image]):
                subprocess.run(command, cwd=ROOT, env=env, check=True, timeout=60,
                               stdout=subprocess.DEVNULL)
            return image.read_bytes()

        source.write_text(SAFE)
        whole = '-DZIRAN_C_WHOLE_PROGRAM'
        assert build('plain', whole) == build('declared', whole, '-DDECLARE_JUMPS')
        source.write_text(MAIN)
        relay.write_text(RELAY)
        build('ordinary', relay)
        build('closed', relay, whole)
        print('PASS recursive calls, cross-file longjmp and indirect callbacks')


if __name__ == '__main__':
    main()
