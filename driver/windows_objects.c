/* The C sources of a Windows program, compiled once and then kept.
 *
 * On Linux tools/compiler-cache.py does this. The key, the files and their locks follow
 * the same rules here, but a build on Windows needs no Python. Linux preprocesses every
 * source on every build to find out what it reads. Starting a program takes much longer
 * on Windows, so GCC lists the headers when it compiles a source, and later builds
 * compare those files.
 *
 * The cache holds, each written under another name first:
 *   SOURCE.inputs  the files that GCC read, and the places where it found none
 *   KEY.o          the object, whose key covers SOURCE and the contents of its inputs
 *   KEY.sha256     the checksum of that object, which also tells when it was last used
 *   HASH.h         the header of a build, under a name that only its text decides */
#ifdef _WIN32
#define _GNU_SOURCE
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include "windows_objects.h"
#include "../../platform/environment.h"
#include "../../platform/files.h"
#include "../../platform/process.h"
#include "../../zx/sha256.h"
#include "../core/source.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define CACHE_HIGH ((uint64_t)1 << 30)
#define CACHE_LOW (CACHE_HIGH / 4 * 3)
#define MINUTE_NS ((int64_t)60 * 1000000000)
/* GCC needs up to 245 MB for one source of Ziran. */
#define JOB_MEMORY ((uint64_t)512 << 20)
#define FREE_MEMORY ((uint64_t)1 << 30)

typedef struct {
  char *text;
  size_t length, capacity;
} Text;

/* A name in an #include, or in something that may become one. */
typedef struct {
  const char *name;

  enum { QUOTED, ANGLED, ANYWHERE, DEFINED } kind;
} Include;

typedef struct File {
  struct File *next;
  const char *path;
  HostFileInfo info;
  int present, scanned;
  /* An #include of a macro, and text that changes with the time of a build. */
  int macro, clock;
  char digest[65];
  Include *includes;
  size_t count;
} File;

typedef struct {
  const char *source;
  size_t position;
  uint64_t size;
  int uses_header, reused, status;
  /* What to link: a name in the cache, or the path of an object that isn't kept. */
  char *object;
  char *messages, *problem;
} Unit;

typedef struct {
  const WindowsBuild *plan;
  const char *header;
  /* The flags for GCC without the header. */
  const char **flags;
  size_t flag_count;
  char configuration[65];
  const char **folders;
  size_t folder_count, quote_count;
  int64_t started;
  Unit *units;
  size_t unit_count, next;
  /* Everything below, and next, belongs to whoever holds the lock. */
  pthread_mutex_t lock;
  Arena arena;
  File *files[4096];
} Build;

static void append(Text *text, const char *bytes, size_t length) {
  if (text->capacity - text->length <= length) {
    text->capacity = (text->capacity + length + 256) * 2;
    text->text = realloc(text->text, text->capacity);
    if (!text->text) {
      zx_error("out of memory");
    }
  }
  memcpy(text->text + text->length, bytes, length);
  text->text[text->length += length] = 0;
}

/* A text that lives as long as the build. */
static char *joined(Build *b, const char *start, const char *middle, const char *end) {
  size_t first = strlen(start), second = strlen(middle), third = strlen(end);
  pthread_mutex_lock(&b->lock);
  char *text = source_alloc(&b->arena, first + second + third + 1);
  pthread_mutex_unlock(&b->lock);
  memcpy(text, start, first);
  memcpy(text + first, middle, second);
  memcpy(text + first + second, end, third + 1);
  return text;
}

static char *read_file(const char *path, size_t *length) {
  FILE *file = host_fopen(path, "rb");
  if (!file) {
    return NULL;
  }
  Text text = {0};
  append(&text, "", 0);
  char block[65536];
  size_t n;
  while ((n = fread(block, 1, sizeof block, file))) {
    append(&text, block, n);
  }
  int failed = ferror(file);
  fclose(file);
  if (failed) {
    free(text.text);
    return NULL;
  }
  if (length) {
    *length = text.length;
  }
  return text.text;
}

/* A virus scanner can hold a new file for a moment, and Windows then refuses to move
 * it. Go and Cargo wait for that, too. */
static int move_file(const char *from, const char *to) {
  for (int tries = 0; host_rename(from, to); tries++) {
    if (errno != EACCES || tries == 40) {
      return -1;
    }
    Sleep(50);
  }
  return 0;
}

static int write_file(const char *path, const char *text, size_t length,
                      const char *temporary) {
  FILE *file = host_fopen(temporary, "wb");
  if (!file) {
    return -1;
  }
  int failed = fwrite(text, 1, length, file) != length;
  failed |= fclose(file) != 0;
  return failed ? -1 : move_file(temporary, path);
}

