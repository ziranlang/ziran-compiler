#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <ziran_process.h>

int main(int argc, char **argv) {
  unsigned char *data = NULL;
  size_t length = 1;
  assert(argc == 3);
  assert(ziran_process_read_file(NULL, &data, &length) == -1 && errno == EINVAL);
  assert(ziran_process_read_file(argv[2], &data, &length) == -1 && errno == ENOENT);
  assert(ziran_process_read_file(".", &data, &length) == -1 && errno == EISDIR);
  assert(!data && length == 1);
  assert(ziran_process_read_file(argv[1], &data, &length) == 0 && data);
  assert(fwrite(data, 1, length, stdout) == length);
  free(data);
  return 0;
}
