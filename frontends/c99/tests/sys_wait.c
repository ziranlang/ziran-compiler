#define _GNU_SOURCE
#include <sys/wait.h>
#include <sys/wait.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

#if WNOHANG != 1 || WUNTRACED != 2 || WSTOPPED != WUNTRACED || WEXITED != 4 ||         \
    WCONTINUED != 8 || WNOWAIT != 0x01000000
#error Unexpected wait options
#endif

int main(void) {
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
