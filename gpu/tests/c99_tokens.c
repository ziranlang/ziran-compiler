/* Compares the C tokens of gpu/c99_tokens.c with those of frontends/c99/lexer.c, field
 * by field, and the errors word for word. See tests/test_gpu_c99_tokens.py. */
#define _GNU_SOURCE
#include "../c99_tokens.h"
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

/* The lexer ends the program at an error. The linker sends its exit here instead. */
static jmp_buf stopped;
static int stoppable, message_file, real_errors;

_Noreturn void __real_exit(int);

_Noreturn void __wrap_exit(int code) {
  if (stoppable) {
    longjmp(stopped, 1);
  }
  __real_exit(code);
}

_Noreturn void zx_error(const char *format, ...) {
  va_list args;
  va_start(args, format);
  fputs("ziran: ", stderr);
  vfprintf(stderr, format, args);
  va_end(args);
  fputc('\n', stderr);
  exit(1);
}

typedef struct {
  char *path, *raw;
  size_t raw_length;
  Frontend front, gpu_front;
  C99GpuText text;
} File;

typedef struct {
  C99 c;
  int failed;
  char message[1024];
} Tokens;

static File *files;
static size_t file_count, file_capacity;

static void add_file(const char *path, const char *text, size_t length) {
  if (file_count == file_capacity) {
    file_capacity = file_capacity ? file_capacity * 2 : 1024;
    files = realloc(files, file_capacity * sizeof *files);
  }
  File *f = &files[file_count++];
  memset(f, 0, sizeof *f);
  f->path = strdup(path);
  /* An exact copy, so that a sanitizer or valgrind sees reads past the end. */
  f->raw = malloc(length + 1);
  memcpy(f->raw, text, length);
  f->raw[length] = 0;
  f->raw_length = length;
}

static void clear_files(void) {
  for (size_t i = 0; i < file_count; i++) {
    free(files[i].raw);
    free(files[i].path);
  }
  file_count = 0;
}

static File *joining;

static int keep_text(C99 *c, const char *path, const char *text, size_t length) {
  (void)c, (void)path;
  joining->text = (C99GpuText){text, length};
  return C99_TEXT_READ;
}

/* Runs one reader and catches its error. */
static void attempt(Tokens *t, File *f, C99Gpu *g, size_t index) {
  memset(t, 0, sizeof *t);
  t->c.frontend = g ? &f->gpu_front : &f->front;
  if (ftruncate(message_file, 0) || lseek(message_file, 0, SEEK_SET)) {
    __real_exit(1);
  }
  stoppable = 1;
  if (!setjmp(stopped)) {
    if (!g) {
      c99_lex(&t->c, f->path, f->raw, f->raw_length);
    } else if (!c99_gpu_tokens(g, &t->c, index, f->path)) {
      /* What c99_lex does after C99_TEXT_BROKEN. */
      t->c.count = 0;
      c99_lex(&t->c, f->path, f->raw, f->raw_length);
      zx_error("%s: the GPU found an open quote or comment that is not there", f->path);
    }
  } else {
    t->failed = 1;
    ssize_t n = pread(message_file, t->message, sizeof t->message - 1, 0);
    t->message[n > 0 ? n : 0] = 0;
  }
  stoppable = 0;
}

static int same_quoted(const CQuoted *a, const CQuoted *b) {
  return a->length == b->length && a->character == b->character &&
         !memcmp(a->spelling, b->spelling, a->length);
}

static const char *difference(const CTok *a, const CTok *b) {
  if (a->kind != b->kind) {
    return "kind";
  }
  if (a->length != b->length || memcmp(a->text, b->text, a->length + 1)) {
    return "text";
  }
  if (a->literal_kind != b->literal_kind) {
    return "literal kind";
  }
  if (a->kind == C_TOK_STRING || a->kind == C_TOK_CHAR) {
    if (!same_quoted(a->value.quoted, b->value.quoted)) {
      return "quoted value";
    }
  } else if (a->value.integer != b->value.integer) {
    return "value";
  }
  if (a->line != b->line) {
    return "line";
  }
  if (a->column != b->column) {
    return "column";
  }
  if (a->blank != b->blank) {
    return "blank";
  }
  return strcmp(a->file, b->file)   ? "file"
         : a->hideset != b->hideset ? "hide set"
                                    : NULL;
}

