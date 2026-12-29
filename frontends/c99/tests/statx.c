#define _GNU_SOURCE
#include <linux/stat.h>
#include <sys/syscall.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(x)                                                                       \
  do {                                                                                 \
    if (!(x)) {                                                                        \
      printf("failed line %d errno %d\n", __LINE__, errno);                            \
      return 1;                                                                        \
    }                                                                                  \
  } while (0)

int main(void) {
  struct statx named, bound;
  struct stat st;
  struct stat64 wide;
  uid_t uid = geteuid();
  gid_t gid = getegid();
  CHECK(S_ISSOCK(S_IFSOCK | 0600) && !S_ISSOCK(S_IFREG));
#ifdef ZIRAN_C99_LINUX_STAT_H
  CHECK(!stat("/", &st) && st.st_uid == uid && st.st_gid == gid);
#endif
#ifdef TEST_UDS
  CHECK(!xcode_uds_private("private") && !xcode_uds_private("private"));
  CHECK(!xcode_uds_is_socket("private") && !rmdir("private"));
#endif
  unsigned mask = STATX_BASIC_STATS | STATX_BTIME;
  CHECK(sizeof named == 256 && sizeof named.stx_mtime == 16);
  CHECK(IFTODT(S_IFREG | 0644) == DT_REG && DTTOIF(DT_REG) == S_IFREG);
  CHECK(IFTODT(S_IFDIR | 0755) == DT_DIR && DTTOIF(DT_DIR) == S_IFDIR);
  CHECK(IFTODT(S_IFLNK) == DT_LNK && DTTOIF(DT_LNK) == S_IFLNK);
  CHECK(IFTODT(S_IFIFO) == DT_FIFO && DTTOIF(DT_FIFO) == S_IFIFO);
  CHECK(IFTODT(S_IFSOCK) == DT_SOCK && DTTOIF(DT_CHR) == S_IFCHR);
  CHECK(IFTODT(S_IFBLK) == DT_BLK && DTTOIF(DT_UNKNOWN) == 0);
  FILE *temp = tmpfile();
  CHECK(temp && !fstat(fileno(temp), &st) && st.st_uid == uid && st.st_gid == gid);
  CHECK(!fclose(temp));
  int memory = memfd_create("ownership", 0);
  CHECK(memory >= 0 && !fstat(memory, &st) && st.st_uid == uid && st.st_gid == gid);
  CHECK(!close(memory));
  CHECK(mkdir("tree", 0700) == 0);
  int dir = open("tree", O_PATH | O_DIRECTORY);
  CHECK(dir >= 0);
  int fd = openat(dir, "leaf", O_CREAT | O_EXCL | O_WRONLY, 0600);
  CHECK(fd >= 0 && write(fd, "hello", 5) == 5);
  struct timespec times[2] = {{1612345678, 123456789}, {1712345678, 987654321}};
  CHECK(!futimens(fd, times) && !fstat(fd, &st));
  CHECK(!syscall(SYS_statx, dir, "leaf", AT_SYMLINK_NOFOLLOW, mask, &named));
  CHECK((named.stx_mask & STATX_BASIC_STATS) == STATX_BASIC_STATS);
#ifdef ZIRAN_C99_LINUX_STAT_H
  CHECK(!(named.stx_mask & STATX_BTIME));
#endif
  CHECK(named.stx_mode == st.st_mode && named.stx_ino == st.st_ino);
  CHECK(named.stx_uid == geteuid() && named.stx_gid == getegid());
  CHECK(st.st_uid == uid && st.st_gid == gid);
  CHECK(!link("tree/leaf", "tree/alias"));
  CHECK(!stat64("tree/alias", &wide) && wide.st_ino == named.stx_ino &&
        wide.st_uid == uid && wide.st_gid == gid);
  CHECK(!fstatat64(dir, "alias", &wide, 0) && wide.st_uid == uid && wide.st_gid == gid);
  CHECK(!statx(dir, "alias", 0, mask, &bound) && bound.stx_uid == uid &&
        bound.stx_gid == gid && bound.stx_nlink == 2);
  CHECK(!unlink("tree/alias"));
  CHECK(named.stx_size == 5 && named.stx_nlink == 1);
  CHECK(named.stx_atime.tv_sec == times[0].tv_sec &&
        named.stx_atime.tv_nsec == 123456789);
  CHECK(named.stx_mtime.tv_sec == times[1].tv_sec &&
        named.stx_mtime.tv_nsec == 987654321);
  CHECK(!statx(fd, "", AT_EMPTY_PATH, mask, &bound) && bound.stx_ino == named.stx_ino);
  CHECK(!symlinkat("leaf", dir, "link"));
  CHECK(!syscall(SYS_statx, dir, "link", 0, mask, &bound) &&
        bound.stx_ino == named.stx_ino);
  CHECK(!syscall(SYS_statx, dir, "link", AT_SYMLINK_NOFOLLOW, mask, &bound));
  CHECK(IFTODT(bound.stx_mode) == DT_LNK && bound.stx_size == 4);
  CHECK(!lstat64("tree/link", &wide) && S_ISLNK(wide.st_mode) && wide.st_uid == uid &&
        wide.st_gid == gid);
  DIR *stream = opendir("tree");
  CHECK(stream != NULL);
  struct dirent *entry;
  int seen = 0;
  while ((entry = readdir(stream))) {
    CHECK(!fstatat(dir, entry->d_name, &st, AT_SYMLINK_NOFOLLOW));
    CHECK(IFTODT(st.st_mode) == entry->d_type);
    if (!strcmp(entry->d_name, "leaf")) {
      seen |= 1;
    }
    if (!strcmp(entry->d_name, "link")) {
      seen |= 2;
    }
  }
  CHECK(seen == 3 && !closedir(stream));
#ifdef TEST_EXEC_SERVER
  struct xcode_file_info info;
  CHECK(!xcode_linux_metadata(dir, "leaf", &info));
  CHECK(info.kind == S_IFREG && info.size == 5 && info.modified_ms == 1712345678987LL);
  CHECK(info.created_ms ==
        ((named.stx_mask & STATX_BTIME)
             ? named.stx_btime.tv_sec * 1000 + named.stx_btime.tv_nsec / 1000000
             : 0));
  CHECK(xcode_linux_metadata(dir, "link", &info) == -2 && info.kind == S_IFLNK);
  CHECK(!xcode_linux_metadata(dir, "", &info) && info.kind == S_IFDIR);
#endif
#ifdef TEST_ROLLOUT
  struct dirent unknown = {0};
  strcpy(unknown.d_name, "link");
  CHECK(entry_type(dir, &unknown) == DT_LNK);
  strcpy(unknown.d_name, "leaf");
  CHECK(entry_type(dir, &unknown) == DT_REG);
#endif
  CHECK(syscall(SYS_statx, dir, "leaf", 0, STATX__RESERVED, &bound) == -1 &&
        errno == EINVAL);
  CHECK(syscall(SYS_statx, dir, "leaf", AT_STATX_SYNC_TYPE, mask, &bound) == -1 &&
        errno == EINVAL);
  CHECK(syscall(SYS_statx, -1, "leaf", 0, mask, &bound) == -1 && errno == EBADF);
  CHECK(!unlinkat(dir, "leaf", 0));
  CHECK(syscall(SYS_statx, dir, "link", 0, mask, &bound) == -1 && errno == ENOENT);
  CHECK(!syscall(SYS_statx, fd, "", AT_EMPTY_PATH, mask, &bound));
  CHECK(bound.stx_ino == named.stx_ino && !bound.stx_nlink && bound.stx_size == 5);
  CHECK(!fstat64(fd, &wide) && wide.st_uid == uid && wide.st_gid == gid);
  CHECK(bound.stx_uid == uid && bound.stx_gid == gid);
  CHECK(!close(fd) && !unlinkat(dir, "link", 0) && !close(dir) && !rmdir("tree"));
  puts("statx and directory types passed");
  return 0;
}
