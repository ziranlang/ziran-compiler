#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

static int cancel(short flags) {
  char *args[] = {"sleep", "5", NULL}, *env[] = {NULL};
  pid_t pid;
  int status;
  posix_spawnattr_t attr;
  if (posix_spawnattr_init(&attr) || posix_spawnattr_setpgroup(&attr, 0) ||
      posix_spawnattr_setflags(&attr, flags) ||
      posix_spawn(&pid, "/bin/sleep", NULL, &attr, args, env) ||
      posix_spawnattr_destroy(&attr)) {
    return 1;
  }
  if (kill(pid, 0) || kill(pid, 65) != -1 || errno != EINVAL) {
    return 2;
  }
#ifdef ZIRAN_SIGNAL_SEND_H
  if (!flags && (killpg(pid, 0) != -1 || errno != EPERM)) {
    return 3;
  }
#endif
  if (kill(pid, SIGSTOP) || waitpid(pid, &status, WUNTRACED) != pid ||
      !WIFSTOPPED(status)) {
    return 4;
  }
  if (kill(flags ? -pid : pid, SIGCONT) || waitpid(pid, &status, WCONTINUED) != pid ||
      !WIFCONTINUED(status)) {
    return 5;
  }
  if (flags ? killpg(pid, SIGKILL) : kill(pid, SIGKILL)) {
    return 6;
  }
  if (waitpid(pid, &status, 0) != pid || !WIFSIGNALED(status) ||
      WTERMSIG(status) != SIGKILL) {
    return 7;
  }
#ifdef ZIRAN_SIGNAL_SEND_H
  if (kill(pid, 0) != -1 || errno != ESRCH || killpg(pid, 0) != -1 || errno != ESRCH) {
    return 8;
  }
#endif
  return 0;
}

int main(void) {
  if (kill(getpid(), 0)) {
    return 9;
  }
#ifdef ZIRAN_SIGNAL_SEND_H
  if (kill(getppid(), 0) != -1 || errno != ESRCH || kill(0, 0) != -1 ||
      kill(-1, 0) != -1 || kill(INT_MIN, 0) != -1 || killpg(1, 0) != -1 ||
      killpg(0, 0) != -1) {
    return 10;
  }
#endif
  int result = cancel(0);
  if (!result) {
    result = cancel(POSIX_SPAWN_SETPGROUP);
  }
  if (!result) {
    result = cancel(POSIX_SPAWN_SETSID);
  }
  printf("child signals %d\n", result);
  return result;
}
