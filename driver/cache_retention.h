#ifndef ZIRAN_CACHE_RETENTION_H
#define ZIRAN_CACHE_RETENTION_H
/* Shared native policy for the compiler and its bootstrap helper. */
#ifndef _WIN32
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#ifndef CACHE_HIGH
#define CACHE_HIGH (UINT64_C(8) << 30)
#define CACHE_LOW (UINT64_C(6) << 30)
#endif
#ifndef CACHE_GRACE
#define CACHE_GRACE 7200
#endif
#define CACHE_NOATIME 1024 /* ST_NOATIME */
#ifndef CACHE_COMPILER_NAME
#define CACHE_COMPILER_NAME "ziran-compile"
#endif
#ifndef CACHE_BOOTSTRAP_NAME
#define CACHE_BOOTSTRAP_NAME "compiler-cache.py"
#endif
#ifndef CACHE_TRANSLATOR_NAME
#define CACHE_TRANSLATOR_NAME "zx2c"
#endif
static int cache_lease = -1, cache_root = -1;
static uint64_t cache_reserve = UINT64_C(10) << 30;
static const char *cache_status = "cache unavailable";
static uint64_t cache_before, cache_after;
static int cache_force;

static int cache_pressure(void) {
  struct statvfs fs;
  return !fstatvfs(cache_root, &fs) &&
         (uint64_t)fs.f_bavail * fs.f_frsize < cache_reserve;
}

static int cache_owned(const struct stat *s) {
  return s->st_uid == getuid() && !(s->st_mode & 0022);
}