static size_t total_pairs, total_tokens, total_bytes, total_files, total_failures,
    wrong;

static void complain(const File *f, const char *what, size_t token, size_t column) {
  if (wrong++ < 20) {
    dprintf(real_errors, "%s: %s differs at token %zu, byte %zu\n", f->path, what,
            token, column);
    if (f->raw_length < 700) {
      dprintf(real_errors, "  text:");
      for (size_t i = 0; i < f->raw_length; i++) {
        unsigned char ch = (unsigned char)f->raw[i];
        dprintf(real_errors, ch >= 33 && ch < 127 ? "%c" : "<%02x>", ch);
      }
      dprintf(real_errors, "\n");
    }
  }
}

static void compare(const File *f, const Tokens *a, const Tokens *b) {
  total_files++;
  total_bytes += f->raw_length;
  if (a->failed || b->failed) {
    total_failures++;
    if (strcmp(a->message, b->message)) {
      complain(f, "error", 0, 0);
      dprintf(real_errors, "  lexer.c: %s  GPU: %s\n",
              a->failed ? a->message : "no error\n",
              b->failed ? b->message : "no error\n");
    }
    return;
  }
  total_tokens += a->c.count;
  size_t count = a->c.count < b->c.count ? a->c.count : b->c.count;
  for (size_t i = 0; i < count; i++) {
    const char *what = difference(&a->c.tokens[i], &b->c.tokens[i]);
    if (what) {
      complain(f, what, i, a->c.tokens[i].column);
      return;
    }
  }
  if (a->c.count != b->c.count) {
    complain(f, "number of tokens", count, 0);
    dprintf(real_errors, "  lexer.c %zu, GPU %zu\n", a->c.count, b->c.count);
  }
  if (b->c.count < b->c.capacity_tokens) {
    static const CTok empty;
    if (memcmp(&b->c.tokens[b->c.count], &empty, sizeof empty)) {
      complain(f, "the empty token after the last", b->c.count, 0);
    }
  }
}

static int shape_of(int kind) {
  switch (kind) {
  case '(':
  case ')':
    return 1;
  case '[':
  case ']':
    return 2;
  case '{':
  case '}':
    return 3;
  }
  return 0;
}

/* What c99_gpu_pair should find in one text, numbered from `base`. */
static void check_pairs(const File *f, const C99 *c, const uint32_t *pairs,
                        size_t base) {
  size_t *open = malloc((c->count + 1) * sizeof *open), depth = 0;
  uint32_t *expected = malloc((c->count + 1) * sizeof *expected);
  for (size_t i = 0; i < c->count; i++) {
    int kind = c->tokens[i].kind, shape = shape_of(kind);
    expected[i] = UINT32_MAX;
    if (shape && (kind == '(' || kind == '[' || kind == '{')) {
      open[depth++] = i;
    } else if (shape && depth) {
      size_t partner = open[--depth];
      if (shape_of(c->tokens[partner].kind) == shape) {
        expected[i] = (uint32_t)(base + partner);
        expected[partner] = (uint32_t)(base + i);
      }
    }
  }
  for (size_t i = 0; i < c->count; i++) {
    total_pairs += expected[i] != UINT32_MAX;
    if (expected[i] != pairs[base + i]) {
      complain(f, "bracket", i, c->tokens[i].column);
      break;
    }
  }
  free(open);
  free(expected);
}

