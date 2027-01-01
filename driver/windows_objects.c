/* The C sources of a Windows program, compiled once and then kept.
 *
 * On Linux tools/compiler-cache.py does this. The objects, their places and locks
 * follow the same rules here, but a build on Windows needs no Python. Linux
 * preprocesses every source on every build to find out what it reads. Starting a
 * program takes much longer on Windows, so GCC lists the headers when it reads a
 * source, and later builds compare those files.
 *
 * An object lies in the build folder of the module that owns its source. A new one
 * replaces it. The note beside it, NAME.o.from, holds
 *   KEY TEXT SIZE TIME   the keys of the inputs and of the preprocessed text, the
 * object SOURCE +FILE, -FILE         the files that GCC read, and the places where it
 * found none Programs pass different flags. Then KEY differs, but mostly not TEXT. */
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
  /* Its name in the folder of this build, without and with that folder. */
  const char *number, *place;
  uint64_t size;
  int uses_header, reused, status;
  /* Where the object stays. */
  const char *object;
  Text messages;
  char *problem;
} Unit;

typedef struct {
  const WindowsBuild *plan;
  const char *header;
  /* The flags for GCC without the header, and those that matter for preprocessed text.
   */
  const char **flags, **code_flags;
  size_t flag_count, code_flag_count;
  /* The compiler, and the compiler with the folders for headers. */
  char tools[65], configuration[65];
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

/* GCC with FLAGS and REST. */
static int run_with_flags(Build *b, const char *const *flags, size_t flag_count,
                          const char *const *rest, size_t count, const char *errors,
                          char **output) {
  const char **argv = calloc(flag_count + count + 2, sizeof *argv);
  if (!argv) {
    zx_error("out of memory");
  }
  argv[0] = b->plan->arguments[0];
  if (flag_count) {
    memcpy(argv + 1, flags, flag_count * sizeof *argv);
  }
  memcpy(argv + 1 + flag_count, rest, count * sizeof *argv);
  int status = run_gcc(b, argv, b->plan->scratch, errors, output);
  free(argv);
  return status;
}

static char *cannot(Build *b, const char *what, const char *path) {
  int error = errno;
  return joined(b, joined(b, "cannot ", what, " "), path,
                joined(b, ": ", strerror(error), ""));
}

/* One step of GCC for UNIT, whose messages are kept. Returns 0 when it failed. */
static int step(Build *b, Unit *unit, const char *const *flags, size_t flag_count,
                const char *const *rest, size_t count) {
  const char *errors = joined(b, unit->place, ".err", "");
  unit->status = run_with_flags(b, flags, flag_count, rest, count, errors, NULL);
  if (unit->status < 0) {
    unit->problem = cannot(b, "start", b->plan->arguments[0]);
  }
  char *messages = read_file(errors, NULL);
  append(&unit->messages, messages ? messages : "", messages ? strlen(messages) : 0);
  free(messages);
  return !unit->status;
}

/* Preprocess into the folder of this build. Returns the rule with the files GCC read,
 * and the key of the text. */
static char *preprocess(Build *b, Unit *unit, char key[65]) {
  const char *number = unit->number;
  const char *text = joined(b, number, ".i", ""), *list = joined(b, number, ".d", "");
  /* Comments can allow a case to fall through. The header comes last, and only for the
   * source that needs it. */
  const char *const rest[] = {"-E", "-CC", "-MD",      "-MF",
                              list, "-MT", "unit",     unit->source,
                              "-o", text,  "-include", b->header};
  size_t count = sizeof rest / sizeof *rest - (unit->uses_header && b->header ? 0 : 2);
  if (!step(b, unit, b->flags, b->flag_count, rest, count)) {
    return NULL;
  }
  size_t length;
  char *rule = read_file(joined(b, unit->place, ".d", ""), NULL);
  char *bytes = read_file(joined(b, unit->place, ".i", ""), &length);
  if (!rule || !bytes) {
    unit->problem = cannot(b, "read what GCC wrote into", b->plan->scratch);
    free(rule);
    free(bytes);
    return NULL;
  }
  ZxSha256 hash = zx_sha256_begin();
  hash_text(&hash, b->tools);
  for (size_t i = 0; i < b->code_flag_count; i++) {
    hash_text(&hash, b->code_flags[i]);
  }
  zx_sha256_update(&hash, bytes, length);
  zx_sha256_finish(hash, key);
  free(bytes);
  return rule;
}

static int object_state(const char *object, char state[64]) {
  HostFileInfo info;
  if (host_stat(object, 1, &info) || info.kind != HOST_FILE || !info.size) {
    return 0;
  }
  snprintf(state, 64, "%llu %lld", (unsigned long long)info.size,
           (long long)info.changed_ns);
  return 1;
}

/* Write the note for the object in its place. INPUTS is NULL when a file changed while
 * GCC ran: then only the text can tell whether the object is still right. */
static int write_note(Build *b, const Unit *unit, const char *base, const char *text,
                      char *inputs) {
  char key[65] = "-", state[64];
  if (!object_state(unit->object, state)) {
    return -1;
  }
  if (inputs && !object_key(b, base, inputs, key)) {
    strcpy(key, "-");
  }
  Text note = {0};
  const char *const parts[] = {
      key, " ", text, " ", state, "\n", unit->source, "\n", inputs ? inputs : ""};
  for (size_t i = 0; i < sizeof parts / sizeof *parts; i++) {
    append(&note, parts[i], strlen(parts[i]));
  }
  const char *path = joined(b, unit->object, ".from", "");
  int failed = write_file(path, note.text, note.length, joined(b, path, ".new", ""));
  free(note.text);
  return failed;
}

/* Put the object for the linker at PLACE.o in the folder of this build. */
static void build_unit(Build *b, Unit *unit) {
  char base[65], key[65], text[65], state[64];
  ZxSha256 hash = zx_sha256_begin();
  hash_text(&hash, b->configuration);
  for (size_t i = 0; i < b->flag_count; i++) {
    hash_text(&hash, b->flags[i]);
  }
  hash_text(&hash, unit->uses_header && b->header ? b->header : "");
  hash_text(&hash, unit->source);
  zx_sha256_finish(hash, base);
  const char *built = joined(b, unit->place, ".o", "");
  char *note = read_file(joined(b, unit->object, ".from", ""), NULL);
  /* The note is for this object when it tells the same size and time. */
  char *line = note ? strchr(note, '\n') : NULL;
  char *inputs = line ? strchr(line + 1, '\n') : NULL;
  char *old_text = inputs ? strchr(note, ' ') : NULL;
  char *old_state = old_text ? strchr(old_text + 1, ' ') : NULL;
  int whole = 0;
  if (old_state && old_state < line && object_state(unit->object, state)) {
    *line = *inputs++ = *old_text++ = *old_state++ = 0;
    whole = !strcmp(old_state, state);
  }
  unit->reused = whole && object_key(b, base, inputs, key) && !strcmp(note, key);
  int failed = 0;
  if (!unit->reused) {
    char *rule = preprocess(b, unit, text);
    if (!rule) {
      free(note);
      return;
    }
    unit->reused = whole && !strcmp(old_text, text);
    if (!unit->reused) {
      const char *const rest[] = {"-c",         "-x",
                                  "cpp-output", joined(b, unit->number, ".i", ""),
                                  "-o",         joined(b, unit->number, ".o", "")};
      const char *staged = joined(b, unit->object, ".new", "");
      if (!step(b, unit, b->code_flags, b->code_flag_count, rest,
                sizeof rest / sizeof *rest)) {
        free(rule);
        free(note);
        return;
      }
      failed = host_copy(built, staged, 0) || move_file(staged, unit->object);
    }
    char *list = list_inputs(b, rule);
    failed = failed || write_note(b, unit, base, text, list);
    free(list);
    free(rule);
  }
  /* Link a copy. Another build may replace the object, and the linker doesn't know the
   * script of every folder. */
  if (unit->reused && !failed) {
    failed = host_copy(unit->object, built, 0);
  }
  if (failed) {
    unit->problem = cannot(b, "keep the object", unit->object);
  }
  free(note);
}

/* Remove the objects in FOLDER whose sources are gone. */
static void remove_orphans(Build *b, const char *folder) {
  static const char suffix[] = ".o.from";
  char **names;
  int count = host_list(folder, &names);
  for (int i = 0; i < count; i++) {
    size_t length = strlen(names[i]);
    if (length >= sizeof suffix &&
        !strcmp(names[i] + length - sizeof suffix + 1, suffix)) {
      char *path = joined(b, folder, "/", names[i]), *note = read_file(path, NULL);
      char *source = note ? strchr(note, '\n') : NULL,
           *end = source ? strchr(source + 1, '\n') : NULL;
      if (end) {
        *end = 0;
        path[strlen(path) - strlen(".from")] = 0;
        int used = 0;
        for (size_t j = 0; j < b->unit_count; j++) {
          used |= !strcmp(b->units[j].object, path);
        }
        if (!used && !host_exists(source + 1)) {
          host_unlink(path);
          host_unlink(joined(b, path, ".from", ""));
        }
      }
      free(note);
    }
    free(names[i]);
  }
  if (count >= 0) {
    free(names);
  }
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
  int status = run_with_flags(b, b->flags, b->flag_count, rest,
                              sizeof rest / sizeof *rest, errors, &output);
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
  hash_text(&hash, "windows-object-2");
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
  zx_sha256_finish(hash, b->tools);
  hash = zx_sha256_begin();
  hash_text(&hash, b->tools);
  for (size_t i = 0; i < b->folder_count; i++) {
    hash_text(&hash, i == b->quote_count ? "<>" : "\"\"");
    hash_text(&hash, b->folders[i]);
  }
  zx_sha256_finish(hash, b->configuration);
}

/* Every build writes its header into a new folder. The one that stays is replaced only
 * by another text, so that its source needs no compiler. */
static void keep_header(Build *b) {
  size_t length, kept_length;
  const char *path = b->plan->kept_header;
  char *text = read_file(b->plan->header, &length);
  char *kept = read_file(path, &kept_length);
  if (!text) {
    zx_error("cannot read %s", b->plan->header);
  }
  if (!kept || kept_length != length || memcmp(kept, text, length)) {
    if (write_file(path, text, length, joined(b, path, ".new", ""))) {
      zx_error("cannot write %s: %s", path, strerror(errno));
    }
  }
  free(kept);
  free(text);
}

static int by_name(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

/* The folders that this build changes, each once. Every build locks them in the same
 * order. */
static char **find_places(Build *b, size_t *count) {
  char **folders = calloc(b->unit_count + 2, sizeof *folders);
  if (!folders) {
    zx_error("out of memory");
  }
  size_t n = 0;
  for (size_t i = 0; i < b->unit_count; i++) {
    folders[n++] = joined(b, b->units[i].object, "", "");
  }
  if (b->header) {
    folders[n++] = joined(b, b->header, "", "");
  }
  for (size_t i = 0; i < n; i++) {
    host_parent(folders[i]);
  }
  qsort(folders, n, sizeof *folders, by_name);
  *count = 0;
  for (size_t i = 0; i < n; i++) {
    if (!*count || strcmp(folders[*count - 1], folders[i])) {
      folders[(*count)++] = folders[i];
    }
  }
  return folders;
}

static int by_size(const void *a, const void *b) {
  uint64_t x = ((const Unit *)a)->size, y = ((const Unit *)b)->size;
  return (x < y) - (x > y);
}

static int by_position(const void *a, const void *b) {
  size_t x = ((const Unit *)a)->position, y = ((const Unit *)b)->position;
  return (x > y) - (x < y);
}

/* Add a flag, and its value when that is another argument. Everything that has its
 * effect in the preprocessed text is left out of the flags for that text. */
static void add_flag(Build *b, const char *const *flag, size_t count) {
  static const char *const code_pairs[] = {"-isysroot", "--sysroot", "-B"};
  static const char *const text_flags[] = {"-I",   "-D",       "-U",
                                           "-Wp,", "-include", "-imacros"};
  int code = count == 1 && strcmp(*flag, "-pthread");
  for (size_t i = 0; i < sizeof code_pairs / sizeof *code_pairs; i++) {
    code |= count == 2 && !strcmp(*flag, code_pairs[i]);
  }
  for (size_t i = 0; i < sizeof text_flags / sizeof *text_flags; i++) {
    code &= strncmp(*flag, text_flags[i], strlen(text_flags[i])) != 0;
  }
  for (size_t i = 0; i < count; i++) {
    b->flags[b->flag_count++] = flag[i];
    if (code) {
      b->code_flags[b->code_flag_count++] = flag[i];
    }
  }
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
  b->code_flags = calloc(plan->count + 1, sizeof *b->code_flags);
  b->units = calloc(plan->count + 1, sizeof *b->units);
  if (!b->flags || !b->code_flags || !b->units) {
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
        b->header = plan->kept_header;
      } else {
        add_flag(b, &plan->arguments[i], 2);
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
        char number[32];
        snprintf(number, sizeof number, "%zu", i);
        b->units[b->unit_count++] =
            (Unit){.source = argument,
                   .position = i,
                   .number = joined(b, number, "", ""),
                   .place = joined(b, plan->scratch, "/", number),
                   .object = plan->objects[i],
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
      add_flag(b, &plan->arguments[i], 1);
    }
  }
}

/* What GCC said about the sources, in the order of the call, however long each took. */
static void report(Build *b) {
  const char *problem = NULL;
  int status = 0;
  for (size_t i = 0; i < b->unit_count; i++) {
    const Unit *unit = &b->units[i];
    for (const char *c = unit->messages.text ? unit->messages.text : ""; *c; c++) {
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
    argv[b->units[i].position] = joined(b, b->units[i].number, ".o", "");
  }
  /* A command line on Windows ends at 32767 characters, so the objects go without
   * their folder. */
  int status = run_gcc(b, argv, b->plan->scratch, NULL, NULL);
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
  split_call(b);
  /* Another build of the same modules finishes them for both. */
  size_t places;
  char **folders = find_places(b, &places);
  HostLock **locks = calloc(places + 1, sizeof *locks);
  for (size_t i = 0; locks && i < places; i++) {
    locks[i] = host_lock(folders[i], 1, 1);
    if (!locks[i]) {
      zx_error("cannot lock build folder %s: %s", folders[i], strerror(errno));
    }
  }
  if (!locks) {
    zx_error("out of memory");
  }
  if (b->header) {
    keep_header(b);
  }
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
  size_t reused = 0;
  for (size_t i = 0; i < b->unit_count; i++) {
    reused += b->units[i].reused;
  }
  for (size_t i = 0; i < places; i++) {
    if (reused < b->unit_count) {
      remove_orphans(b, folders[i]);
    }
    host_unlock(locks[i]);
  }
  free(locks);
  free(folders);
  qsort(b->units, b->unit_count, sizeof *b->units, by_position);
  report(b);
  int64_t compiled = now_ns();
  link_program(b);
  char *timings = host_environment("ZIRAN_BUILD_TIMINGS");
  if (timings && !strcmp(timings, "1")) {
    fprintf(stderr,
            "native-build: units=%zu reused=%zu jobs=%zu compile=%.3fs link=%.3fs\n",
            b->unit_count, reused, running + 1, (double)(compiled - begun) / 1e9,
            (double)(now_ns() - compiled) / 1e9);
  }
  free(timings);
  for (size_t i = 0; i < b->unit_count; i++) {
    free(b->units[i].messages.text);
  }
  free(b->units);
  free(b->flags);
  free(b->code_flags);
  free(b->folders);
  source_free(&b->arena);
  pthread_mutex_destroy(&b->lock);
  free(b);
}
#endif