static int64_t now_ns(void) {
  FILETIME time;
  GetSystemTimeAsFileTime(&time);
  uint64_t ticks = (uint64_t)time.dwHighDateTime << 32 | time.dwLowDateTime;
  return (int64_t)((ticks - 116444736000000000ULL) * 100);
}

static void hash_text(ZxSha256 *hash, const char *text) {
  /* The end belongs to it, so that "ab" "c" and "a" "bc" differ. */
  zx_sha256_update(hash, text, strlen(text) + 1);
}

/* What the build knows about PATH. Files don't change for it once it has looked;
 * unchanged() finds out whether that was true. */
static File *file_at(Build *b, const char *path) {
  size_t slot = 2166136261u;
  for (const char *c = path; *c; c++) {
    slot = (slot ^ (unsigned char)*c) * 16777619u;
  }
  slot %= sizeof b->files / sizeof *b->files;
  pthread_mutex_lock(&b->lock);
  File *file = b->files[slot];
  while (file && strcmp(file->path, path)) {
    file = file->next;
  }
  if (!file) {
    file = source_alloc(&b->arena, sizeof *file);
    memset(file, 0, sizeof *file);
    file->path = source_text(&b->arena, path, strlen(path));
    file->present = !host_stat(path, 1, &file->info) && file->info.kind == HOST_FILE;
    file->next = b->files[slot];
    b->files[slot] = file;
  }
  pthread_mutex_unlock(&b->lock);
  return file;
}

static int space(char c) {
  return c == ' ' || c == '\t';
}

static int letter(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '_';
}

/* Read "name" or <name> at AT into the list. Returns 0 when neither is there. */
static int include_name(Build *b, File *file, const char *at, int anywhere,
                        size_t *capacity) {
  while (space(*at)) {
    at++;
  }
  char close = *at == '"' ? '"' : *at == '<' ? '>' : 0;
  size_t length = close ? strcspn(at + 1, close == '"' ? "\"\n" : ">\n") : 0;
  if (!length || at[1 + length] != close) {
    return 0;
  }
  if (file->count == *capacity) {
    *capacity = *capacity ? *capacity * 2 : 16;
    Include *grown = source_alloc(&b->arena, *capacity * sizeof *grown);
    if (file->count) {
      memcpy(grown, file->includes, file->count * sizeof *grown);
    }
    file->includes = grown;
  }
  file->includes[file->count++] =
      (Include){source_text(&b->arena, at + 1, length), anywhere       ? anywhere
                                                        : close == '"' ? QUOTED
                                                                       : ANGLED};
  return 1;
}

/* Find the headers that TEXT names. It also counts names in comments and in branches
 * for other systems: then a new file with that name compiles the source once more. */
static void scan(Build *b, File *file, const char *text) {
  size_t capacity = 0;
  for (const char *line = text; line; line = strchr(line, '\n')) {
    line += *line == '\n';
    while (space(*line)) {
      line++;
    }
    if (*line != '#') {
      continue;
    }
    line++;
    while (space(*line)) {
      line++;
    }
    if (!strncmp(line, "include", 7) || !strncmp(line, "import", 6)) {
      const char *name = line;
      while (letter(*name)) {
        name++;
      }
      int next = !strncmp(line, "include_next", 12);
      if (!include_name(b, file, name, next ? ANYWHERE : 0, &capacity)) {
        file->macro = 1;
      }
    } else if (!strncmp(line, "define", 6)) {
      const char *value = line + 6;
      while (space(*value)) {
        value++;
      }
      while (letter(*value)) {
        value++;
      }
      include_name(b, file, value, DEFINED, &capacity);
    }
  }
  for (const char *at = text; (at = strstr(at, "__has_")); at++) {
    if (strncmp(at, "__has_include", 13) && strncmp(at, "__has_embed", 11)) {
      continue;
    }
    const char *name = at;
    while (letter(*name)) {
      name++;
    }
    while (space(*name)) {
      name++;
    }
    if (*name == '(') {
      include_name(b, file, name + 1, ANYWHERE, &capacity);
    }
  }
  file->clock = strstr(text, "__DATE__") || strstr(text, "__TIME__") ||
                strstr(text, "__TIMESTAMP__");
}