/* Compares the files from `start` on that fit one split, and returns the next one. */
static size_t compare_batch(GpuDevice *gpu, C99Gpu *g, size_t start, size_t most) {
  size_t end = start, bytes = 0;
  size_t limit = c99_gpu_limit(g);
  limit = limit > most ? most : limit;
  C99GpuText *texts = malloc((file_count - start) * sizeof *texts);
  c99_text_reader = keep_text;
  while (end < file_count) {
    joining = &files[end];
    C99 c = {.frontend = &files[end].gpu_front};
    c99_lex(&c, files[end].path, files[end].raw, files[end].raw_length);
    size_t length = files[end].text.length + 256;
    if (end > start && bytes + length > limit) {
      break;
    }
    bytes += length;
    texts[end - start] = files[end].text;
    end++;
  }
  c99_text_reader = NULL;
  if (!c99_gpu_split(g, texts, end - start)) {
    dprintf(real_errors, "%s\n", gpu_error(gpu));
    __real_exit(1);
  }
  size_t splits = c99_gpu_split_tokens(g), base = 0;
  uint32_t *pairs = malloc((splits + 1) * sizeof *pairs);
  if (!c99_gpu_pair(g, pairs)) {
    dprintf(real_errors, "%s\n", gpu_error(gpu));
    __real_exit(1);
  }
  static Tokens expected, found;
  for (size_t i = start; i < end; i++) {
    attempt(&expected, &files[i], NULL, 0);
    attempt(&found, &files[i], g, i - start);
    compare(&files[i], &expected, &found);
    size_t next = c99_gpu_next_token(g);
    if (!expected.failed && next == base + expected.c.count) {
      check_pairs(&files[i], &expected.c, pairs, base);
    }
    base = next;
    free(expected.c.tokens);
    free(found.c.tokens);
  }
  /* Only now: tokens of one text can point at spellings of another. */
  for (size_t i = start; i < end; i++) {
    source_free(&files[i].front.arena);
    source_free(&files[i].gpu_front.arena);
    files[i].front = files[i].gpu_front = (Frontend){0};
  }
  free(pairs);
  free(texts);
  return end;
}

/* Compares one file the way a build reads it. */
static void compare_served(C99Gpu *g, File *f) {
  static Tokens expected, found;
  attempt(&expected, f, NULL, 0);
  c99_gpu_serve(g, 0);
  attempt(&found, f, NULL, 0);
  c99_text_reader = NULL;
  compare(f, &expected, &found);
  free(expected.c.tokens);
  free(found.c.tokens);
  source_free(&f->front.arena);
  f->front = (Frontend){0};
}

