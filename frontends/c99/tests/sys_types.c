#define _GNU_SOURCE
#include <sys/types.h>
#include <sys/types.h>

/* These types must be available without any of the operation headers. */
struct system_types {
  size_t capacity;
  ssize_t count;
  pid_t child;
  uid_t user;
  gid_t group;
  id_t id;
  key_t key;
  mode_t mode;
  dev_t device;
  ino_t inode;
  nlink_t links;
  off_t offset;
  blksize_t block_size;
  blkcnt_t blocks;
  fsblkcnt_t free_blocks;
  fsfilcnt_t free_files;
  time_t seconds;
  useconds_t delay;
  suseconds_t micros;
  clock_t ticks;
  clockid_t clock;
  timer_t timer;
  pthread_t thread;
  pthread_attr_t attr;
  pthread_mutex_t lock;
  pthread_cond_t ready;
};

#include <endian.h>
#include <endian.h>
#include <limits.h>
#if _POSIX_PIPE_BUF != 512 || PIPE_BUF != 4096
#error Unexpected Linux pipe atomic write limits
#endif
#if !defined(SSIZE_MAX) || SSIZE_MAX < 32767
#error SSIZE_MAX must be a positive preprocessor constant
#endif

#include <dirent.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ipc.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* A reader that probes one extra byte must still fit the signed result. */
static ssize_t probe(size_t limit) {
  return limit >= SSIZE_MAX ? -1 : (ssize_t)(limit + 1);
}

#if BYTE_ORDER != LITTLE_ENDIAN || __BYTE_ORDER != __LITTLE_ENDIAN || BIG_ENDIAN != 4321
#error Unexpected ZX byte order
#endif

static int byte_order(void) {
  uint64_t n = 0x8123456789abcdefULL;
  uint64_t big = htobe64(n++);
  return n == 0x8123456789abcdf0ULL && big == 0xefcdab8967452381ULL &&
         be64toh(big) == n - 1 && htobe32(n) == 0xf0cdab89U &&
         be32toh(0xf0cdab89U) == 0x89abcdf0U && htobe16(n) == 0xf0cd &&
         be16toh(0xf0cd) == 0xcdf0 && le16toh(htole16(n)) == 0xcdf0 &&
         le32toh(htole32(n)) == 0x89abcdf0U && le64toh(htole64(n)) == n &&
         sizeof(htobe16(n)) == 2 && sizeof(htole32(n)) == 4;
}

int main(void) {
  if (!byte_order()) return 2;
  struct stat info = {0};
  struct dirent entry = {0};
  struct system_types values = {0};
  values.offset = (off_t)1 << 33;
  values.inode = (ino_t)1 << 34;
  values.child = -1;
  values.capacity = SSIZE_MAX;
  values.count = probe(values.capacity - 1);
  info.st_size = values.offset;
  entry.d_ino = values.inode;
  if (sizeof(ssize_t) != sizeof(size_t) || SSIZE_MAX != SIZE_MAX / 2 ||
      values.count != SSIZE_MAX || probe(values.capacity) != -1 ||
      probe(values.capacity + 1) != -1 || values.child >= 0 || (ssize_t)-1 >= 0 ||
      (uid_t)-1 <= 0 || (gid_t)-1 <= 0 || info.st_size != 8589934592LL ||
      entry.d_ino != 17179869184ULL) {
    return 1;
  }
  puts("system types and signed size boundary passed");
  return 0;
}
