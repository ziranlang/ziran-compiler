/* The languages of this compiler. A build defines ZIRAN_WITHOUT_<NAME> and leaves out
 * the folder frontends/<name> (tools/bootstrap.py). To add a language, add it here. */
#include "language.h"
#include <string.h>

#ifdef ZIRAN_WITHOUT_GO
#define GO NULL
#else
extern const Language go_language;
#define GO &go_language
#endif
#ifdef ZIRAN_WITHOUT_JAVA
#define JAVA NULL
#else
extern const Language java_language;
#define JAVA &java_language
#endif
#ifdef ZIRAN_WITHOUT_KOTLIN
#define KOTLIN NULL
#else
extern const Language kotlin_language;
#define KOTLIN &kotlin_language
#endif
#ifdef ZIRAN_WITHOUT_LUA
#define LUA NULL
#else
extern const Language lua_language;
#define LUA &lua_language
#endif
#ifdef ZIRAN_WITHOUT_PASCALSCRIPT
#define PASCALSCRIPT NULL
#else
extern const Language pascalscript_language;
#define PASCALSCRIPT &pascalscript_language
#endif
#ifdef ZIRAN_WITHOUT_PYTHON
#define PYTHON NULL
#else
extern const Language python_language;
#define PYTHON &python_language
#endif

static const struct {
  const char *name;
  const char *endings[2];
  int any_case; /* The endings are the same in capitals. */
  const Language *language;
  int package; /* The first ending accepts additional files of the same kind. */
} languages[] = {
    {"Go", {".go", NULL}, 0, GO, 1},
    {"Java", {".java", NULL}, 0, JAVA, 0},
    {"Kotlin", {".kt", ".kts"}, 0, KOTLIN, 1},
    {"Lua", {".lua", NULL}, 0, LUA, 0},
    {"Pascal Script", {".ps", ".script"}, 1, PASCALSCRIPT, 0},
    {"Python", {".py", NULL}, 0, PYTHON, 0},
};

enum { LANGUAGE_COUNT = sizeof languages / sizeof *languages };

static int same_ending(const char *found, const char *ending, int any_case) {
  for (; *found && *ending; found++, ending++) {
    int c = *found;
    if (any_case && c >= 'A' && c <= 'Z') {
      c += 'a' - 'A';
    }
    if (c != *ending) {
      return 0;
    }
  }
  return *found == *ending;
}

static size_t language_index(const char *found) {
  for (size_t i = 0; found && i < LANGUAGE_COUNT; i++) {
    for (size_t k = 0; k < 2 && languages[i].endings[k]; k++) {
      if (!same_ending(found, languages[i].endings[k], languages[i].any_case)) {
        continue;
      }
      return i;
    }
  }
  return LANGUAGE_COUNT;
}

/* C uses the built-in reader and supports multi-file packages. */
static const char c_ending[] = ".c";

/* The assembler shares the C99 reader and typed ZX lowering. */
int language_assembly(const char *suffix) {
  return suffix && (!strcmp(suffix, ".s") || !strcmp(suffix, ".asm"));
}

int language_extension(const char *suffix) {
  return language_assembly(suffix) ||
         (suffix &&
          (!strcmp(suffix, c_ending) || language_index(suffix) != LANGUAGE_COUNT));
}

int language_package_pair(const char *entry, const char *other) {
  const char *a = strrchr(entry, '.'), *b = strrchr(other, '.');
  if (!a || !b || strcmp(a, b)) {
    return 0;
  }
  size_t i = language_index(a);
  return !strcmp(a, c_ending) || (i != LANGUAGE_COUNT && languages[i].package &&
                                  !strcmp(a, languages[i].endings[0]));
}

const Language *language_of(const char *path) {
  size_t i = language_index(strrchr(path, '.'));
  if (i == LANGUAGE_COUNT) {
    return NULL;
  }
  if (!languages[i].language) {
    zx_error("%s: this compiler has no %s support", path, languages[i].name);
  }
  return languages[i].language;
}

void languages_finish(Arena *arena) {
  for (size_t i = 0; i < LANGUAGE_COUNT; i++) {
    if (languages[i].language && languages[i].language->finish) {
      languages[i].language->finish(arena);
    }
  }
}

void languages_wait(Arena *arena) {
  for (size_t i = 0; i < LANGUAGE_COUNT; i++) {
    if (languages[i].language && languages[i].language->wait) {
      languages[i].language->wait(arena);
    }
  }
}