static int cache_directory_at(int fd, const char *name) {
  int child = openat(fd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  struct stat st;
  if (child >= 0 && (fstat(child, &st) || !cache_owned(&st))) {
    close(child);
    return -1;
  }
  return child;
}

static DIR *cache_directory_stream(int fd) {
  int copy = openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  DIR *dir = copy >= 0 ? fdopendir(copy) : NULL;
  if (!dir && copy >= 0) {
    close(copy);
  }
  return dir;
}

static int cache_hash(const char *name) {
  if (strlen(name) != 64) {
    return 0;
  }
  return strspn(name, "0123456789abcdef") == 64;
}

static int cache_entry_name(const char *name, int kind) {
  if (!kind) {
    return 1;
  }
  if (kind == 1) {
    return cache_hash(name);
  }
  if (kind == 3 && !strncmp(name, "aot-", 4)) {
    name += 4;
  }
  size_t n = strlen(name);
  if (n < 64 || strspn(name, "0123456789abcdef") != 64) {
    return 0;
  }
  const char *suffix = name + 64;
  return kind == 2   ? (!strcmp(suffix, ".meta") || !strcmp(suffix, ".cmeta") ||
                      !strcmp(suffix, ".exe") || !strcmp(suffix, ".zfc") ||
                      !strcmp(suffix, ".zcc"))
         : kind == 4 ? !strcmp(suffix, ".zo")
                     : (!strcmp(suffix, ".so") || !strcmp(suffix, ".so.sha256") ||
                        !strcmp(suffix, ".so.seen") || !strcmp(suffix, ".code") ||
                        !strcmp(suffix, ".lock"));
}

/* One scanner, independent of the inherited reader/deletion lease. Automatic
 * callers checkpoint a bounded DFS slice; explicit maintenance drains the same
 * cursor. No worker survives the invoking process. Directory cookies are only
 * reused for the same inode, and every reopened path is checked again. */
#ifndef CACHE_SCAN_ENTRIES
#define CACHE_SCAN_ENTRIES 256
#endif
#ifndef CACHE_SCAN_NS
#define CACHE_SCAN_NS UINT64_C(25000000)
#endif
/* Counting may take many slices, one for each command. Commands that follow each other
 * within a second share one. Removing files does not wait. */
#ifndef CACHE_SCAN_PAUSE
#define CACHE_SCAN_PAUSE 1
#endif
#define CACHE_SCAN_LEVELS 21
static const char *cache_flat[] = {"artifacts", "frontend", "native", "objects",
                                   "projects"};
static const char *cache_project[] = {"compiler", "zx2c", "build", "web-artifacts"};

typedef struct {
  char name[256];
  uint64_t device, inode;
  time_t mtime;
  long mtime_ns;
  long position;
  int kind, depth, prune;
} CacheFrame;

typedef struct {
  uint64_t version, checksum, bytes, before;
  time_t cutoff;
  int count, deleting;
  CacheFrame frames[CACHE_SCAN_LEVELS];
} CacheScan;

static long cache_mtime_ns(const struct stat *st) {
#ifdef __APPLE__
  return st->st_mtimespec.tv_nsec;
#else
  return st->st_mtim.tv_nsec;
#endif
}

static int cache_frame_time(const CacheFrame *frame, const struct stat *st) {
  return frame->mtime == st->st_mtime && frame->mtime_ns == cache_mtime_ns(st);
}

static int cache_file(const char *name, int flags) {
  int fd = openat(cache_root, name, flags | O_NOFOLLOW | O_CLOEXEC, 0600);
  struct stat st;
  if (fd >= 0 && (fstat(fd, &st) || !cache_owned(&st) || !S_ISREG(st.st_mode) ||
                  st.st_nlink != 1)) {
    close(fd);
    return -1;
  }
  return fd;
}

static uint64_t cache_checksum(CacheScan *scan) {
  uint64_t sum = UINT64_C(14695981039346656037);
  scan->checksum = 0;
  const unsigned char *bytes = (const unsigned char *)scan;
  for (size_t i = 0; i < sizeof *scan; ++i) {
    sum = (sum ^ bytes[i]) * UINT64_C(1099511628211);
  }
  return sum;
}

static void cache_scan_reset(CacheScan *scan, int deleting, uint64_t bytes,
                             time_t cutoff) {
  memset(scan, 0, sizeof *scan);
  scan->version = 1;
  scan->count = 1;
  scan->deleting = deleting;
  scan->bytes = scan->before = bytes;
  scan->cutoff = cutoff;
  scan->frames[0].kind = 7; /* virtual cache root */
  struct stat st;
  if (!fstat(cache_root, &st)) {
    scan->frames[0].device = st.st_dev;
    scan->frames[0].inode = st.st_ino;
  }
}

static int cache_scan_save(CacheScan *scan) {
  struct stat destination;
  if (!fstatat(cache_root, ".retention-state", &destination, AT_SYMLINK_NOFOLLOW)) {
    if (!cache_owned(&destination) || !S_ISREG(destination.st_mode) ||
        destination.st_nlink != 1) {
      return 0;
    }
  } else if (errno != ENOENT) {
    return 0;
  }
  int fd = cache_file(".retention-next", O_CREAT | O_RDWR);
  if (fd < 0) {
    return 0;
  }
  scan->checksum = cache_checksum(scan);
  int ok = !ftruncate(fd, 0) && write(fd, scan, sizeof *scan) == (ssize_t)sizeof *scan;
  close(fd);
  return ok && !renameat(cache_root, ".retention-next", cache_root, ".retention-state");
}

static void cache_scan_clear(void) {
  int fd = cache_file(".retention-state", O_RDONLY);
  struct stat opened, named;
  if (fd >= 0) {
    if (!fstat(fd, &opened) &&
        !fstatat(cache_root, ".retention-state", &named, AT_SYMLINK_NOFOLLOW) &&
        opened.st_dev == named.st_dev && opened.st_ino == named.st_ino) {
      unlinkat(cache_root, ".retention-state", 0);
    }
    close(fd);
  }
}

static int cache_scan_load(CacheScan *scan) {
  int fd = cache_file(".retention-state", O_RDONLY);
  if (fd < 0) {
    return 0;
  }
  struct stat st;
  int ok = !fstat(fd, &st) && st.st_size == sizeof *scan &&
           read(fd, scan, sizeof *scan) == (ssize_t)sizeof *scan;
  close(fd);
  uint64_t expected = scan->checksum;
  return ok && scan->version == 1 && scan->count > 0 &&
         scan->count <= CACHE_SCAN_LEVELS &&
         (scan->deleting == 0 || scan->deleting == 1) &&
         scan->cutoff <= time(NULL) - 3600 && expected == cache_checksum(scan);
}

static int cache_child_kind(const CacheFrame *parent, const char *name) {
  if (!*name || name[0] == '.' || strchr(name, '/')) {
    return -1;
  }
  if (parent->kind == 7) {
    for (size_t i = 0; i < sizeof cache_flat / sizeof *cache_flat; ++i) {
      if (!strcmp(name, cache_flat[i])) {
        return (int)i + 1;
      }
    }
    return -1;
  }
  if (parent->kind == 6) {
    for (size_t i = 0; i < sizeof cache_project / sizeof *cache_project; ++i) {
      if (!strcmp(name, cache_project[i])) {
        return 0;
      }
    }
    return -1;
  }
  if (parent->kind == 5) {
    return cache_hash(name) ? 6 : -1;
  }
  return parent->depth < 16 && cache_entry_name(name, parent->kind) ? 0 : -1;
}

static uint64_t cache_clock(void) {
  struct timespec ts;
  return !clock_gettime(CLOCK_MONOTONIC, &ts)
             ? (uint64_t)ts.tv_sec * UINT64_C(1000000000) + ts.tv_nsec
             : 0;
}

/* Older binaries do not carry our lease. Defer while any same-owner compiler
 * or build helper lacks its descriptor. Do not stop or signal those jobs. */
static int cache_same_root(const char *pid) {
  char path[4096], environment[65536];
  snprintf(path, sizeof path, "/proc/%s/environ", pid);
  FILE *file = fopen(path, "rb");
  if (!file) {
    return errno != ENOENT;
  }
  size_t length = fread(environment, 1, sizeof environment - 1, file);
  fclose(file);
  environment[length] = 0;
  const char *home = NULL, *xdg = NULL;
  for (size_t i = 0; i < length;) {
    const char *value = environment + i;
    size_t n = strlen(value);
    if (i + n >= length) {
      break;
    }
    if (!strncmp(value, "HOME=", 5)) {
      home = value + 5;
    }
    if (!strncmp(value, "XDG_CACHE_HOME=", 15)) {
      xdg = value + 15;
    }
    i += n + 1;
  }
  if (xdg && xdg[0] == '/') {
    snprintf(path, sizeof path, "%s/ziran", xdg);
  } else if (home && home[0] == '/') {
    snprintf(path, sizeof path, "%s/.cache/ziran", home);
  } else {
    return 1;
  }
  struct stat theirs, ours;
  if (stat(path, &theirs)) {
    return errno != ENOENT;
  }
  return fstat(cache_root, &ours) ||
         (theirs.st_dev == ours.st_dev && theirs.st_ino == ours.st_ino);
}

static int cache_legacy_jobs(const struct stat *lock) {
#ifdef __linux__
  DIR *proc = opendir("/proc");
  if (!proc) {
    return 1;
  }
  struct dirent *entry;
  int busy = 0;
  while (!busy && (entry = readdir(proc))) {
    if (entry->d_name[0] < '0' || entry->d_name[0] > '9' ||
        (pid_t)strtol(entry->d_name, NULL, 10) == getpid()) {
      continue;
    }
    char path[512], cmd[65536];
    snprintf(path, sizeof path, "/proc/%s/cmdline", entry->d_name);
    struct stat st;
    if (stat(path, &st)) {
      continue;
    }
    if (st.st_uid != getuid()) {
      /* Linux changes proc-file ownership for non-dumpable processes. Their
       * real UID remains in status; do not mistake our legacy jobs for root. */
      char status_path[512], line[512];
      snprintf(status_path, sizeof status_path, "/proc/%s/status", entry->d_name);
      FILE *status = fopen(status_path, "r");
      unsigned long uid = (unsigned long)-1;
      if (status) {
        while (fgets(line, sizeof line, status)) {
          if (sscanf(line, "Uid: %lu", &uid) == 1) {
            break;
          }
        }
        fclose(status);
      }
      if (uid != getuid()) {
        continue;
      }
    }
    FILE *file = fopen(path, "rb");
    if (!file) {
      continue;
    }
    size_t n = fread(cmd, 1, sizeof cmd - 1, file);
    fclose(file);
    cmd[n] = 0;
    const char *exe = strrchr(cmd, '/');
    exe = exe ? exe + 1 : cmd;
    int compiler =
        !strcmp(exe, CACHE_COMPILER_NAME) || !strcmp(exe, CACHE_TRANSLATOR_NAME);
    size_t first = strlen(cmd) + 1;
    if (!compiler && first < n && strstr(exe, "python")) {
      const char *script = strrchr(cmd + first, '/');
      script = script ? script + 1 : cmd + first;
      compiler = !strcmp(script, CACHE_BOOTSTRAP_NAME);
    }
    if (!compiler || !cache_same_root(entry->d_name)) {
      continue;
    }
    snprintf(path, sizeof path, "/proc/%s/fd", entry->d_name);
    DIR *fds = opendir(path);
    int leased = 0;
    if (fds) {
      struct dirent *fd;
      while ((fd = readdir(fds))) {
        if (!fstatat(dirfd(fds), fd->d_name, &st, 0) && st.st_dev == lock->st_dev &&
            st.st_ino == lock->st_ino) {
          leased = 1;
          break;
        }
      }
      closedir(fds);
    }
    busy = !leased;
  }
  closedir(proc);
  return busy;
#else
  (void)lock;
  return 1;
#endif
}

/* Take the exclusive lease, or return -1 while any job may use the cache. */
static int cache_exclusive(void) {
  /* One legacy job is enough for this pass; don't inspect /proc per entry. */
  static int legacy;
  int fd = legacy ? -1 : cache_file(".retention.lock", O_RDWR);
  if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB)) {
    if (fd >= 0) {
      close(fd);
    }
    cache_status = legacy ? "deferred: legacy compiler or unknown process cache"
                          : "deferred: active cache lease";
    return -1;
  }
  struct stat lock;
  if (fstat(fd, &lock) || cache_legacy_jobs(&lock)) {
    legacy = 1;
    cache_status = "deferred: legacy compiler or unknown process cache";
    close(fd);
    return -1;
  }
  return fd;
}

