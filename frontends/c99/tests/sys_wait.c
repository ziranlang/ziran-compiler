#define _GNU_SOURCE
#include <sys/wait.h>
#include <sys/wait.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

#if WNOHANG != 1 || WUNTRACED != 2 || WSTOPPED != WUNTRACED || WEXITED != 4 ||         \
    WCONTINUED != 8 || WNOWAIT != 0x01000000
#error Unexpected wait options
#endif

#ifdef ZIRAN_C99_SYS_WAIT_H
static pid_t start(const char *script) {
  zx_value args = zxv_array();
  zxv_append(args, zxv_string("sh"));
  zxv_append(args, zxv_string("-c"));
  zxv_append(args, zxv_string(script));
  zx_value request =
      zxv_record("child", zxv_string("start"), "path", zxv_string("/bin/sh"), "args",
                 args, "env", zxv_array(), "cwd", zxv_string(""));
  zx_value reply = zxv_call1(zxv_value_service("process"), request);
  if (zxv_as_number(zxv_get(reply, zxv_number(0)))) {
    return -1;
  }
  return (pid_t)zxv_as_number(zxv_get(reply, zxv_number(1)));
}
#endif

int main(void) {
  int word_status = 123;
  if (wait(&word_status) != -1 || errno != ECHILD || word_status != 123 ||
      waitpid(1, NULL, WNOHANG) != -1 || errno != ECHILD ||
      waitpid(-1, NULL, WEXITED) != -1 || errno != EINVAL) {
    return 3;
  }
#ifdef ZIRAN_C99_SYS_WAIT_H
  pid_t slow = start("sleep 0.3; exit 41");
  if (slow <= 0 || waitpid(slow, &word_status, WNOHANG) || word_status != 123) {
    return 4;
  }
  pid_t fast = start("kill -TERM $$");
  if (fast <= 0 || wait(&word_status) != fast || !WIFSIGNALED(word_status) ||
      WTERMSIG(word_status) != SIGTERM || waitpid(fast, NULL, 0) != -1 ||
      errno != ECHILD) {
    return 5;
  }
  if (waitpid(slow, &word_status, 0) != slow || word_status != (41 << 8) ||
      wait(NULL) != -1 || errno != ECHILD) {
    return 6;
  }
#endif
  pid_t child = -1;
  idtype_t selector = P_PID;
  int status = system("exit 37");
  if (child >= 0 || status < 0 || selector == P_ALL || selector == P_PGID ||
      !WIFEXITED(status) || WEXITSTATUS(status) != 37 || !WIFSIGNALED(SIGTERM) ||
      WTERMSIG(SIGABRT | 0x80) != SIGABRT || !WCOREDUMP(SIGABRT | 0x80) ||
      !WIFSTOPPED((SIGSTOP << 8) | 127) || !WIFCONTINUED(0xffff)) {
    return 1;
  }
  int calls = SIGTERM;
  if (!WIFSIGNALED(calls++) || calls != SIGTERM + 1) {
    return 2;
  }
  /* Compare every 16-bit word with the native headers, including reserved bits. */
  unsigned digest = 0;
  for (int word = 0; word <= 65535; word++) {
    unsigned flags = WIFEXITED(word) | (WIFSIGNALED(word) << 1) |
                     (WIFSTOPPED(word) << 2) | (WIFCONTINUED(word) << 3);
    digest = digest * 33u + flags + (WEXITSTATUS(word) << 4) + (WSTOPSIG(word) << 12) +
             (WTERMSIG(word) << 20) + (WCOREDUMP(word) << 20);
  }
  printf("wait status %u\n", digest);
  return 0;
}