/* The checksum of a file, and with NAMES also the headers it names. */
static int read_input(Build *b, File *file, int names) {
  pthread_mutex_lock(&b->lock);
  if (file->present && (!*file->digest || (names && !file->scanned))) {
    size_t length;
    char *text = read_file(file->path, &length);
    if (text) {
      if (!*file->digest) {
        zx_sha256_hex(text, length, file->digest);
      }
      if (names) {
        scan(b, file, text);
        file->scanned = 1;
      }
      free(text);
    } else {
      file->present = 0;
    }
  }
  int present = file->present;
  pthread_mutex_unlock(&b->lock);
  return present;
}

/* Whether GCC, which ran in the meantime, read the file that has our checksum. */
static int unchanged(Build *b, const File *file) {
  HostFileInfo info;
  return !host_stat(file->path, 1, &info) && info.kind == HOST_FILE &&
         info.size == file->info.size && info.changed_ns == file->info.changed_ns &&
         info.changed_ns <= b->started;
}

/* The key of an object. Returns 0 when an input is gone, or when a file is now in a
 * place where GCC would find it before the header it read. */
static int object_key(Build *b, const char *base, char *inputs, char key[65]) {
  ZxSha256 hash = zx_sha256_begin();
  hash_text(&hash, base);
  hash_text(&hash, inputs);
  for (char *line = inputs, *end; *line; line = end + 1) {
    end = strchr(line, '\n');
    if (!end || (*line != '+' && *line != '-')) {
      return 0;
    }
    *end = 0;
    File *file = file_at(b, line + 1);
    int fits = *line == '+' ? read_input(b, file, 0) : !file->present;
    if (fits && *line == '+') {
      hash_text(&hash, file->digest);
    }
    *end = '\n';
    if (!fits) {
      return 0;
    }
  }
  zx_sha256_finish(hash, key);
  return 1;
}

/* Take apart the rule "unit: FILE FILE" that GCC writes. */
static char **dependencies(char *rule, size_t *count) {
  char **files = NULL;
  size_t capacity = 0;
  *count = 0;
  char *in = strncmp(rule, "unit:", 5) ? rule + strlen(rule) : rule + 5;
  while (*in) {
    if (space(*in) || *in == '\r' || *in == '\n' ||
        (*in == '\\' && (in[1] == '\n' || in[1] == '\r'))) {
      in++;
      continue;
    }
    if (*count == capacity) {
      capacity = capacity ? capacity * 2 : 128;
      files = realloc(files, capacity * sizeof *files);
      if (!files) {
        zx_error("out of memory");
      }
    }
    char *out = in;
    files[(*count)++] = out;
    while (*in && !space(*in) && *in != '\r' && *in != '\n') {
      if ((*in == '\\' && (in[1] == ' ' || in[1] == '#')) ||
          (*in == '$' && in[1] == '$')) {
        in++;
      }
      *out++ = *in++;
    }
    in += *in != 0;
    *out = 0;
  }
  return files;
}

typedef struct {
  const File **files;
  size_t count, capacity;
} Set;

/* Returns 0 when FILE was already there. */
static int add(Set *set, const File *file) {
  if (set->count * 2 >= set->capacity) {
    Set grown = {.capacity = set->capacity ? set->capacity * 2 : 1024};
    grown.files = calloc(grown.capacity, sizeof *grown.files);
    if (!grown.files) {
      zx_error("out of memory");
    }
    for (size_t i = 0; i < set->capacity; i++) {
      if (set->files[i]) {
        add(&grown, set->files[i]);
      }
    }
    free(set->files);
    *set = grown;
  }
  size_t slot = ((uintptr_t)file >> 4) % set->capacity;
  while (set->files[slot] && set->files[slot] != file) {
    slot = (slot + 1) % set->capacity;
  }
  int added = !set->files[slot];
  set->files[slot] = file;
  set->count += added;
  return added;
}

/* Note each place where GCC looked for a header and found none, in its order: the
 * folder of the file that asks, the folders for "names", the folders for all. */
static void missing_places(Build *b, const File *file, const Include *include,
                           Set *seen, Text *inputs) {
  size_t own = strlen(file->path);
  while (own && file->path[own - 1] != '/' && file->path[own - 1] != '\\') {
    own--;
  }
  int absolute = host_absolute(include->name);
  int all = include->kind == ANYWHERE || include->kind == DEFINED;
  size_t i = include->kind == ANGLED && !absolute ? b->quote_count + 1 : 0;
  Text path = {0};
  for (; i <= (absolute ? 0 : b->folder_count); i++) {
    path.length = 0;
    if (i) {
      append(&path, b->folders[i - 1], strlen(b->folders[i - 1]));
      append(&path, "/", 1);
    } else if (!absolute) {
      append(&path, file->path, own);
    }
    append(&path, include->name, strlen(include->name));
    const File *place = file_at(b, path.text);
    if (!place->present && add(seen, place)) {
      append(inputs, "-", 1);
      append(inputs, path.text, path.length);
      append(inputs, "\n", 1);
    }
    if (place->present && !all) {
      break;
    }
  }
  free(path.text);
}