static const char *const edges[] = {
    "",
    " ",
    "\n",
    "a",
    "\\",
    "\"",
    "'",
    "/",
    "/*",
    "//",
    "/**/",
    "/*/",
    "/***/",
    "/* *",
    "/* a\nb */ c\nd",
    "// a\nb",
    "// a\\\nb\nc",
    "// a \?\?/\nb\nc",
    "/\\\n/ a\nb",
    "/\\\n* a *\\\n/ b",
    "\"a\\\"b\"",
    "\"a",
    "\"a\n\"",
    "'a",
    "'a\n'",
    "\"a\\",
    "\"\\\\\"",
    "\"a\\\nb\" c\nd",
    "\"a\\\\\n\nb\"",
    "'\\''",
    "'\\\\'",
    "''",
    "'ab'",
    "'\\x41'",
    "'\\x'",
    "'\\101'",
    "'\\1011'",
    "'\\q'",
    "L'a'",
    "L\"a\"",
    "L 'a'",
    "xL'a'",
    "L",
    "L\\\n'a'",
    "L'\\u00e9'",
    "L'\xc3\xa9'",
    "L'\xff'",
    "'\xc3\xa9'",
    "\"\\u00e9\"",
    "\"\\u12\"",
    "\"\\ud800\"",
    "\\u00e9a",
    "a\\u00e9",
    "a\\u12 b",
    "a\\x",
    "\\U000000e9",
    "\xc3\xa9t\xc3\xa9",
    "a b  c\td\ve\ff\rg",
    "a\r\nb\r\nc",
    "a\\\r\nb",
    "in\\\nt x;",
    "0 1 12 123456789 1234567890 01 08 0x 0x1 0xFf 0xfFUL 1u 1U 1l 1lu 1ul 1LL 1llu "
    "1lul",
    "18446744073709551615 18446744073709551616 18446744073709551615u "
    "0xffffffffffffffff",
    "2147483647 2147483648 4294967295 4294967296u 0x7fffffff 0x80000000 037777777777",
    "1.0 1. .1 1..2 1.2.3 1.. 1... 1.5f 1.5F 1.5l 1.5L 1f 1f8 1.f8 1.0u 1.0fl 1.0lf",
    "1e5 1e+5 1e-5 1e 1e+ 1e+a 1ex 1.e5 .5e5 1e5f 1e5.5 1e5e5 1E5 1.5e 1.5ef 0e0 0e "
    "0e+",
    "0x1p5 0x1p+5 0x1p 0x1p+ 0x1pf 0x1.8p3 0x.8p1 0x1.8 0x1.f 0x1p5f 0x1p5l 0xe+1 "
    "0x1.p1",
    "0x1P-5F 0x1p5p5 0x1x 0x 0xg 0x.p 0x1..2p3 00x1 1x1 0b1 1_000 1a 0a 0f 0L'a' "
    "1L\"a\"",
    "1e\\\n5 1\\\n2 0\\\nx1 1.\\\n5 1e+\\\n5",
    "a.b a.5 a..5 ... .... ..... . .. a...b .5.",
    "+++ ++ +=+ --- -->a a-->b ->->",
    "<<<<= <<= << < <= <:: <:<: <% %> %: %:%: %:% %:%:%:",
    ":> :>: >>>= >>= >> >= > &&& && &= ||| || |= ^^= ^= == === != !== ** *= % %= # ## "
    "###",
    "/= /=/ a/b a / b a/ /b */ */= **/",
    "\?\?=define A \?\?(1\?\?) \?\?<\?\?> \?\?! \?\?' \?\?-",
    "\?\?\?= \?\?\?\?= \?\? \?\?a \?",
    "\"\?\?/\"\" \"\?\?/n\"",
    "$ @ ` $a @a `a` a$b",
    "\\ \\a \\\\ a\\b",
    "#define A(x) \\\n  x \\\n  + 1\nA(2)\n",
    "#if 0\n'\n#endif\n",
    "a/**/b a/* */b a//b\nc",
    "\"/*\" a \"*/\" '\"' b \"'\" /* \" */ c // '\nd",
    "\n\n\n\na",
    "\\\n",
    "\\\n\\\n\na",
    "a\\\n",
    "auto break case char const continue default do double else enum extern float for "
    "goto "
    "if inline _Noreturn int long register restrict return short signed sizeof static "
    "struct switch typedef union unsigned void volatile while _Bool _Complex "
    "_Imaginary "
    "__zx_value autos _bool Int",
    "({[]}) ( [ ) ] } { ;,;,~~?:?:",
    "\x01\x02\x7f",
    "/*\n\n\n*/a/*\n*/b\nc /*\n"};

static void add_edges(void) {
  char name[64];
  for (size_t i = 0; i < sizeof edges / sizeof *edges; i++) {
    /* Move each case over the ends of words and chunks. */
    for (size_t before = 0; before < 9; before++) {
      char text[2048];
      size_t length = strlen(edges[i]);
      memset(text, i % 2 ? ' ' : ';', before);
      memcpy(text + before, edges[i], length);
      snprintf(name, sizeof name, "edge %zu after %zu bytes", i, before);
      add_file(name, text, before + length);
    }
  }
  static const char zeros[] = "a\0b\0\0c \"\0\" '\0' /*\0*/ d";
  add_file("zero bytes", zeros, sizeof zeros - 1);
}

