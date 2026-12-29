#include <malloc.h>
#include <string.h>

int main(void) {
  size_t n = 4 << 20;
  unsigned char *live = malloc(n), *tail = malloc(n);
  if (!live || !tail) {
    return 1;
  }
  memset(live, 42, n);
  memset(tail, 13, n);
  free(tail);
  if (malloc_trim((size_t)-1) || malloc_trim(n / 2) != 1 || malloc_trim(n / 2) ||
      malloc_trim(0) != 1 || malloc_trim(0)) {
    return 2;
  }
  if (malloc_usable_size(live) != n || live[0] != 42 || live[n / 2] != 42 ||
      live[n - 1] != 42) {
    return 3;
  }
  free(live);
  return 0;
}
