#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define CHECK(x)                                                                       \
  do {                                                                                 \
    if (!(x)) {                                                                        \
      printf("failed line %d errno %d\n", __LINE__, errno);                            \
      return 1;                                                                        \
    }                                                                                  \
  } while (0)
#define FAILS(call, error)                                                             \
  do {                                                                                 \
    errno = 0;                                                                         \
    CHECK((call) == -1 && errno == (error));                                           \
  } while (0)

static long fetch(int fd, unsigned char *buf, size_t size) {
  return syscall(SYS_getdents64, fd, buf, size);
}

int main(void) {
  unsigned char all[4096], scratch[4097];
  unsigned char *one = scratch + 1;
  char longest[256];
  memset(longest, 'z', 255);
  longest[255] = 0;
  const char *names[] = {".",    "..",    "123",  "alias", "subdirectory",
                         "link", "queue", longest};
  int types[] = {DT_DIR, DT_DIR, DT_REG, DT_REG, DT_DIR, DT_LNK, DT_FIFO, DT_REG};
  CHECK(!mkdir("records", 0700));
  int dir = open("records", O_RDONLY | O_DIRECTORY);
  CHECK(dir >= 0);
  int file = openat(dir, "123", O_CREAT | O_RDWR, 0600);
  CHECK(file >= 0 && !linkat(dir, "123", dir, "alias", 0));
  CHECK(!mkdirat(dir, "subdirectory", 0700));
  CHECK(!mkdirat(dir, "subdirectory/nested", 0700));
  CHECK(!symlinkat("123", dir, "link") && !mkfifoat(dir, "queue", 0600));
  int large = openat(dir, longest, O_CREAT | O_RDWR, 0600);
  CHECK(large >= 0 && !close(large));
  int path = open("records", O_PATH | O_DIRECTORY);
  CHECK(path >= 0);
  FAILS(fetch(path, all, sizeof all), EBADF);
  FAILS(fetch(file, all, sizeof all), ENOTDIR);
  CHECK(!close(file) && !close(path));
  FAILS(fetch(path, all, sizeof all), EBADF);
  FAILS(fetch(dir, all, 0), EINVAL);
  FAILS(fetch(dir, all, 23), EINVAL);
  FAILS(fetch(dir, NULL, sizeof all), EFAULT);
  /* Linux can position at a nonzero first cookie before emitting any record. */
  int64_t first = lseek(dir, 0, SEEK_CUR);
  CHECK(first >= 0);
  long total = fetch(dir, all, sizeof all);
  CHECK(total > 0 && total <= sizeof all && !fetch(dir, all, sizeof all));
  CHECK(!lseek(dir, 0, SEEK_SET));
  int shared = dup(dir);
  CHECK(shared >= 0 && !rename("records", "moved"));
  unsigned seen = 0;
  int64_t previous = first;
  for (long pos = 0; pos < total;) {
    unsigned char *record = all + pos;
    CHECK(total - pos >= 20);
    uint64_t ino;
    int64_t next;
    uint16_t len;
    memcpy(&ino, record, 8);
    memcpy(&next, record + 8, 8);
    memcpy(&len, record + 16, 2);
    CHECK(len >= 24 && len <= total - pos && memchr(record + 19, 0, len - 19));
    const char *name = (const char *)record + 19;
    CHECK(len == ((20 + strlen(name) + 7) & ~7U));
    int index = 0;
    while (index < 8 && strcmp(names[index], name)) {
      index++;
    }
    CHECK(index < 8 && !(seen & (1U << index)) && record[18] == types[index]);
    seen |= 1U << index;
    struct stat st;
    CHECK(!fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW));
    CHECK(ino == st.st_ino && next != previous);
#ifdef TEST_XCODE
    CHECK(descriptor(record + 19, len - 19) == (index == 2 ? 123 : -1));
#endif
    FAILS(fetch(shared, one, len - 1), EINVAL);
    CHECK(lseek(dir, 0, SEEK_CUR) == previous);
    memset(scratch, 0x5a, sizeof scratch);
    CHECK(fetch(shared, one, len + 1) == len);
    CHECK(!memcmp(one, record, 20 + strlen(name)) && one[len] == 0x5a &&
          scratch[0] == 0x5a);
    CHECK(lseek(dir, 0, SEEK_CUR) == next);
    CHECK(lseek(dir, previous, SEEK_SET) == previous && fetch(dir, one, len) == len);
    CHECK(!memcmp(one, record, 20 + strlen(name)));
    previous = next;
    pos += len;
  }
  CHECK(seen == 255 && !fetch(dir, all, sizeof all) && !fetch(shared, all, 0));
  CHECK(!close(shared));
  CHECK(!unlinkat(dir, "subdirectory/nested", AT_REMOVEDIR));
  for (int i = 2; i < 8; ++i) {
    CHECK(!unlinkat(dir, names[i], types[i] == DT_DIR ? AT_REMOVEDIR : 0));
  }
  CHECK(!lseek(dir, 0, SEEK_SET) && fetch(dir, all, sizeof all) == 48);
  CHECK(!rmdir("moved"));
  FAILS(fetch(dir, all, sizeof all), ENOENT);
  CHECK(!close(dir));
  printf("getdents64 entries 8 bytes %ld\n", total);
  return 0;
}