/* Some job nearly always holds the shared lease: builds overlap and a running
 * application inherits it for days. Two kinds of entries don't need it gone.
 * LLVM reads its link cache expecting other processes to prune it. Native
 * objects have a lock of their own, and every build reads an object completely
 * under that lock before it uses it. Linux records that read: the first one
 * after an inode change always moves the access time past the change time, also
 * with relatime. An access time that is still older proves that nobody read the
 * object since. Otherwise renew the change time, so that a later scan can tell.
 * CACHE_GRACE covers the time between that read and the end of the link.
 * Returns whether to remove the entry; *lock then keeps readers out. */
static int cache_unused(int parent, const char *name, const CacheFrame *frame,
                        int *lock) {
  *lock = -1;
#ifdef __linux__
  if (!strncmp(frame->name, "thinlto-", 8)) {
    return !strncmp(name, "llvmcache-", 10);
  }
  size_t key = strspn(name, "0123456789abcdef");
  const char *suffix = name + key;
  if (key != 64 ||
      (strcmp(suffix, ".o") && strcmp(suffix, ".bc") && strcmp(suffix, ".sha256"))) {
    return 0;
  }
  char path[80];
  snprintf(path, sizeof path, "%.64s.lock", name);
  int fd = openat(parent, path, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) {
    snprintf(path, sizeof path, "%s.lock", name); /* Android */
    fd = openat(parent, path, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
  }
  struct stat st;
  struct statvfs fs;
  if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) || fstatvfs(parent, &fs) ||
      (fs.f_flag & CACHE_NOATIME) || fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW)) {
    if (fd >= 0) {
      close(fd);
    }
    return 0;
  }
  int read_since = st.st_atim.tv_sec > st.st_ctim.tv_sec ||
                   (st.st_atim.tv_sec == st.st_ctim.tv_sec &&
                    st.st_atim.tv_nsec > st.st_ctim.tv_nsec);
  if (read_since) {
    struct timespec same[2] = {st.st_atim, {0, UTIME_OMIT}};
    utimensat(parent, name, same, AT_SYMLINK_NOFOLLOW);
  }
  if (read_since || time(NULL) - st.st_ctime < CACHE_GRACE) {
    close(fd);
    return 0;
  }
  *lock = fd;
  return 1;
