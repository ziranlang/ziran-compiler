"""Compare anonymous descriptor creation on Linux and in a saved ZX image."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / 'build/ziran-compile'
SOURCE = r'''
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { printf("failed line %d errno %d\n", __LINE__, errno); return 1; } } while (0)
#define FAILS(x, e) do { errno = 0; CHECK((x) == -1 && errno == (e)); } while (0)

int main(void) {
  struct stat st;
  char buf[4];
  umask(0027);
  CHECK(mkdir("dir", 0700) == 0);
  int dir = open("dir", O_DIRECTORY | O_RDONLY);
  CHECK(dir >= 0);
  int fd = open("dir", O_TMPFILE | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
  CHECK(fd >= 0 && fcntl(fd, F_GETFD) == FD_CLOEXEC);
  CHECK(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && !st.st_nlink);
  CHECK((st.st_mode & 0777) == 0600 && st.st_size == 0);
  CHECK(write(fd, "data", 4) == 4 && lseek(fd, 0, SEEK_SET) == 0);
  FAILS(linkat(fd, "", dir, "hidden", AT_EMPTY_PATH), ENOENT);
  int copy = dup(fd);
  CHECK(copy >= 0 && close(fd) == 0);
  FAILS(close(fd), EBADF);
  CHECK(read(copy, buf, 4) == 4 && !memcmp(buf, "data", 4));
  CHECK(read(copy, buf, 1) == 0 && close(copy) == 0);
  FAILS(read(copy, buf, 1), EBADF);
  fd = openat(dir, ".", O_TMPFILE | O_WRONLY, 0666);
  CHECK(fd >= 0 && fstat(fd, &st) == 0 && (st.st_mode & 0777) == 0640);
  FAILS(read(fd, buf, 1), EBADF);
  CHECK(write(fd, "a", 1) == 1 && linkat(fd, "", dir, "published", AT_EMPTY_PATH) == 0);
  CHECK(fstat(fd, &st) == 0 && st.st_nlink == 1);
  FAILS(open("dir/published", O_TMPFILE | O_RDWR, 0600), ENOTDIR);
  CHECK(unlink("dir/published") == 0);
  FAILS(linkat(fd, "", dir, "again", AT_EMPTY_PATH), ENOENT);
  CHECK(close(fd) == 0);
  FAILS(open("missing", O_TMPFILE | O_RDWR, 0600), ENOENT);
  FAILS(open("dir", O_TMPFILE | O_RDONLY, 0600), EINVAL);
  FAILS(open("dir", O_TMPFILE | O_CREAT | O_RDWR, 0600), EINVAL);
  CHECK(close(dir) == 0 && rmdir("dir") == 0);
  puts("O_TMPFILE passed");
  return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory() as directory:
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=directory)
        entry = Path(directory) / 'main.c'
        entry.write_text(SOURCE)
        for command in (['cc', '-std=c99', '-Wall', '-Werror', entry, '-o', 'native'],
                        ['./native'], [COMPILER, 'build', entry, '-o', 'tmpfile.zx'],
                        [COMPILER, 'run', 'tmpfile.zx']):
            subprocess.run(command, cwd=directory, env=env, check=True, timeout=60)


if __name__ == '__main__':
    main()
