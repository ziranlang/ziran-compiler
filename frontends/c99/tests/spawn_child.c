#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(expr)                                                                    \
  do {                                                                                 \
    int err = (expr);                                                                  \
    if (err) {                                                                         \
      printf("line %d: %d\n", __LINE__, err);                                          \
      return 1;                                                                        \
    }                                                                                  \
  } while (0)

int main(void) {
  int in[2], out[2], status;
  CHECK(pipe2(in, O_CLOEXEC));
  CHECK(pipe2(out, O_CLOEXEC));
  CHECK(write(in[1], "o", 1) != 1);
  int keep = open("/dev/null", O_RDWR | O_CLOEXEC);
  CHECK(keep < 3);
  posix_spawn_file_actions_t a;
  posix_spawnattr_t attr;
  CHECK(posix_spawn_file_actions_init(&a));
  CHECK(posix_spawnattr_init(&attr));
  CHECK(posix_spawn_file_actions_addchdir_np(&a, "/"));
  CHECK(posix_spawn_file_actions_adddup2(&a, in[0], 0));
  CHECK(posix_spawn_file_actions_adddup2(&a, out[1], 1));
  CHECK(posix_spawn_file_actions_adddup2(&a, keep, 2));
  CHECK(posix_spawn_file_actions_adddup2(&a, keep, keep));
  sigset_t defaults;
  CHECK(sigemptyset(&defaults));
  CHECK(sigaddset(&defaults, SIGPIPE));
  CHECK(posix_spawnattr_setsigdefault(&attr, &defaults));
  CHECK(posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGDEF));
  char *args[] = {"custom-name", "-c",
                  "read x; printf '%s' \"$0:$VALUE:$PWD:$x\"; exit 37", NULL};
  char *env[] = {"VALUE=a=b", NULL};
  pid_t pid = -1;
  CHECK(posix_spawn(&pid, "/missing-spawn-file", &a, &attr, args, env) != ENOENT ||
        pid != -1);
  CHECK(posix_spawn(&pid, "/bin/sh", &a, &attr, args, env));
  CHECK(close(in[0]));
  CHECK(write(in[1], "k\n", 2) != 2);
  CHECK(close(in[1]));
  struct rusage usage = {0};
  CHECK(wait4(pid, &status, 0, &usage) != pid || status != (37 << 8));
  CHECK(usage.ru_minflt <= 0 || usage.ru_utime.tv_usec >= 1000000 ||
        usage.ru_stime.tv_usec >= 1000000);
  CHECK(wait4(pid, &status, WNOHANG, &usage) != -1 || errno != ECHILD);
  int alias = dup(out[0]);
  CHECK(alias < 0);
  int bytes = -1;
  CHECK(ioctl(out[1], FIONREAD, &bytes) || bytes != 20);
  CHECK(close(out[1]));
  CHECK(ioctl(alias, FIONREAD, (int *)NULL) != -1 || errno != EFAULT);
  CHECK(ioctl(out[0], FIONREAD, &bytes) || bytes != 20);
  char buf[64] = {0};
  CHECK(read(alias, buf, 7) != 7);
  CHECK(ioctl(out[0], TIOCINQ, &bytes) || bytes != 13);
  CHECK(close(out[0]));
  CHECK(ioctl(out[0], FIONREAD, &bytes) != -1 || errno != EBADF || bytes != 13);
  CHECK(read(alias, buf + 7, 56) != 13 || strcmp(buf, "custom-name:a=b:/:ok"));
  CHECK(ioctl(alias, FIONREAD, &bytes) || bytes != 0);
  CHECK(read(alias, buf, 1));
  CHECK(close(alias));
  CHECK(close(keep));
  CHECK(posix_spawnattr_destroy(&attr));
  CHECK(posix_spawn_file_actions_destroy(&a));
  CHECK(setenv("PATH", "/missing:/bin", 1));
  CHECK(posix_spawnp(&pid, "true", NULL, NULL, args, env));
  CHECK(wait(&status) != pid || status);
  CHECK(posix_spawn_file_actions_init(&a));
  CHECK(posix_spawn_file_actions_addopen(&a, 7, "/", O_RDONLY | O_DIRECTORY, 0));
  CHECK(posix_spawn_file_actions_addfchdir_np(&a, 7));
  CHECK(posix_spawn_file_actions_addclose(&a, 7));
  CHECK(posix_spawnattr_init(&attr));
  CHECK(posix_spawnattr_setpgroup(&attr, 0));
  CHECK(posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP));
  CHECK(posix_spawn(&pid, "bin/true", &a, &attr, args, env));
  CHECK(waitpid(-pid, &status, 0) != pid || status);
  CHECK(posix_spawn_file_actions_adddup2(&a, 7, 1));
  CHECK(posix_spawn(&pid, "/bin/true", &a, NULL, args, env) != EBADF);
  CHECK(posix_spawnattr_destroy(&attr));
  CHECK(posix_spawn_file_actions_destroy(&a));
  puts("spawn child ok");
  return 0;
}