#else
  (void)parent;
  (void)name;
  (void)frame;
  return 0;
#endif
}

/* Enumeration and candidate discovery never hold a lock. Check the entry again
 * under its own lock or the exclusive lease immediately before unlinking. An
 * entry that is in use stays and never keeps the scan from the next one. */
static void cache_remove_checked(int parent, const char *name, const struct stat *seen,
                                 CacheScan *scan, int directory,
                                 CacheFrame *parent_frame) {
  struct stat st;
  if (!fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW) && cache_owned(&st) &&
      st.st_dev == seen->st_dev && st.st_ino == seen->st_ino &&
      (directory ? S_ISDIR(st.st_mode) && st.st_mtime == seen->st_mtime &&
                       cache_mtime_ns(&st) == cache_mtime_ns(seen)
                 : S_ISREG(st.st_mode) && st.st_nlink == 1 &&
                       st.st_mtime < scan->cutoff && st.st_atime < scan->cutoff) &&
      (scan->bytes > CACHE_LOW || cache_pressure())) {
    struct stat before;
    if (fstat(parent, &before) || !cache_frame_time(parent_frame, &before)) {
      parent_frame->prune = 0;
    }
    if (!unlinkat(parent, name, directory ? AT_REMOVEDIR : 0)) {
      if (!directory) {
        uint64_t bytes = (uint64_t)st.st_blocks * 512;
        scan->bytes = bytes > scan->bytes ? 0 : scan->bytes - bytes;
      }
      /* Only our removals may advance the pruning snapshot. A writer's
       * change observed before deletion permanently protects this frame. */
      if (!fstat(parent, &before)) {
        parent_frame->mtime = before.st_mtime;
        parent_frame->mtime_ns = cache_mtime_ns(&before);
      } else {
        parent_frame->prune = 0;
      }
    }
  }
}

