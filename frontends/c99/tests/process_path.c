#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if __STDC_HOSTED__
#define resolve(path) realpath(path, NULL)
#else
#include <ziran_process.h>
#define resolve(path) ziran_process_realpath(path)
#endif

int main(void) {
  char *program = resolve("/bin/../bin/sh");
  assert(program && program[0] == '/');
  puts(program);
  free(program);
  assert(!resolve("/bin/sh/nested") && errno == ENOTDIR);
  assert(!resolve("") && errno == ENOENT);
#if !__STDC_HOSTED__
  assert(!realpath("/bin/sh", NULL) && errno == ENOENT);
  assert(!resolve(NULL) && errno == EINVAL);
#endif
  return 0;
}