/* The inputs of a source that GCC has just compiled, or NULL when its object must not
 * be used again. */
static char *list_inputs(Build *b, char *rule) {
  size_t count;
  char **names = dependencies(rule, &count);
  Text inputs = {0};
  Set seen = {0};
  int keep = count != 0, macro = 0;
  for (size_t i = 0; keep && i < count; i++) {
    File *file = file_at(b, names[i]);
    keep = read_input(b, file, 1) && unchanged(b, file) && !file->clock;
    macro |= file->macro;
    if (add(&seen, file)) {
      append(&inputs, "+", 1);
      append(&inputs, names[i], strlen(names[i]));
      append(&inputs, "\n", 1);
    }
  }
  for (size_t i = 0; keep && i < count; i++) {
    const File *file = file_at(b, names[i]);
    for (size_t j = 0; j < file->count; j++) {
      if (file->includes[j].kind != DEFINED || macro) {
        missing_places(b, file, &file->includes[j], &seen, &inputs);
      }
    }
  }
  free(seen.files);
  free(names);
  if (!keep) {
    free(inputs.text);
    return NULL;
  }
  return inputs.text;
}

/* Run GCC in the folder of this build, with file names that need only ASCII there: its
 * assembler and linker don't know every script. */
static int run_gcc(Build *b, const char *const *argv, const char *directory,
                   const char *errors, char **output) {
  char *tmp = joined(b, "TMP=", b->plan->scratch, ""),
       *temp = joined(b, "TEMP=", b->plan->scratch, "");
  const char *environment[] = {tmp, temp, output ? "LC_ALL=C" : NULL,
                               "LANGUAGE=", NULL};
  ZiranProcess process = {.argv = argv,
                          .directory = directory,
                          .capture_output = output != NULL,
                          .error_path = errors,
                          .environment = environment};
  ZiranProcessResult result;
  if (ziran_process_run(&process, &result)) {
    return -1;
  }
  if (output) {
    *output = result.output;
  }
  return result.status;
}

/* GCC with the flags of this build and REST. */
static int run_with_flags(Build *b, const char *const *rest, size_t count,
                          const char *errors, char **output) {
  const char **argv = calloc(b->flag_count + count + 2, sizeof *argv);
  if (!argv) {
    zx_error("out of memory");
  }
  argv[0] = b->plan->arguments[0];
  if (b->flag_count) {
    memcpy(argv + 1, b->flags, b->flag_count * sizeof *argv);
  }
  memcpy(argv + 1 + b->flag_count, rest, count * sizeof *argv);
  int status = run_gcc(b, argv, b->plan->scratch, errors, output);
  free(argv);
  return status;
}

static char *cannot(Build *b, const char *what, const char *path) {
  int error = errno;
  return joined(b, joined(b, "cannot ", what, " "), path,
                joined(b, ": ", strerror(error), ""));
}

/* Compile into the folder of this build. Returns the rule with the files GCC read. */
static char *compile(Build *b, Unit *unit, const char *number) {
  const char *place = joined(b, b->plan->scratch, "/", number);
  const char *object = joined(b, number, ".o", ""), *list = joined(b, number, ".d", "");
  /* The header comes last, and only for the source that needs it. */
  const char *const rest[] = {"-MD",        "-MF", list,   "-MT",      "unit",   "-c",
                              unit->source, "-o",  object, "-include", b->header};
  size_t count = sizeof rest / sizeof *rest - (unit->uses_header && b->header ? 0 : 2);
  unit->status = run_with_flags(b, rest, count, place, NULL);
  if (unit->status < 0) {
    unit->problem = cannot(b, "start", b->plan->arguments[0]);
  }
  unit->messages = read_file(place, NULL);
  if (unit->status) {
    return NULL;
  }
  list = joined(b, place, ".d", "");
  char *rule = read_file(list, NULL);
  if (!rule) {
    unit->problem = cannot(b, "read", list);
  }
  return rule;
}

/* Whether the cache has the object of KEY and nothing damaged it. */
static int usable(Build *b, const char *key, int64_t *used) {
  const char *place = joined(b, b->plan->cache, "/", key);
  const char *receipt = joined(b, place, ".sha256", "");
  size_t length;
  HostFileInfo info;
  char *expected = read_file(receipt, NULL);
  char *bytes = expected ? read_file(joined(b, place, ".o", ""), &length) : NULL;
  int valid = 0;
  if (bytes) {
    char digest[65];
    zx_sha256_hex(bytes, length, digest);
    valid = !strcmp(digest, expected) && !host_stat(receipt, 1, &info);
    *used = info.changed_ns;
  }
  free(bytes);
  free(expected);
  return valid;
}