/* Only files requiring the shared cache's exclusive lease wait in this batch.
 * Keep the directory open, and never enumerate it while holding that lease.
 * One legacy-reader check then covers a bounded group of revalidated unlinks. */
typedef struct {
  int parent;
  CacheFrame *frame;
  size_t count;

  struct {
    char name[256];
    struct stat seen;
  } files[16];
} CacheBatch;

static void cache_flush(CacheBatch *batch, CacheScan *scan) {
  if (!batch->count) {
    return;
  }
  int fd = scan->bytes > CACHE_LOW || cache_pressure() ? cache_exclusive() : -1;
  if (fd >= 0) {
    for (size_t i = 0; i < batch->count; ++i) {
      cache_remove_checked(batch->parent, batch->files[i].name, &batch->files[i].seen,
                           scan, 0, batch->frame);
    }
    close(fd);
  }
  batch->count = 0;
}

static void cache_candidate(CacheBatch *batch, int parent, const char *name,
                            const struct stat *seen, CacheScan *scan,
                            CacheFrame *frame) {
  int fd;
  if (cache_unused(parent, name, frame, &fd)) {
    cache_remove_checked(parent, name, seen, scan, 0, frame);
    if (fd >= 0) {
      close(fd);
    }
    return;
  }
  size_t length = strlen(name);
  if (length >= sizeof batch->files[0].name) {
    fd = cache_exclusive();
    if (fd >= 0) {
      cache_remove_checked(parent, name, seen, scan, 0, frame);
      close(fd);
    }
    return;
  }
  batch->parent = parent;
  batch->frame = frame;
  memcpy(batch->files[batch->count].name, name, length + 1);
  batch->files[batch->count++].seen = *seen;
  if (batch->count == sizeof batch->files / sizeof *batch->files) {
    cache_flush(batch, scan);
  }
}

/* Reopen the bounded DFS stack. A changed/replaced directory restarts counting,
 * never resumes deletion through a new inode or an unchecked path. */
