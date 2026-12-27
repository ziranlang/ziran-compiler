#ifndef ZIRAN_C99_UTMP_H
#define ZIRAN_C99_UTMP_H
#include <sys/time.h>
#include <__identity.h>
#include <stdint.h>

#define _PATH_UTMP "/var/run/utmp"
#define _PATH_WTMP "/var/log/wtmp"
#define _PATH_LASTLOG "/var/log/lastlog"
#define UT_NAMESIZE 32
#define UT_LINESIZE 32
#define UT_HOSTSIZE 256
#define EMPTY 0
#define RUN_LVL 1
#define BOOT_TIME 2
#define NEW_TIME 3
#define OLD_TIME 4
#define INIT_PROCESS 5
#define LOGIN_PROCESS 6
#define USER_PROCESS 7
#define DEAD_PROCESS 8
#define ACCOUNTING 9

struct lastlog {
  time_t ll_time;
  char ll_line[UT_LINESIZE], ll_host[UT_HOSTSIZE];
};

struct exit_status {
  short e_termination, e_exit;
};

struct utmp {
  short ut_type;
  pid_t ut_pid;
  char ut_line[UT_LINESIZE], ut_id[4], ut_user[UT_NAMESIZE], ut_host[UT_HOSTSIZE];
  struct exit_status ut_exit;
  long ut_session;
  struct timeval ut_tv;
  int32_t ut_addr_v6[4];
  char unused[20];
};

#define ut_time ut_tv.tv_sec
#define ut_addr ut_addr_v6[0]

/* Bionic explicitly has no utmp database. Only choosing its path sets an
 * error. Reads and writes yield NULL without touching errno or the input. */
static inline int utmpname(const char *path) {
  (void)path;
  errno = ENOTSUP;
  return -1;
}

static inline void setutent(void) {
}

static inline void endutent(void) {
}

static inline struct utmp *getutent(void) {
  return NULL;
}

static inline struct utmp *pututline(const struct utmp *record) {
  (void)record;
  return NULL;
}
#endif