/* Long runs of one kind, which no chunk boundary may break. */
static void add_long(size_t size) {
  static const struct {
    const char *open, *repeat, *close;
  } shapes[] = {{"", "a", ""},       {"", "1", ""},        {"1.", "5", "e5f"},
                {"\"", "x", "\" y"}, {"\"", "\\\\", "\""}, {"\"", "\\\"", "\""},
                {"/*", "*", "*/ a"}, {"/*", "\n", "*/ a"}, {"//", "x", "\na"},
                {"", "+", ""},       {"", "<", "="},       {"", ".", ""},
                {"", "%:", ""},      {"a", " ", "b"},      {"", "a,", ""},
                {"a", "\\\n", "b"},  {"", "'a'", ""},      {"", "\"\"", ""},
                {"\"", "x", ""},     {"/*", "x", ""},      {"", "\\u00e9", ""},
                {"", "a/**/", ""},   {"", "/", "\na"},     {"", "\?\?(", ""},
                {"0x", "f", "ull"},  {"", "(", ""},        {"", "a b ", ""}};

  char *text = malloc(size + 64), name[64];
  for (size_t i = 0; i < sizeof shapes / sizeof *shapes; i++) {
    size_t length = strlen(shapes[i].open), step = strlen(shapes[i].repeat);
    memcpy(text, shapes[i].open, length);
    while (length + step <= size) {
      memcpy(text + length, shapes[i].repeat, step);
      length += step;
    }
    strcpy(text + length, shapes[i].close);
    snprintf(name, sizeof name, "long run %zu of %zu bytes", i, size);
    add_file(name, text, strlen(text));
  }
  free(text);
}

static uint64_t seed;

static uint32_t chance(uint32_t below) {
  seed ^= seed << 13;
  seed ^= seed >> 7;
  seed ^= seed << 17;
  return (uint32_t)((seed >> 32) * below >> 32);
}

/* Random text, partly from characters and partly from whole tokens. */
static void add_random(size_t count) {
  static const char characters[] =
      "aLuxeEpPfl019._ \n\t\r+-*/%<>:=&|^!#?\\'\"(){}[];,~$\xc3";
  static const char *const words[] = {
      "a",      "int", "L",     "0",       "1",     "42u",         "0x1f",
      "1.5e3",  ".5",  "\"s\"", "'c'",     "L'c'",  "\"\\n\\\"\"", "/* c */",
      "// l\n", " ",   "\n",    "  ",      "+",     "++",          "<<=",
      "...",    "->",  "%:%:",  "(",       ")",     "{",           "}",
      ";",      ",",   "\\\n",  "\?\?/\n", "\?\?=", "#define X",   "\\u00e9",
      "e",      "x1",  "=",     ">",       "<",     "&",           "|",
      "/",      "*",   "%",     ":",       ".",     "\"a b\"",     "'\\''"};
  char text[700], name[32];
  for (size_t i = 0; i < count; i++) {
    size_t length = 0, most = chance(4) ? chance(80) : chance(600);
    uint32_t quotes = chance(3); /* most text with free quotes is an error */
    while (length < most) {
      if (chance(2)) {
        const char *word = words[chance(sizeof words / sizeof *words)];
        memcpy(text + length, word, strlen(word));
        length += strlen(word);
      } else {
        char ch = characters[chance(sizeof characters - 1)];
        if (quotes || (ch != '"' && ch != '\'')) {
          text[length++] = ch;
        }
      }
    }
    snprintf(name, sizeof name, "random %zu", i);
    add_file(name, text, length);
  }
}

static char *read_all(const char *path, size_t *length) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }
  fseek(file, 0, SEEK_END);
  long size = ftell(file);
  rewind(file);
  char *text = size < 0 ? NULL : malloc((size_t)size + 1);
  if (text) {
    *length = fread(text, 1, (size_t)size, file);
  }
  fclose(file);
  return text;
}

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static int ascending(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return x < y ? -1 : x > y;
}

/* Alternates both readers over one file and prints the median times. */
static void measure(C99Gpu *g, const File *f, int rounds) {
  double *cpu = malloc((size_t)rounds * sizeof *cpu * 2), *gpu = cpu + rounds;
  size_t tokens = 0;
  for (int i = -1; i < rounds; i++) {
    for (int turn = 0; turn < 2; turn++) {
      int use = turn ^ (i & 1);
      Frontend front = {0};
      C99 c = {.frontend = &front};
      c99_gpu_serve(g, use ? 0 : SIZE_MAX);
      double start = now();
      c99_lex(&c, f->path, f->raw, f->raw_length);
      double time = now() - start;
      if (i >= 0) {
        (use ? gpu : cpu)[i] = time;
      }
      tokens = c.count;
      free(c.tokens);
      source_free(&front.arena);
    }
  }
  qsort(cpu, (size_t)rounds, sizeof *cpu, ascending);
  qsort(gpu, (size_t)rounds, sizeof *gpu, ascending);
  printf("%10zu bytes %8zu tokens  lexer.c %8.3f ms  GPU %8.3f ms  %5.2fx  %s\n",
         f->raw_length, tokens, cpu[rounds / 2], gpu[rounds / 2],
         cpu[rounds / 2] / gpu[rounds / 2], f->path);
  fflush(stdout);
  free(cpu);
}