static int cache_scan_open(CacheScan *scan, int *fds, DIR **dirs) {
  for (int i = 0; i < scan->count; ++i) {
    CacheFrame *frame = &scan->frames[i];
    if (frame->position < 0 || frame->kind < 0 || frame->kind > 7 ||
        (frame->kind == 7 && frame->position > 5) ||
        (frame->kind == 6 && frame->position > 4) ||
        !memchr(frame->name, 0, sizeof frame->name) ||
        (!i && (frame->kind != 7 || frame->depth)) ||
        (i &&
         (frame->kind != cache_child_kind(&scan->frames[i - 1], frame->name) ||
          frame->depth !=
              (scan->frames[i - 1].kind <= 4 ? scan->frames[i - 1].depth + 1 : 0)))) {
      return 0;
    }
    fds[i] = i ? cache_directory_at(fds[i - 1], frame->name) : dup(cache_root);
    struct stat st;
    if (fds[i] < 0 || fstat(fds[i], &st) || st.st_dev != frame->device ||
        st.st_ino != frame->inode) {
      return 0;
    }
    if (frame->kind <= 5) {
      dirs[i] = cache_directory_stream(fds[i]);
      if (!dirs[i]) {
        return 0;
      }
      seekdir(dirs[i], frame->position);
    }
  }
  return 1;
}

/* A killed runner can leave .<digest>.code.<pid> even below the size limit.
 * Live writers share the directory lock. Also spare older, unlocked runners. */
static void cache_clean_stage(int parent, const char *name) {
  if (strspn(name + 1, "0123456789abcdef") != 64 || strncmp(name + 65, ".code.", 6)) {
    return;
  }
  const char *digits = name + 71;
  if (*digits < '1' || *digits > '9' || digits[strspn(digits, "0123456789")]) {
    return;
  }
  long pid = strtol(digits, NULL, 10);
  if (pid > INT32_MAX || flock(parent, LOCK_EX | LOCK_NB)) {
    return;
  }
  struct stat st;
  if (!fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW) && cache_owned(&st) &&
      S_ISREG(st.st_mode) && st.st_nlink == 1 && kill((pid_t)pid, 0) &&
      errno == ESRCH) {
    unlinkat(parent, name, 0);
  }
  flock(parent, LOCK_UN);
}

/* One entry or stack transition. 1 means complete, -1 means that a directory
 * could not be read; a partial count never advances the stamp. */
static int cache_scan_step(CacheScan *scan, int *fds, DIR **dirs, CacheBatch *batch) {
  int index = scan->count - 1;
  CacheFrame *frame = &scan->frames[index];
  if (scan->deleting && scan->bytes <= CACHE_LOW && !cache_pressure()) {
    return 1;
  }
  const char *name = NULL;
  if (frame->kind >= 6) {
    size_t limit = frame->kind == 7 ? sizeof cache_flat / sizeof *cache_flat
                                    : sizeof cache_project / sizeof *cache_project;
    if ((uint64_t)frame->position < limit) {
      name = frame->kind == 7 ? cache_flat[frame->position]
                              : cache_project[frame->position];
      ++frame->position;
    }
  } else {
    errno = 0;
    struct dirent *entry = readdir(dirs[index]);
    if (!entry && errno) {
      cache_status = "deferred: directory read failed";
      return -1;
    }
    if (entry) {
      name = entry->d_name;
      frame->position = telldir(dirs[index]);
    }
  }
  if (!name) {
    cache_flush(batch, scan);
    if (!index) {
      return 1;
    }
    if (scan->deleting && scan->frames[index - 1].kind <= 4) {
      struct stat st;
      if (frame->prune && !fstat(fds[index], &st) && cache_frame_time(frame, &st)) {
        int lease = cache_exclusive();
        if (lease >= 0) {
          cache_remove_checked(fds[index - 1], frame->name, &st, scan, 1,
                               &scan->frames[index - 1]);
          close(lease);
        }
      }
    }
    if (dirs[index]) {
      closedir(dirs[index]);
      dirs[index] = NULL;
    }
    close(fds[index]);
    fds[index] = -1;
    --scan->count;
    return 0;
  }
  if (name[0] == '.') {
    if (frame->kind == 3 && !scan->deleting) {
      cache_clean_stage(fds[index], name);
    }
    return 0;
  }
  if (frame->kind <= 4 && !cache_entry_name(name, frame->kind)) {
    return 0;
  }
  struct stat st;
  if (fstatat(fds[index], name, &st, AT_SYMLINK_NOFOLLOW) || !cache_owned(&st)) {
    return 0;
  }
  int kind = cache_child_kind(frame, name);
  if (S_ISDIR(st.st_mode) && kind >= 0 && scan->count < CACHE_SCAN_LEVELS) {
    int fd = cache_directory_at(fds[index], name);
    if (fd >= 0) {
      struct stat opened;
      if (fstat(fd, &opened) || opened.st_dev != st.st_dev ||
          opened.st_ino != st.st_ino) {
        close(fd);
        return 0;
      }
      CacheFrame *child = &scan->frames[scan->count];
      memset(child, 0, sizeof *child);
      snprintf(child->name, sizeof child->name, "%s", name);
      child->device = st.st_dev;
      child->inode = st.st_ino;
      child->mtime = st.st_mtime;
      child->mtime_ns = cache_mtime_ns(&st);
      child->prune = st.st_mtime < scan->cutoff;
      child->kind = kind;
      child->depth = frame->kind <= 4 ? frame->depth + 1 : 0;
      DIR *dir = kind <= 5 ? cache_directory_stream(fd) : NULL;
      if (kind <= 5 && !dir) {
        close(fd);
        return 0;
      }
      cache_flush(batch, scan);
      fds[scan->count] = fd;
      dirs[scan->count++] = dir;
    }
  } else if (frame->kind <= 4 && frame->kind != 1 && S_ISREG(st.st_mode) &&
             st.st_nlink == 1) {
    if (!scan->deleting) {
      scan->bytes += (uint64_t)st.st_blocks * 512;
    } else {
      size_t n = strlen(name);
      int lock = !strcmp(name, "lock") || (n >= 5 && !strcmp(name + n - 5, ".lock"));
      if (!lock && st.st_mtime < scan->cutoff && st.st_atime < scan->cutoff) {
        cache_candidate(batch, fds[index], name, &st, scan, frame);
      }
    }
  }
  return 0;
}