/* Keep a new object under its key. Without BUILT only the receipt gets a new date, so
 * that nothing removes its object as old. */
static int store(Build *b, const char *key, const char *built, const char *temporary) {
  const char *place = joined(b, b->plan->cache, "/", key);
  const char *object = joined(b, place, ".o", "");
  size_t length;
  char *bytes = read_file(built ? built : object, &length);
  if (!bytes) {
    return -1;
  }
  char digest[65];
  zx_sha256_hex(bytes, length, digest);
  free(bytes);
  if (built && move_file(built, object)) {
    return -1;
  }
  return write_file(joined(b, place, ".sha256", ""), digest, 64, temporary);
}

static void build_unit(Build *b, Unit *unit) {
  char base[65], key[65], number[32];
  ZxSha256 hash = zx_sha256_begin();
  hash_text(&hash, b->configuration);
  for (size_t i = 0; i < b->flag_count; i++) {
    hash_text(&hash, b->flags[i]);
  }
  hash_text(&hash, unit->uses_header && b->header ? b->header : "");
  hash_text(&hash, unit->source);
  zx_sha256_finish(hash, base);
  const char *source = joined(b, b->plan->cache, "/", base);
  const char *lock_path = joined(b, source, ".lock", "");
  const char *list = joined(b, source, ".inputs", "");
  /* Another build that compiles the same source finishes it for both. */
  HostLock *lock = host_lock(lock_path, 0, 1);
  if (!lock) {
    unit->problem = cannot(b, "lock", lock_path);
    return;
  }
  snprintf(number, sizeof number, "%zu", unit->position);
  const char *place = joined(b, b->plan->scratch, "/", number);
  const char *temporary = joined(b, place, ".new", "");
  int64_t used = 0;
  int failed = 0;
  char *inputs = read_file(list, NULL);
  unit->reused = inputs && object_key(b, base, inputs, key) && usable(b, key, &used);
  if (unit->reused) {
    unit->object = joined(b, key, ".o", "");
    failed = now_ns() - used > 30 * MINUTE_NS &&
             (store(b, key, NULL, temporary) ||
              write_file(list, inputs, strlen(inputs), temporary));
  } else {
    char *rule = compile(b, unit, number);
    free(inputs);
    inputs = rule ? list_inputs(b, rule) : NULL;
    free(rule);
    unit->object = joined(b, place, ".o", "");
    if (inputs && object_key(b, base, inputs, key)) {
      /* The list comes last: a build that stops before it leaves nothing that looks
       * complete. */
      failed = (!usable(b, key, &used) && store(b, key, unit->object, temporary)) ||
               write_file(list, inputs, strlen(inputs), temporary);
      unit->object = joined(b, key, ".o", "");
    }
  }
  if (failed) {
    unit->problem = cannot(b, "store an object in", b->plan->cache);
  }
  host_unlock(lock);
  free(inputs);
}

static void *work(void *data) {
  Build *b = data;
  for (;;) {
    pthread_mutex_lock(&b->lock);
    Unit *unit = b->next < b->unit_count ? &b->units[b->next++] : NULL;
    pthread_mutex_unlock(&b->lock);
    if (!unit) {
      return NULL;
    }
    build_unit(b, unit);
  }
}

static size_t job_count(size_t units) {
  DWORD_PTR own = 0, all;
  size_t jobs = 0;
  if (GetProcessAffinityMask(GetCurrentProcess(), &own, &all)) {
    for (; own; own &= own - 1) {
      jobs++;
    }
  }
  jobs = jobs > 1 ? jobs - 1 : 1;
  MEMORYSTATUSEX memory = {.dwLength = sizeof memory};
  if (GlobalMemoryStatusEx(&memory)) {
    uint64_t available = memory.ullAvailPhys < memory.ullAvailPageFile
                             ? memory.ullAvailPhys
                             : memory.ullAvailPageFile;
    uint64_t fit = available > FREE_MEMORY ? (available - FREE_MEMORY) / JOB_MEMORY : 0;
    jobs = fit < 1 ? 1 : fit < jobs ? (size_t)fit : jobs;
  }
  char *setting = host_environment("ZIRAN_BUILD_JOBS");
  if (setting && *setting) {
    char *end;
    unsigned long value = strtoul(setting, &end, 10);
    if (*end || !value || *setting < '1' || *setting > '9') {
      zx_error("ZIRAN_BUILD_JOBS must be a positive integer");
    }
    jobs = value < jobs ? value : jobs;
  }
  free(setting);
  return units < jobs ? units : jobs;
}

