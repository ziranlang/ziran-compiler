/* What a program holds before it starts, and initializers. */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

typedef struct {
  int x, y;
} Point;

typedef struct Node {
  const char *name;
  struct Node *next;
  Point at[2];
} Node;

struct flexible {
  int count;
  short items[];
};

struct wild {
  union {
    int i;
    double d;
    char text[8];
  };

  struct {
    char a, b;
  } pair;

  Point points[3];
  int (*call)(const char *);
};

extern Node last;
static Node first = {"first", &last, {{1, 2}, {.y = 4}}};
Node last = {.at[1] = {5, 6}, .name = "last", .next = &first};
static int *inside = &first.at[1].y;
static const char *middle = "one\0two" + 4;
static const char *const words[] = {"zero", [3] = "three", "four", [1] = "one"};
static char text[] = "text", exact[4] = "four",
            longer[8] = "ab"
                        "cd";
static const wchar_t wide[] = L"w\u00e9\u20ac";
static struct flexible flexible = {3, {7, 8, 9}};
static struct wild wild = {
    .d = 1.5, .pair = {'p', 'q'}, .points[1].y = 3, .points[2] = {4, 5}, puts};
static long distance = (char *)&last.at[1] - (char *)&last;
static unsigned long address = (unsigned long)&first;
static int matrix[2][3] = {1, 2, 3, 4}, brace[2][2] = {{1}, {2, 3}};
static double numbers[] = {1, 0.5f, -2e3, 1 / 3.0, 7 % 4};
static _Bool truths[] = {2, 0.0, &first != 0, 0.1};
static unsigned char bytes[] = {255, 'a', 3 + 4 * 5};
static _Thread_local int counter = 5;
static _Thread_local char buffer[16];
static int (*const table[])(const char *) = {puts, 0};
int common;
extern int common;
int absent(void) __attribute__((weak));
extern int nowhere __attribute__((weak));
static long offset = offsetof(Node, at[1].y) + sizeof(struct flexible);

static int count(void) {
  static int calls = 40;

  static struct {
    int a;
    const char *b;
  } state = {1, "state"};

  state.a *= 2;
  return ++calls + state.a + (int)strlen(state.b);
}

static int other(void) {
  static int calls;
  return calls++;
}

static int sum(const Point *p, size_t n) {
  int total = 0;
  while (n--) {
    total += p[n].x * p[n].y;
  }
  return total;
}

int main(void) {
  printf("%s %s %d %d\n", first.next->name, last.next->name, *inside, last.at[1].x);
  printf("%s %s %s %s %d\n", middle, words[3], words[4], words[1], words[2] == NULL);
  printf("%s %.4s %s %zu %zu\n", text, exact, longer, sizeof text, sizeof words);
  printf("%d %d %zu\n", (int)wide[1], (int)wide[2], sizeof wide);
  printf("%d %d %zu\n", flexible.count, flexible.items[2], sizeof flexible);
  printf("%g %c %d %d %d\n", wild.d, wild.pair.b, wild.points[1].y, wild.points[2].x,
         wild.call == puts);
  printf("%ld %d %ld\n", distance, address == (unsigned long)&first, offset);
  printf("%d %d %d %d\n", matrix[1][0], matrix[1][1], brace[0][1], brace[1][1]);
  printf("%g %g %g %.17g %g\n", numbers[0], numbers[1], numbers[2], numbers[3],
         numbers[4]);
  printf("%d%d%d%d %d %d\n", truths[0], truths[1], truths[2], truths[3], bytes[0],
         bytes[2]);
  counter += 2;
  strcpy(buffer, "thread");
  printf("%d %s %d %d\n", counter, buffer, table[1] == 0, common);
  printf("%d %d\n", absent == NULL, &nowhere == NULL);
  int r = count(), s = count(), t = other() + other() + other();
  printf("%d %d %d\n", r, s, t);
  int n = 6;
  Point local[4] = {{n, 2}, [2] = {.y = n++, .x = 8}, 9, 9}, empty = {0};
  int many[100] = {[10] = n, [90] = 3};
  char letters[12] = "local";
  printf("%d %d %d %d %d\n", local[3].x, empty.y, many[10], many[90], many[99]);
  printf("%d %s %d\n", sum(local, 4) - sum(&(Point){2, 3}, 1), letters, letters[11]);
  printf("%d %d\n", sum((Point[]){{1, 2}, {3, 4}}, 2), ((int[]){1, 2, 3})[1]);
  struct wild copy = wild, *to = &copy;
  to->points[1] = to->points[2];
  copy.text[0] = 'x';
  printf("%d %d %g\n", copy.points[1].x, copy.points[0].x, wild.d);
  printf("%s %s\n", __func__, (const char *[]){"a", "b"}[1]);
  return 0;
}
