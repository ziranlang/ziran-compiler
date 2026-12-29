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
} languages[] = {
    {"Go", {".go", NULL}, 0, GO},
    {"Java", {".java", NULL}, 0, JAVA},
    {"Kotlin", {".kt", ".kts"}, 0, KOTLIN},
    {"Lua", {".lua", NULL}, 0, LUA},
    {"Pascal Script", {".ps", ".script"}, 1, PASCALSCRIPT},
    {"Python", {".py", NULL}, 0, PYTHON},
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

const Language *language_of(const char *path) {
  const char *found = strrchr(path, '.');
  for (size_t i = 0; found && i < LANGUAGE_COUNT; i++) {
    for (size_t k = 0; k < 2 && languages[i].endings[k]; k++) {
      if (!same_ending(found, languages[i].endings[k], languages[i].any_case)) {
        continue;
      }
      if (!languages[i].language) {
        zx_error("%s: this compiler has no %s support", path, languages[i].name);
      }
      return languages[i].language;
    }
  }
  return NULL;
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