/* Ask GCC in which folders it looks for headers. Folders that don't exist aren't in the
 * answer, and variables like CPATH are. */
static void find_folders(Build *b) {
  const char *errors = joined(b, b->plan->scratch, "/folders", "");
  const char *const rest[] = {"-v", "-E", "-x", "c", "NUL"};
  char *output;
  int status = run_with_flags(b, rest, sizeof rest / sizeof *rest, errors, &output);
  if (status < 0) {
    zx_error("cannot start %s: %s", b->plan->arguments[0], strerror(errno));
  }
  char *text = read_file(errors, NULL);
  char *line = text ? strstr(text, "#include \"...\"") : NULL;
  if (status || !line) {
    zx_error("cannot ask %s for its header folders:\n%s", b->plan->arguments[0],
             text ? text : "");
  }
  free(output);
  size_t capacity = 0;
  for (char *end; *line && strncmp(line, "End of", 6); line = end) {
    end = line + strcspn(line, "\n");
    size_t length = end - line;
    end += *end != 0;
    while (length && (line[length - 1] == '\r' || space(line[length - 1]))) {
      length--;
    }
    if (*line == '#' && !strncmp(line, "#include <", 10)) {
      b->quote_count = b->folder_count;
    } else if (*line == ' ') {
      if (b->folder_count == capacity) {
        capacity = capacity ? capacity * 2 : 16;
        b->folders = realloc(b->folders, capacity * sizeof *b->folders);
        if (!b->folders) {
          zx_error("out of memory");
        }
      }
      b->folders[b->folder_count++] = source_text(&b->arena, line + 1, length - 1);
    }
  }
  free(text);
}

/* Everything besides the flags and the files that decides what an object looks like. */
static void configure(Build *b) {
  const char *cc = b->plan->arguments[0];
  ZxSha256 hash = zx_sha256_begin();
  hash_text(&hash, "windows-object-1");
  static const char *const parts[] = {NULL, "cc1", "as"};
  for (size_t i = 0; i < sizeof parts / sizeof *parts; i++) {
    char *answer = NULL;
    if (parts[i]) {
      const char *argv[] = {cc, joined(b, "-print-prog-name=", parts[i], ""), NULL};
      if (run_gcc(b, argv, b->plan->scratch, NULL, &answer)) {
        zx_error("cannot ask %s for its %s", cc, parts[i]);
      }
      answer[strcspn(answer, "\r\n")] = 0;
    }
    const char *name = answer ? answer : cc;
    char *path = host_find_program(name);
    File *file = path ? file_at(b, path) : NULL;
    if (!file || !read_input(b, file, 0)) {
      zx_error("cannot read %s, a part of the C compiler", name);
    }
    hash_text(&hash, file->path);
    hash_text(&hash, file->digest);
    free(path);
    free(answer);
  }
  static const char *const variables[] = {"GCC_EXEC_PREFIX", "COMPILER_PATH",
                                          "SOURCE_DATE_EPOCH", "GCC_COMPARE_DEBUG"};
  for (size_t i = 0; i < sizeof variables / sizeof *variables; i++) {
    char *value = host_environment(variables[i]);
    hash_text(&hash, value ? value : "");
    free(value);
  }
  for (size_t i = 0; i < b->folder_count; i++) {
    hash_text(&hash, i == b->quote_count ? "<>" : "\"\"");
    hash_text(&hash, b->folders[i]);
  }
  zx_sha256_finish(hash, b->configuration);
}

/* Every build writes its header into a new folder. Under a name that depends only on
 * the text, it stays the same file. */
static void keep_header(Build *b) {
  size_t length;
  char *text = read_file(b->plan->header, &length);
  if (!text) {
    zx_error("cannot read %s", b->plan->header);
  }
  char digest[65];
  zx_sha256_hex(text, length, digest);
  char *place = joined(b, b->plan->cache, "/", digest);
  char *path = joined(b, place, ".h", ""), *lock_path = joined(b, place, ".lock", "");
  HostLock *lock = host_lock(lock_path, 0, 1);
  if (!lock) {
    zx_error("cannot lock %s: %s", lock_path, strerror(errno));
  }
  size_t kept_length;
  char *kept = read_file(path, &kept_length);
  if (!kept || kept_length != length || memcmp(kept, text, length)) {
    if (write_file(path, text, length,
                   joined(b, b->plan->scratch, "/header.new", ""))) {
      zx_error("cannot write %s: %s", path, strerror(errno));
    }
  }
  host_unlock(lock);
  b->header = path;
  free(kept);
  free(text);
}

