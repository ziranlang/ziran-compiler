#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
  char input[520];
  memset(input, 'x', 510);
  memcpy(input + 510,
         "\0y\n\nz\0\xff"
         "end",
         10);
  FILE *f = fmemopen(input, sizeof input, "r");
  char *line = malloc(2);
  size_t cap = 2;
  if (!f || !line || getline(&line, &cap, f) != 513 || cap < 514 ||
      memcmp(line, input, 513) || line[513]) {
    return 1;
  }
  char *saved = line;
  if (getline(&line, &cap, f) != 1 || line != saved || strcmp(line, "\n") ||
      getdelim(&line, &cap, 0, f) != 2 || memcmp(line, "z\0", 3) ||
      getdelim(&line, &cap, 255, f) != 1 || (unsigned char)line[0] != 255 || line[1]) {
    return 2;
  }
  free(line);
  line = NULL;
  if (getline(&line, &cap, f) != 3 || cap < 4 || strcmp(line, "end") ||
      getline(&line, &cap, f) != -1 || !feof(f) || ferror(f)) {
    return 3;
  }
  free(line);
  fclose(f);
  f = fmemopen(input, sizeof input, "w");
  line = NULL;
  cap = 0;
  errno = 0;
  if (!f || getline(&line, &cap, f) != -1 || !ferror(f) || errno != EBADF) {
    return 4;
  }
  free(line);
  fclose(f);
  puts("line input passed");
  return 0;
}
