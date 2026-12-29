#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

static int drained;

static void *drain(void *arg) {
  struct pollfd p = {*(int *)arg, POLLIN, 0};
  char data[8192];
  for (;;) {
    assert(poll(&p, 1, -1) == 1);
    assert(p.revents & (POLLIN | POLLHUP));
    ssize_t n = read(p.fd, data, sizeof data);
    assert(n >= 0);
    if (!n) {
      return arg;
    }
    drained += n;
  }
}

int main(void) {
  int in[2], out[2];
  assert(!pipe2(in, O_CLOEXEC) && !pipe2(out, O_CLOEXEC));
  posix_spawn_file_actions_t a;
  assert(!posix_spawn_file_actions_init(&a));
  assert(!posix_spawn_file_actions_adddup2(&a, in[0], 0));
  assert(!posix_spawn_file_actions_adddup2(&a, out[1], 1));
  /* Bound both possible deadlocks. The reader needs the main thread to
   * send a line. The child then needs the reader to drain a full pipe. */
  char *args[] = {"timeout",
                  "4",
                  "/bin/sh",
                  "-c",
                  "read line && exec /usr/bin/head -c 1048576 /dev/zero",
                  NULL};
  char *env[] = {NULL};
  pid_t pid;
  assert(!posix_spawn(&pid, "/usr/bin/timeout", &a, NULL, args, env));
  assert(!posix_spawn_file_actions_destroy(&a));
  assert(!close(in[0]) && !close(out[1]));
  pthread_t reader;
  assert(!pthread_create(&reader, NULL, drain, &out[0]));
  assert(!sched_yield());
  int status = 91;
  assert(waitpid(pid, &status, WNOHANG) == 0 && status == 91);
  struct pollfd empty = {out[0], POLLIN, 0};
  assert(poll(&empty, 1, 0) == 0);
  assert(poll(&empty, 1, 100) == 0);
  assert(write(in[1], "x\n", 2) == 2 && !close(in[1]));
  assert(waitpid(pid, &status, 0) == pid && status == 0);
  void *result;
  assert(!pthread_join(reader, &result) && result == &out[0]);
  assert(!close(out[0]));
  assert(drained == 1048576);
  printf("drained %d bytes\n", drained);
  return 0;
}