typedef struct {
  char *name;
  int64_t used;
  uint64_t size;
} Kept;

static int by_age(const void *a, const void *b) {
  int64_t x = ((const Kept *)a)->used, y = ((const Kept *)b)->used;
  return (x > y) - (x < y);
}

/* Above the limit, remove what hasn't been used for the longest time. Another build may
 * be linking whatever was used in the last hour. */
static void remove_old(Build *b, uint64_t high, uint64_t low, int64_t busy_ns) {
  const char *cache = b->plan->cache;
  char **names;
  int count = host_list(cache, &names);
  if (count < 0) {
    return;
  }
  Kept *kept = calloc((size_t)count + 1, sizeof *kept);
  uint64_t total = 0;
  size_t n = 0;
  for (int i = 0; i < count; i++) {
    const char *suffix = strrchr(names[i], '.');
    HostFileInfo info;
    const char *path = joined(b, cache, "/", names[i]);
    if (kept && suffix && strcmp(suffix, ".lock") && strcmp(suffix, ".h") &&
        !host_stat(path, 0, &info) && info.kind == HOST_FILE) {
      kept[n++] = (Kept){names[i], info.changed_ns, info.size};
      total += info.size;
    } else {
      free(names[i]);
    }
  }
  free(names);
  if (total > high) {
    /* The names come sorted: an object, then the receipt that knows its last use. */
    for (size_t i = 0; i + 1 < n; i++) {
      if (!strncmp(kept[i].name, kept[i + 1].name, 65) &&
          kept[i].used < kept[i + 1].used) {
        kept[i].used = kept[i + 1].used;
      }
    }
    qsort(kept, n, sizeof *kept, by_age);
    int64_t recent = now_ns() - busy_ns;
    for (size_t i = 0; i < n && total > low && kept[i].used < recent; i++) {
      if (!host_unlink(joined(b, cache, "/", kept[i].name))) {
        total -= kept[i].size;
      }
    }
  }
  for (size_t i = 0; i < n; i++) {
    free(kept[i].name);
  }
  free(kept);
}

static int by_size(const void *a, const void *b) {
  uint64_t x = ((const Unit *)a)->size, y = ((const Unit *)b)->size;
  return (x < y) - (x > y);
}

static int by_position(const void *a, const void *b) {
  size_t x = ((const Unit *)a)->position, y = ((const Unit *)b)->position;
  return (x > y) - (x < y);
}

/* Split the call into the flags for GCC and its sources, like the cache on Linux. */
static void split_call(Build *b) {
  static const char *const pairs[] = {
      "-I",        "-iquote",   "-isystem", "-include", "-idirafter", "-imacros",
      "-isysroot", "--sysroot", "-D",       "-U",       "-B",         "-Xpreprocessor"};
  static const char *const link_pairs[] = {"-o", "-L", "-l", "-Xlinker"};
  static const char *const link_only[] = {"-static", "-shared", "-s", "-mwindows"};
  const WindowsBuild *plan = b->plan;
  b->flags = calloc(plan->count + 1, sizeof *b->flags);
  b->units = calloc(plan->count + 1, sizeof *b->units);
  if (!b->flags || !b->units) {
    zx_error("out of memory");
  }
  for (size_t i = 1; i < plan->count; i++) {
    const char *argument = plan->arguments[i];
    size_t length = strlen(argument);
    int pair = 0, skipped = 0;
    for (size_t j = 0; j < sizeof pairs / sizeof *pairs; j++) {
      pair |= !strcmp(argument, pairs[j]);
    }
    for (size_t j = 0; j < sizeof link_pairs / sizeof *link_pairs; j++) {
      skipped |= !strcmp(argument, link_pairs[j]);
    }
    if (pair && i + 1 < plan->count) {
      if (!strcmp(argument, "-include") && plan->header &&
          !strcmp(plan->arguments[i + 1], plan->header)) {
        keep_header(b);
      } else {
        b->flags[b->flag_count++] = argument;
        b->flags[b->flag_count++] = plan->arguments[i + 1];
      }
      i++;
      continue;
    }
    if (skipped) {
      i++;
      continue;
    }
    if (*argument != '-') {
      if (length > 2 && !strcmp(argument + length - 2, ".c")) {
        HostFileInfo info;
        b->units[b->unit_count++] =
            (Unit){.source = argument,
                   .position = i,
                   .size = host_stat(argument, 1, &info) ? 0 : info.size,
                   .uses_header =
                       !plan->header_source || !strcmp(argument, plan->header_source)};
      }
      continue;
    }
    for (size_t j = 0; j < sizeof link_only / sizeof *link_only; j++) {
      skipped |= !strcmp(argument, link_only[j]);
    }
    if (!skipped && strncmp(argument, "-Wl,", 4) && strncmp(argument, "-l", 2) &&
        strncmp(argument, "-L", 2)) {
      b->flags[b->flag_count++] = argument;
    }
  }
}

