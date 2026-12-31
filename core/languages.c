#include "language.h"
#include <string.h>

#include "language_registry.h"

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
    for (size_t k = 0; languages[i].endings[k]; k++) {
      if (same_ending(found, languages[i].endings[k], languages[i].any_case)) {
        return i;
      }
    }
  }
  return LANGUAGE_COUNT;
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
  return !strcmp(a, c_ending) || !strcmp(a, ".asm") ||
         (i != LANGUAGE_COUNT && languages[i].package &&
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
