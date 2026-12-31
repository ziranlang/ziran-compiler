/* Linux worker pool shared with tools/compiler-cache.py. The requested job
 * count limits leases, while the host budget determines which slots exist. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long worker_min(unsigned long a, unsigned long b) {
  return a < b ? a : b;
}

static FILE *worker_file(const char *group, const char *name) {
  char path[PATH_MAX];
  if (snprintf(path, sizeof path, "%s/%s", group, name) >= (int)sizeof path) {
    return NULL;
  }
  return fopen(path, "r");
}

static unsigned long worker_number(const char *group, const char *name) {
  FILE *file = worker_file(group, name);
  unsigned long value = ULONG_MAX;
  if (file) {
    if (fscanf(file, "%lu", &value) != 1) {
      value = ULONG_MAX; /* unlimited */
    }
    fclose(file);
  }
  return value;
}

/* Only clean inactive file pages can be reclaimed immediately. */
static unsigned long worker_memory(const char *group) {
  unsigned long limit = worker_min(worker_number(group, "memory.max"),
                                   worker_number(group, "memory.high"));
  if (limit == ULONG_MAX) {
    return limit;
  }
  unsigned long used = worker_number(group, "memory.current");
  FILE *file = worker_file(group, "memory.stat");
  if (file) {
    char key[64];
    unsigned long value, inactive = 0, dirty = 0;
    while (fscanf(file, "%63s %lu", key, &value) == 2) {
      if (!strcmp(key, "inactive_file")) {
        inactive = value;
      } else if (!strcmp(key, "file_dirty") || !strcmp(key, "file_writeback")) {
        dirty += value;
      }
    }
    fclose(file);
    if (inactive > dirty) {
      used -= worker_min(used, inactive - dirty);
    }
  }
  return limit - worker_min(limit, used);
}

static size_t worker_capacity(void) {
  cpu_set_t affinity;
  if (sched_getaffinity(0, sizeof affinity, &affinity)) {
    return 1;
  }
  unsigned long workers = (unsigned long)CPU_COUNT(&affinity);
  const char *setting = getenv("ZIRAN_BUILD_JOBS");
  if (setting) {
    if (*setting < '1' || *setting > '9' || setting[strspn(setting, "0123456789")]) {
      zx_error("ZIRAN_BUILD_JOBS must be a positive integer");
    }
    workers = worker_min(workers, strtoul(setting, NULL, 10));
  }
  const char *flags = getenv("MAKEFLAGS");
  while (flags && *flags) {
    flags += strspn(flags, " \t");
    size_t n = strcspn(flags, " \t");
    size_t prefix = !strncmp(flags, "-j", 2)        ? 2
                    : !strncmp(flags, "--jobs=", 7) ? 7
                                                    : 0;
    if (prefix && n > prefix && flags[prefix] != '0' &&
        strspn(flags + prefix, "0123456789") == n - prefix) {
      workers = worker_min(workers, strtoul(flags + prefix, NULL, 10));
    }
    flags += n;
  }
  if (workers <= 1) {
    return 1;
  }
  char line[PATH_MAX];
  unsigned long available = 0;
  FILE *file = fopen("/proc/meminfo", "r");
  if (file) {
    while (fgets(line, sizeof line, file)) {
      if (sscanf(line, "MemAvailable: %lu", &available) == 1) {
        available *= 1024;
        break;
      }
    }
    fclose(file);
  }
  file = fopen("/proc/self/cgroup", "r");
  if (!file) {
    return 1;
  }
  while (fgets(line, sizeof line, file)) {
    if (strncmp(line, "0::/", 4)) {
      continue;
    }
    char group[PATH_MAX] = "/sys/fs/cgroup";
    size_t root = strlen(group);
    line[strcspn(line, "\n")] = 0;
    if (strlen(line + 3) >= sizeof group - root) {
      workers = 1;
      break;
    }
    strcat(group, line + 3);
    while (strlen(group) > root) {
      FILE *cpu = worker_file(group, "cpu.max");
      if (cpu) {
        unsigned long quota, period;
        if (fscanf(cpu, "%lu %lu", &quota, &period) == 2 && period) {
          workers = worker_min(workers, quota / period);
        }
        fclose(cpu);
      }
      available = worker_min(available, worker_memory(group));
      *strrchr(group, '/') = 0;
    }
    break;
  }
  fclose(file);
  /* Two GiB of headroom, then one GiB per worker. */
  unsigned long gib = available >> 30;
  workers = worker_min(workers, gib > 2 ? gib - 2 : 1);
  return workers ? workers : 1;
}

/* Never wait for another build. The kernel releases the leases on exit. */
static size_t lease_workers(const char *path, int *leases, size_t jobs,
                            size_t capacity) {
  if (mkdir(path, 0700) && errno != EEXIST) {
    zx_error("cannot create %s", path);
  }
  int dir = open(path, O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  struct stat st;
  if (dir < 0 || fstat(dir, &st) || st.st_uid != geteuid() || (st.st_mode & 077)) {
    zx_error("unsafe worker directory %s", path);
  }
  size_t n = 0;
  for (size_t i = 0; i < capacity && n < jobs; i++) {
    char name[32];
    snprintf(name, sizeof name, "%zu", i);
    int fd = openat(dir, name, O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
      zx_error("cannot open worker slot %s/%s", path, name);
    }
    if (!flock(fd, LOCK_EX | LOCK_NB)) {
      leases[n++] = fd;
    } else {
      if (errno != EWOULDBLOCK) {
        zx_error("cannot lock worker slot %s/%s", path, name);
      }
      close(fd);
    }
  }
  close(dir);
  return n;
}
