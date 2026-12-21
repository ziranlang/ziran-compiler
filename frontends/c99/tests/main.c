/* C99 frontend package fixture: preprocessing, records, pointers and control flow. */
#include <stdio.h>
#include <string.h>

#define COUNT 5
#define SQUARE(x) ((x) * (x))
#if COUNT > 3
#define LABEL "many"
#else
#define LABEL "few"
#endif

struct point {
  int x;
  int y;
};

static int total(const struct point *points, int count) {
  int sum = 0;
  for (int i = 0; i < count; i++) {
    sum += SQUARE(points[i].x) + points[i].y;
  }
  return sum;
}

static const char *kind(int n) {
  switch (n % 3) {
  case 0:
    return "zero";
  case 1:
    return "one";
  default:
    return "two";
  }
}

int main(void) {
  struct point points[COUNT];
  for (int i = 0; i < COUNT; i++) {
    points[i] = (struct point){i, 2 * i + 1};
  }
  char name[16];
  strcpy(name, LABEL);
  unsigned char wrapped = (unsigned char)260;
  printf("c99-frontend %s %d %u %s %zu\n", name, total(points, COUNT), wrapped,
         kind(total(points, COUNT)), strlen(name));
  return 0;
}