/* What GCC said about the sources, in the order of the call, however long each took. */
static void report(Build *b) {
  const char *problem = NULL;
  int status = 0;
  for (size_t i = 0; i < b->unit_count; i++) {
    const Unit *unit = &b->units[i];
    for (const char *c = unit->messages ? unit->messages : ""; *c; c++) {
      if (*c != '\r') {
        fputc(*c, stderr);
      }
    }
    if (!problem && !status) {
      problem = unit->problem;
      status = unit->status;
    }
  }
  if (problem) {
    zx_error("%s", problem);
  }
  if (status) {
    zx_error("%s exited with status %d", b->plan->arguments[0], status);
  }
}

static void link_program(Build *b) {
  const char **argv = calloc(b->plan->count + 1, sizeof *argv);
  if (!argv) {
    zx_error("out of memory");
  }
  memcpy(argv, b->plan->arguments, b->plan->count * sizeof *argv);
  for (size_t i = 0; i < b->unit_count; i++) {
    argv[b->units[i].position] = b->units[i].object;
  }
  /* A command line on Windows ends at 32767 characters, so the objects go without
   * their folder. */
  int status = run_gcc(b, argv, b->plan->cache, NULL, NULL);
  if (status < 0) {
    zx_error("cannot start %s: %s", argv[0], strerror(errno));
  }
  if (status) {
    zx_error("%s exited with status %d", argv[0], status);
  }
  free(argv);
}

void windows_objects_build(const WindowsBuild *plan) {
  Build *b = calloc(1, sizeof *b);
  if (!b || pthread_mutex_init(&b->lock, NULL)) {
    zx_error("out of memory");
  }
  int64_t begun = now_ns();
  b->plan = plan;
  if (host_mkdirs(plan->cache)) {
    zx_error("cannot create %s: %s", plan->cache, strerror(errno));
  }
  split_call(b);
  /* The time of a new file, because the clock of the files can differ from ours. */
  const char *start = joined(b, plan->scratch, "/started", "");
  HostFileInfo stamp;
  if (write_file(start, "", 0, joined(b, start, ".new", "")) ||
      host_stat(start, 1, &stamp)) {
    zx_error("cannot write %s: %s", start, strerror(errno));
  }
  b->started = stamp.changed_ns;
  find_folders(b);
  configure(b);
  /* The longest sources first, so that no single one is left over at the end. */
  qsort(b->units, b->unit_count, sizeof *b->units, by_size);
  size_t jobs = job_count(b->unit_count), running = 0;
  pthread_t *threads = calloc(jobs + 1, sizeof *threads);
  if (!threads) {
    zx_error("out of memory");
  }
  while (running + 1 < jobs && !pthread_create(&threads[running], NULL, work, b)) {
    running++;
  }
  work(b);
  for (size_t i = 0; i < running; i++) {
    pthread_join(threads[i], NULL);
  }
  free(threads);
  qsort(b->units, b->unit_count, sizeof *b->units, by_position);
  report(b);
  int64_t compiled = now_ns();
  link_program(b);
  size_t reused = 0;
  for (size_t i = 0; i < b->unit_count; i++) {
    reused += b->units[i].reused;
  }
  if (reused < b->unit_count) {
    remove_old(b, CACHE_HIGH, CACHE_LOW, 60 * MINUTE_NS);
  }
  char *timings = host_environment("ZIRAN_BUILD_TIMINGS");
  if (timings && !strcmp(timings, "1")) {
    fprintf(stderr,
            "native-build: units=%zu reused=%zu jobs=%zu compile=%.3fs link=%.3fs\n",
            b->unit_count, reused, running + 1, (double)(compiled - begun) / 1e9,
            (double)(now_ns() - compiled) / 1e9);
  }
  free(timings);
  for (size_t i = 0; i < b->unit_count; i++) {
    free(b->units[i].messages);
  }
  free(b->units);
  free(b->flags);
  free(b->folders);
  source_free(&b->arena);
  pthread_mutex_destroy(&b->lock);
  free(b);
}
#endif