static void cache_scan_close(int *fds, DIR **dirs) {
  for (int i = CACHE_SCAN_LEVELS - 1; i >= 0; --i) {
    if (dirs[i]) {
      closedir(dirs[i]);
      dirs[i] = NULL;
    }
    if (fds[i] >= 0) {
      close(fds[i]);
      fds[i] = -1;
    }
  }
}

static void cache_maintain(void) {
  if (cache_root < 0) {
    return;
  }
  int scanner = cache_file(".retention-scanner.lock", O_CREAT | O_RDWR);
  if (scanner < 0) {
    return;
  }
  if (flock(scanner, LOCK_EX | LOCK_NB)) {
    cache_status = "deferred: active scanner";
    close(scanner);
    return;
  }
  CacheScan scan = {0};
  int pending = cache_scan_load(&scan);
  struct stat st;
  time_t now = time(NULL);
  if (!pending && !cache_force &&
      !fstatat(cache_root, ".retention-scan", &st, AT_SYMLINK_NOFOLLOW) &&
      now - st.st_mtime < 300 && !cache_pressure()) {
    cache_status = "scan interval";
    close(scanner);
    return;
  }
  if (pending && !scan.deleting && !cache_force &&
      !fstatat(cache_root, ".retention-state", &st, AT_SYMLINK_NOFOLLOW) &&
      st.st_mtime <= now && now - st.st_mtime < CACHE_SCAN_PAUSE && !cache_pressure()) {
    cache_status = "scan pause";
    close(scanner);
    return;
  }
  if (!pending) {
    cache_scan_reset(&scan, 0, 0, now - 3600);
  }
  int fds[CACHE_SCAN_LEVELS];
  DIR *dirs[CACHE_SCAN_LEVELS] = {0};
  for (int i = 0; i < CACHE_SCAN_LEVELS; ++i) {
    fds[i] = -1;
  }
  if (!cache_scan_open(&scan, fds, dirs)) {
    cache_scan_close(fds, dirs);
    cache_scan_reset(&scan, 0, 0, now - 3600);
    if (!cache_scan_open(&scan, fds, dirs)) {
      cache_scan_close(fds, dirs);
      close(scanner);
      return;
    }
  }
  uint64_t start = cache_clock();
  CacheBatch batch = {.count = 0};
  unsigned entries = 0;
  int done = 0, deferred = 0;
  cache_status = "incremental scan pending";
  while (cache_force ||
         (entries < CACHE_SCAN_ENTRIES && cache_clock() - start < CACHE_SCAN_NS)) {
    ++entries;
    int result = cache_scan_step(&scan, fds, dirs, &batch);
    if (result < 0) {
      deferred = 1;
      break;
    }
    if (!result) {
      continue;
    }
    if (!scan.deleting && (scan.bytes > CACHE_HIGH || cache_pressure())) {
      cache_scan_close(fds, dirs);
      cache_scan_reset(&scan, 1, scan.bytes, scan.cutoff);
      if (!cache_scan_open(&scan, fds, dirs)) {
        break;
      }
      continue;
    }
    done = 1;
    break;
  }
  cache_flush(&batch, &scan);
  cache_scan_close(fds, dirs);
  cache_before = scan.before;
  cache_after = scan.bytes;
  if (!scan.deleting) {
    cache_before = scan.bytes;
  }
  int exclusive = -1;
  if (done && scan.deleting && (scan.bytes > CACHE_LOW || cache_pressure()) &&
      (exclusive = cache_exclusive()) < 0) {
    /* Active jobs protected the rest. Count again without the usual interval. */
    cache_scan_clear();
  } else if (done) {
    if (exclusive >= 0) {
      close(exclusive);
    }
    int stamp = cache_file(".retention-scan", O_CREAT | O_WRONLY);
    if (stamp >= 0) {
      if (!futimens(stamp, NULL)) {
        cache_scan_clear();
      }
      close(stamp);
    }
    cache_status = scan.deleting && scan.bytes < scan.before
                       ? "trimmed"
                       : "scanned: protected or within budget";
  } else if (!cache_scan_save(&scan)) {
    cache_status = "cannot checkpoint retention scan";
  } else if (!deferred) {
    cache_status = "incremental scan pending";
  }
  close(scanner);
}

