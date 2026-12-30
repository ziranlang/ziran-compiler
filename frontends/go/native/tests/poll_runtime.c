/* Exercise the runtime ABI used by internal/poll with real descriptors and
 * goroutines. No Go code can import the toolchain's internal/poll directly. */
#include "../runtime.h"
#include <assert.h>
#ifdef GO_ON_ZX
static void go_mark_globals(void) {
  go_mark_range((uint32_t)(uintptr_t)go_parked, sizeof go_parked);
}
#endif
static GoString go_describe(GoCode code, void *data) {
  abort();
}

static void go_fire(GoCode code, void *env, GoAny arg, uint64_t a, int64_t b) {
  abort();
}

static uint32_t key, woke;
static int pair[2];
static uint64_t reader;
static GoFunc start = {1}, waiter = {3}, writer = {4}, closer = {5}, timeout = {6};

static void go_call_plain(GoCode code, void *env) {
  if (code == 3) {
    gort_internal_poll_runtime_Semacquire(&key);
    woke++;
    return;
  }
  if (code == 4) {
    assert(write(pair[1], "a", 1) == 1);
    return;
  }
  if (code == 5) {
    gort_internal_poll_runtime_pollUnblock(reader);
    return;
  }
  if (code == 6) {
    gort_internal_poll_runtime_pollSetDeadline(reader, 1000000, 'r');
    return;
  }
  gort_internal_poll_runtime_Semrelease(&key);
  gort_internal_poll_runtime_Semacquire(&key);
  go_start(&waiter);
  go_start(&waiter);
  gort_runtime_Gosched();
  assert(!woke && !key);
  for (unsigned i = 1; i <= 2; i++) {
    gort_internal_poll_runtime_Semrelease(&key);
    gort_runtime_Gosched();
    assert(woke == i && !key);
  }
  gort_internal_poll_runtime_pollServerInit();
  int64_t error;
  gort_internal_poll_runtime_pollOpen(UINT64_MAX, &reader, &error);
  assert(!reader && error == EBADF);
  struct stat a, b;
  assert(pipe(pair) == 0);
  assert(!fstat(pair[0], &a) && !fstat(pair[1], &b));
  assert(S_ISFIFO(a.st_mode) && a.st_ino && a.st_ino == b.st_ino);
  close(pair[0]);
  close(pair[1]);
  assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair) == 0);
  assert(!fstat(pair[0], &a) && !fstat(pair[1], &b));
  assert(S_ISSOCK(a.st_mode) && a.st_ino && a.st_ino != b.st_ino);
  int alias = dup(pair[0]);
  assert(!fstat(alias, &b) && a.st_ino == b.st_ino);
  close(alias);
  gort_internal_poll_runtime_pollOpen(pair[0], &reader, &error);
  assert(reader && !error);
  assert(gort_internal_poll_runtime_pollWait(reader, 'w') == 0);
  go_start(&writer);
  assert(gort_internal_poll_runtime_pollWait(reader, 'r') == 0);
  char ch;
  assert(read(pair[0], &ch, 1) == 1 && ch == 'a');
  go_start(&timeout);
  assert(gort_internal_poll_runtime_pollWait(reader, 'r') == 2);
  assert(gort_internal_poll_runtime_pollReset(reader, 'r') == 2);
  assert(gort_internal_poll_runtime_pollReset(reader, 'w') == 0);
  gort_internal_poll_runtime_pollSetDeadline(reader, 0, 'r' + 'w');
  assert(!gort_internal_poll_runtime_pollReset(reader, 'r'));
  go_start(&closer);
  assert(gort_internal_poll_runtime_pollWait(reader, 'r') == 1);
  assert(gort_internal_poll_runtime_pollReset(reader, 'w') == 1);
  gort_internal_poll_runtime_pollClose(reader);
  close(pair[0]);
  close(pair[1]);
  assert(!go_poll_waiters && !go_poll_count);
  puts("poll readiness, deadline, close and semaphore checks passed");
}

int main(void) {
  go_schedule(&start);
  return 0;
}
