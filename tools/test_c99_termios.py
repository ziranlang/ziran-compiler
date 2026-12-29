"""Compare Linux and saved ZX control characters on fresh PTYs."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / 'build/ziran-compile'
SOURCE = r'''
#define _GNU_SOURCE
#include <pty.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed line %d\n", __LINE__); return 1; } } while (0)

int main(void) {
  int master, slave;
  struct termios settings;
  int slots[] = {VINTR, VQUIT, VERASE, VKILL, VEOF, VTIME, VMIN, VSWTC, VSTART,
                 VSTOP, VSUSP, VEOL, VREPRINT, VDISCARD, VWERASE, VLNEXT, VEOL2};
  CHECK(openpty(&master, &slave, NULL, NULL, NULL) == 0);
  CHECK(tcgetattr(slave, &settings) == 0);
  for (int i = 0; i < 17; ++i) {
    CHECK(slots[i] == i && slots[i] < NCCS);
    settings.c_cc[slots[i]] = 128 + i;
  }
  settings.c_lflag |= ICANON;
  settings.c_lflag &= ~ECHO;
  settings.c_cc[VEOF] = 29;
  CHECK(tcsetattr(slave, TCSANOW, &settings) == 0);
  struct termios actual;
  CHECK(tcgetattr(master, &actual) == 0);
  for (int i = 0; i < 17; ++i) {
    CHECK(actual.c_cc[i] == settings.c_cc[i]);
  }
  char input[] = {'a', 4, 29, 29};
  char buf[8];
  CHECK(write(master, input, 4) == 4);
  CHECK(read(slave, buf, sizeof buf) == 2 && buf[0] == 'a' && buf[1] == 4);
  CHECK(read(slave, buf, sizeof buf) == 0);
  CHECK(close(slave) == 0 && close(master) == 0);
  puts("termios passed");
  return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory() as directory:
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=directory)
        entry = Path(directory) / 'main.c'
        entry.write_text(SOURCE)
        for command in (['cc', '-std=c99', '-Wall', '-Werror', entry, '-o', 'native', '-lutil'],
                        ['./native'], [COMPILER, 'build', entry, '-o', 'termios.zx'],
                        [COMPILER, 'run', 'termios.zx']):
            subprocess.run(command, cwd=directory, env=env, check=True, timeout=30)


if __name__ == '__main__':
    main()