/* The same for the first files of a list, together at least `bytes` long and all in one
 * split, as if a build knew its files in advance. */
static void measure_batch(C99Gpu *g, size_t bytes, int rounds) {
  double *cpu = malloc((size_t)rounds * sizeof *cpu * 2), *gpu = cpu + rounds;
  size_t count = 0, total = 0, tokens = 0;
  while (count < file_count && total < bytes) {
    total += files[count++].raw_length;
  }
  C99GpuText *texts = malloc(count * sizeof *texts);
  for (int i = -1; i < rounds; i++) {
    for (int turn = 0; turn < 2; turn++) {
      int use = turn ^ (i & 1);
      Frontend front = {0};
      tokens = 0;
      double start = now();
      if (use) {
        c99_text_reader = keep_text;
        for (size_t k = 0; k < count; k++) {
          C99 c = {.frontend = &front};
          joining = &files[k];
          c99_lex(&c, files[k].path, files[k].raw, files[k].raw_length);
          texts[k] = files[k].text;
        }
        c99_text_reader = NULL;
        if (!c99_gpu_split(g, texts, count)) {
          return;
        }
      }
      C99 *units = calloc(count, sizeof *units);
      for (size_t k = 0; k < count; k++) {
        units[k].frontend = &front;
        if (use) {
          c99_gpu_tokens(g, &units[k], k, files[k].path);
        } else {
          c99_lex(&units[k], files[k].path, files[k].raw, files[k].raw_length);
        }
        tokens += units[k].count;
      }
      double time = now() - start;
      if (i >= 0) {
        (use ? gpu : cpu)[i] = time;
      }
      for (size_t k = 0; k < count; k++) {
        free(units[k].tokens);
      }
      free(units);
      source_free(&front.arena);
    }
  }
  qsort(cpu, (size_t)rounds, sizeof *cpu, ascending);
  qsort(gpu, (size_t)rounds, sizeof *gpu, ascending);
  printf("%10zu bytes %8zu tokens  lexer.c %8.3f ms  GPU %8.3f ms  %5.2fx  %zu files "
         "at once\n",
         total, tokens, cpu[rounds / 2], gpu[rounds / 2],
         cpu[rounds / 2] / gpu[rounds / 2], count);
  fflush(stdout);
  free(texts);
  free(cpu);
}

static void add_list(const char *list, const char *root, size_t part, size_t parts) {
  char path[4096], full[8192];
  FILE *names = fopen(list, "r");
  if (!names) {
    fprintf(stderr, "cannot read %s\n", list);
    __real_exit(1);
  }
  for (size_t i = 0; fgets(path, sizeof path, names); i++) {
    if (i % parts != part) {
      continue;
    }
    path[strcspn(path, "\n")] = 0;
    snprintf(full, sizeof full, "%s/%s", root, path);
    size_t length;
    char *text = read_all(full, &length);
    if (text) {
      add_file(path, text, length);
    }
    free(text);
  }
  fclose(names);
}

/* Leaves only files that lexer.c accepts. */
static void drop_errors(void) {
  size_t kept = 0;
  for (size_t i = 0; i < file_count; i++) {
    static Tokens tokens;
    attempt(&tokens, &files[i], NULL, 0);
    free(tokens.c.tokens);
    source_free(&files[i].front.arena);
    files[i].front = (Frontend){0};
    if (!tokens.failed) {
      File file = files[i];
      files[i] = files[kept];
      files[kept++] = file;
    }
  }
  while (file_count > kept) {
    file_count--;
    free(files[file_count].raw);
    free(files[file_count].path);
  }
}

