"""Run the same O_PATH contract on Linux and in the portable ZX filesystem."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / 'build/ziran-compile'
SOURCE = r'''
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { printf("failed line %d errno %d\n", __LINE__, errno); return 1; } } while (0)
#define FAILS(x, e) do { errno = 0; CHECK((x) == -1 && errno == (e)); } while (0)

int main(void) {
  struct stat st;
  char buf[16];
  int cwd = open(".", O_PATH | O_DIRECTORY);
  CHECK(cwd >= 0 && mkdir("dir", 0700) == 0);
  int dir = open("dir", O_PATH | O_DIRECTORY | O_WRONLY | O_CLOEXEC);
  CHECK(dir >= 0 && fcntl(dir, F_GETFL) == (O_PATH | O_DIRECTORY));
  CHECK(fcntl(dir, F_GETFD) == FD_CLOEXEC);
  CHECK(!fdopendir(dir) && errno == EBADF);
  FAILS(read(dir, buf, 1), EBADF);
  CHECK(rename("dir", "moved") == 0 && fchdir(dir) == 0);
  int w = open("file", O_CREAT | O_WRONLY, 0600);
  CHECK(w >= 0 && write(w, "abc", 3) == 3 && close(w) == 0);
  CHECK(fchdir(cwd) == 0 && close(cwd) == 0);
  int flags = O_PATH | O_RDWR | O_TRUNC | O_CREAT | O_EXCL | O_APPEND | O_NONBLOCK;
  FAILS(openat(dir, "absent", flags, 0600), ENOENT);
  FAILS(openat(dir, "file", O_PATH | O_DIRECTORY), ENOTDIR);
  int fd = openat(dir, "file", flags, 0600);
  CHECK(fd >= 0 && fcntl(fd, F_GETFL) == O_PATH);
  CHECK(fstat(fd, &st) == 0 && st.st_size == 3);
  ino_t ino = st.st_ino;
  FAILS(openat(fd, "child", O_PATH), ENOTDIR);
  FAILS(read(fd, buf, 1), EBADF);
  FAILS(pread(fd, buf, 1, 0), EBADF);
  FAILS(write(fd, "!", 1), EBADF);
  FAILS(pwrite(fd, "!", 1, 0), EBADF);
  struct iovec v = {buf, 1};
  FAILS(readv(fd, &v, 1), EBADF);
  FAILS(ftruncate(fd, 0), EBADF);
  FAILS(fsync(fd), EBADF);
  FAILS(lseek(fd, 0, SEEK_SET), EBADF);
  FAILS(fchmod(fd, 0777), EBADF);
  FAILS(fchown(fd, -1, -1), EBADF);
  CHECK(fchownat(fd, "", -1, -1, AT_EMPTY_PATH) == 0);
  CHECK(faccessat(fd, "", R_OK, AT_EMPTY_PATH) == 0);
  CHECK(utimensat(fd, "", NULL, AT_EMPTY_PATH) == 0);
  FAILS(fcntl(fd, F_SETFL, O_APPEND), EBADF);
  CHECK(mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0) == MAP_FAILED && errno == EBADF);
  struct pollfd item = {fd, POLLIN, 0};
  CHECK(poll(&item, 1, 0) == 1 && item.revents == POLLNVAL);
  CHECK(symlinkat("file", dir, "link") == 0);
  FAILS(openat(dir, "link", O_NOFOLLOW), ELOOP);
  int follow = openat(dir, "link", O_PATH);
  CHECK(follow >= 0 && fstat(follow, &st) == 0 && st.st_ino == ino && close(follow) == 0);
  CHECK(linkat(fd, "", dir, "alias", AT_EMPTY_PATH) == 0);
  CHECK(unlinkat(dir, "file", 0) == 0);
  FAILS(openat(dir, "link", O_PATH), ENOENT);
  FAILS(openat(dir, "link", O_PATH | O_NOFOLLOW | O_DIRECTORY), ENOTDIR);
  int linkfd = openat(dir, "link", O_PATH | O_NOFOLLOW);
  CHECK(linkfd >= 0 && fcntl(linkfd, F_GETFL) == (O_PATH | O_NOFOLLOW));
  CHECK(unlinkat(dir, "link", 0) == 0);
  CHECK(fstatat(linkfd, "", &st, AT_EMPTY_PATH) == 0 && S_ISLNK(st.st_mode));
  CHECK(readlinkat(linkfd, "", buf, 3) == 3 && !memcmp(buf, "fil", 3));
  CHECK(close(linkfd) == 0);
  CHECK(fchmodat(dir, "alias", 0, 0) == 0);
  FAILS(openat(dir, "alias", O_RDONLY), EACCES);
  int denied = openat(dir, "alias", O_PATH);
  CHECK(denied >= 0 && close(denied) == 0);
  CHECK(chmod("moved", 0100) == 0);
  CHECK(fstatat(dir, "alias", &st, 0) == 0 && st.st_ino == ino);
  FAILS(openat(dir, "new", O_CREAT | O_RDWR, 0600), EACCES);
  FAILS(linkat(fd, "", dir, "new", AT_EMPTY_PATH), EACCES);
  FAILS(unlinkat(dir, "alias", 0), EACCES);
  CHECK(chmod("moved", 0) == 0);
  int locked = open("moved", O_PATH | O_DIRECTORY);
  CHECK(locked >= 0);
  FAILS(fchdir(locked), EACCES);
  FAILS(openat(locked, "alias", O_PATH), EACCES);
  CHECK(close(locked) == 0 && chmod("moved", 0700) == 0);
  int copy = fcntl(fd, F_DUPFD_CLOEXEC, 10);
  CHECK(copy >= 10 && fcntl(copy, F_GETFD) == FD_CLOEXEC);
  CHECK(close(fd) == 0 && unlinkat(dir, "alias", 0) == 0);
  CHECK(fstat(copy, &st) == 0 && st.st_ino == ino && !st.st_nlink && st.st_size == 3);
  FAILS(linkat(copy, "", dir, "gone", AT_EMPTY_PATH), ENOENT);
  FAILS(read(copy, buf, 1), EBADF);
  CHECK(close(copy) == 0);
  FAILS(fstat(copy, &st), EBADF);
  int other = dup(dir);
  CHECK(other >= 0 && fcntl(other, F_GETFD) == 0 && close(dir) == 0);
  CHECK(mkdirat(other, "sub", 0700) == 0 && unlinkat(other, "sub", AT_REMOVEDIR) == 0);
  CHECK(rmdir("moved") == 0 && fstat(other, &st) == 0 && !st.st_nlink);
  CHECK(close(other) == 0);
  puts("O_PATH passed");
  return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory() as directory:
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=directory)
        entry = Path(directory) / 'main.c'
        entry.write_text(SOURCE)
        for command in (['cc', '-std=c99', '-Wall', '-Werror', entry, '-o', 'native'],
                        ['./native'], [COMPILER, 'build', entry, '-o', 'path.zx'],
                        [COMPILER, 'run', 'path.zx']):
            subprocess.run(command, cwd=directory, env=env, check=True, timeout=60)


if __name__ == '__main__':
    main()