static void cache_finish(void) {
  if (cache_lease >= 0) {
    close(cache_lease);
    cache_lease = -1;
  }
  cache_maintain();
  if (cache_root >= 0) {
    close(cache_root);
    cache_root = -1;
  }
}

static void cache_begin(void) {
  const char *reserve = getenv("ZIRAN_CACHE_RESERVE_GIB");
  if (reserve && *reserve) {
    char *end;
    unsigned long long value = strtoull(reserve, &end, 10);
    if (*end || value > 1048576) {
      fputs("ziran: invalid ZIRAN_CACHE_RESERVE_GIB\n", stderr);
      exit(1);
    }
    cache_reserve = (uint64_t)value << 30;
  }
  const char *home = getenv("XDG_CACHE_HOME");
  char path[4096];
  if (!home || home[0] != '/') {
    home = getenv("HOME");
    if (!home || home[0] != '/' ||
        snprintf(path, sizeof path, "%s/.cache", home) >= (int)sizeof path) {
      return;
    }
    home = path;
  }
  mkdir(home, 0700);
  int base = open(home, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (base < 0) {
    fputs("ziran: cannot open compiler cache home\n", stderr);
    exit(1);
  }
  mkdirat(base, "ziran", 0700);
  cache_root = cache_directory_at(base, "ziran");
  close(base);
  if (cache_root < 0) {
    fputs("ziran: compiler cache directory has invalid ownership or permissions\n",
          stderr);
    exit(1);
  }
  cache_lease =
      openat(cache_root, ".retention.lock", O_CREAT | O_RDWR | O_NOFOLLOW, 0600);
  struct stat st;
  if (cache_lease < 0 || fstat(cache_lease, &st) || !cache_owned(&st) ||
      !S_ISREG(st.st_mode) || st.st_nlink != 1) {
    fputs("ziran: cannot acquire compiler cache lease\n", stderr);
    exit(1);
  }
  /* Maintenance before taking our lease also covers paths that exec a runner. */
  cache_maintain();
  if (flock(cache_lease, LOCK_SH)) {
    fputs("ziran: cannot acquire compiler cache lease\n", stderr);
    exit(1);
  }
  /* Inherited across exec, including the native runner. */
  atexit(cache_finish);
}
#else
static void cache_begin(void) {
}
#endif
#endif
