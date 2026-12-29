/* Run in a disposable process only. The final hard limit is irreversible. */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>

int main(void) {
  int sig = -1;
  if (prctl(PR_SET_PDEATHSIG, SIGTERM) || prctl(PR_GET_PDEATHSIG, &sig) || sig != SIGTERM)
    return 1;
  if (prctl(PR_SET_PDEATHSIG, 0) || prctl(PR_GET_PDEATHSIG, &sig) || sig)
    return 2;
  if (prctl(PR_SET_DUMPABLE, 2UL) != -1 || errno != EINVAL)
    return 3;
  struct rlimit64 before, actual, change = {1, 0}, prior = {17, 18};
  if (getrlimit64(RLIMIT_CORE, &before) ||
      prlimit64(0, RLIMIT_CORE, &change, &prior) != -1 || errno != EINVAL ||
      prior.rlim_cur != 17 || prior.rlim_max != 18)
    return 4;
  /* Exercise both high and low words without increasing either limit. */
  change.rlim_max = 0x123456789ULL;
  if (before.rlim_max < change.rlim_max) change.rlim_max = before.rlim_max;
  change.rlim_cur = before.rlim_cur < change.rlim_max ? before.rlim_cur : change.rlim_max;
  actual = change;
  if (prlimit64(getpid(), RLIMIT_CORE, &actual, &actual) ||
      actual.rlim_cur != before.rlim_cur || actual.rlim_max != before.rlim_max ||
      getrlimit64(RLIMIT_CORE, &actual) || actual.rlim_cur != change.rlim_cur ||
      actual.rlim_max != change.rlim_max)
    return 5;
  struct rlimit zero = {0, 0};
  if (setrlimit(RLIMIT_CORE, &zero) || getrlimit64(RLIMIT_CORE, &actual) ||
      actual.rlim_cur || actual.rlim_max)
    return 6;
  puts("limits applied");
  fflush(stdout);
  if (getchar() != 'X') return 7;
  if (prctl(PR_SET_DUMPABLE, 0UL) || prctl(PR_GET_DUMPABLE) != 0) return 8;
  return 0;
}
