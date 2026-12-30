/* A compiler fills hundreds of megabytes in a second. In pages of 4 KB, the kernel's
 * work for them and the lookups of their addresses take a sixth of that time. */
#define _GNU_SOURCE
#include "memory.h"
#include <stdlib.h>
#if defined(__linux__) && defined(__GLIBC__)
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

/* Of addresses: memory gets used when something is written there. */
#define MOST ((size_t)1 << 30)
#define LEAST ((size_t)32 << 20)
#define PAGE 4096
#define LARGE_PAGE (2 << 20)

/* How many bytes the kernel has in blocks that are large enough for a large page. Each
 * line of the file counts the blocks of 1, 2, 4 pages and so on in one zone:
 *   Node 0, zone   Normal   1475   4684   3479 ... */
static size_t free_in_large_blocks(void) {
  FILE *file = fopen("/proc/buddyinfo", "re");
  size_t bytes = 0;
  char line[512];
  while (file && fgets(line, sizeof line, file)) {
    char *at = strstr(line, "zone");
    at = at ? at + strcspn(at, " ") : line;
    at += strspn(at, " ");
    at += strcspn(at, " ");
    size_t block = PAGE;
    for (char *end;; at = end, block *= 2) {
      size_t count = strtoul(at, &end, 10);
      if (end == at) {
        break;
      }
      bytes += block >= LARGE_PAGE ? count * block : 0;
    }
  }
  if (file) {
    fclose(file);
  }
  return bytes;
}

void driver_prepare_memory(void) {
  /* No more than half of them. If the kernel had to clear the space first, large pages
   * would cost several times what they save. */
  size_t bytes = free_in_large_blocks() / 2;
  bytes = bytes < MOST ? bytes & ~(size_t)(LARGE_PAGE - 1) : MOST;
  if (bytes < LEAST) {
    return;
  }
  /* One heap, which keeps what gets free. It grows here once instead of in small steps,
   * so that whole large pages fit in. */
  mallopt(M_MMAP_MAX, 0);
  mallopt(M_TRIM_THRESHOLD, INT32_MAX);
  char *heap = malloc(bytes);
  if (heap) {
    madvise(heap + (-(uintptr_t)heap & (PAGE - 1)), bytes - PAGE, MADV_HUGEPAGE);
    free(heap);
  }
}
#else
void driver_prepare_memory(void) {
}
#endif