static void print_timings(const GpuDevice *gpu) {
  size_t count;
  const GpuTiming *t = gpu_timings(gpu, &count);
  for (size_t i = 0; i < count; i++) {
    printf("  %-14s %6u runs  host %9.3f ms  GPU %9.3f ms\n", t[i].name, t[i].runs,
           (double)t[i].host_ns / 1e6, (double)t[i].gpu_ns / 1e6);
  }
}

int main(int argc, char **argv) {
  const char *device = NULL, *list = NULL, *root = ".";
  size_t randoms = 20000, part = 0, parts = 1;
  int rounds = 0, stages = 0;
  uint32_t chunk = 0;
  seed = UINT64_C(0x9e3779b97f4a7c15);
  int first = argc;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--device")) {
      device = argv[++i];
    } else if (!strcmp(argv[i], "--list")) {
      list = argv[++i];
    } else if (!strcmp(argv[i], "--root")) {
      root = argv[++i];
    } else if (!strcmp(argv[i], "--chunk")) {
      chunk = (uint32_t)atoi(argv[++i]);
    } else if (!strcmp(argv[i], "--random")) {
      randoms = strtoull(argv[++i], NULL, 10);
    } else if (!strcmp(argv[i], "--seed")) {
      seed = strtoull(argv[++i], NULL, 0) | 1;
    } else if (!strcmp(argv[i], "--rounds")) {
      rounds = atoi(argv[++i]);
    } else if (!strcmp(argv[i], "--part")) {
      part = strtoull(argv[++i], NULL, 10);
    } else if (!strcmp(argv[i], "--parts")) {
      parts = strtoull(argv[++i], NULL, 10);
    } else if (!strcmp(argv[i], "--stages")) {
      stages = 1;
    } else {
      first = i;
      break;
    }
  }
  char reason[GPU_REASON];
  GpuDevice *gpu = gpu_open(device, reason);
  if (!gpu) {
    fprintf(stderr, "%s\n", reason);
    return 1;
  }
  C99Gpu *g = c99_gpu_open(gpu, chunk);
  printf("%s, %s\n", gpu_info(gpu)->name, gpu_info(gpu)->driver);
  if (rounds) {
    if (list) {
      add_list(list, root, part, parts);
      real_errors = dup(2);
      message_file = memfd_create("errors", 0);
      dup2(message_file, 2);
      drop_errors();
      dup2(real_errors, 2);
      for (size_t bytes = 1 << 14; bytes <= (size_t)1 << 24; bytes *= 4) {
        measure_batch(g, bytes, rounds);
      }
    }
    for (int i = first; i < argc; i++) {
      size_t length;
      char *text = read_all(argv[i], &length);
      if (!text) {
        fprintf(stderr, "cannot read %s\n", argv[i]);
        return 1;
      }
      const char *name = strrchr(argv[i], '/');
      add_file(name ? name + 1 : argv[i], text, length);
      free(text);
      measure(g, &files[file_count - 1], rounds);
    }
    if (stages) {
      print_timings(gpu);
    }
    clear_files();
    free(files);
    c99_gpu_close(g);
    gpu_close(gpu);
    return 0;
  }

  real_errors = dup(2);
  message_file = memfd_create("errors", 0);
  dup2(message_file, 2);
  if (list) {
    add_list(list, root, part, parts);
  }
  if (!part) {
    add_edges();
    add_long(1000);
    add_long(70000);
    add_random(randoms);
  }
  double start = now();
  for (size_t i = 0; i < file_count;) {
    i = compare_batch(gpu, g, i, (size_t)16 << 20);
  }
  /* One file at a time takes the other way through the reader's buffers. */
  size_t alone = file_count < 300 ? file_count : 300;
  for (size_t i = 0; i < alone; i++) {
    compare_batch(gpu, g, i, 1);
    compare_served(g, &files[i]);
  }
  printf("%zu texts, %zu bytes, %zu tokens, %zu pairs, %zu errors, %zu differences, "
         "%.1f s\n",
         total_files, total_bytes, total_tokens, total_pairs / 2, total_failures, wrong,
         (now() - start) / 1e3);
  clear_files();
  free(files);
  c99_gpu_close(g);
  gpu_close(gpu);
  return wrong != 0;
}
