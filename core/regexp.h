#ifndef ZIRAN_COMPILER_REGEXP_H
#define ZIRAN_COMPILER_REGEXP_H

/* The parts of ziran/javascript/regexp that a program links only when it can
 * reach them. An installer runs when the program makes RegExp objects and asks
 * for one of its parts, by a name in live code or by an export it reads. */
enum {
  REGEXP_EXEC = 1,
  REGEXP_TEST = 2,
  REGEXP_SOURCE = 4,
  REGEXP_FLAGS = 8,
  REGEXP_MATCH = 16,
  REGEXP_MATCH_ALL = 32,
  REGEXP_REPLACE = 64,
  REGEXP_SEARCH = 128,
  REGEXP_SPLIT = 256,
  REGEXP_GROUPS = 512, /* Objects of named groups. */
  REGEXP_CONSTRUCTOR = 1024,
  REGEXP_TRANSLATOR = 2048, /* Patterns made while the program runs. */
  REGEXP_OBJECTS = 4096,
  REGEXP_TEXT = 8192, /* toString. */
  REGEXP_ALL = 16383,
  REGEXP_BASE = 16384, /* What every other part and each string method needs. */
  REGEXP_HOST = 32768  /* flags for a browser's own matchAll and replaceAll. */
};

static const struct {
  const char *name;
  unsigned parts;
} regexp_names[] = {{"exec", REGEXP_EXEC},
                    {"test", REGEXP_TEST},
                    {"compile", REGEXP_TRANSLATOR},
                    {"source", REGEXP_SOURCE},
                    {"flags", REGEXP_FLAGS},
                    {"hasIndices", REGEXP_FLAGS},
                    {"global", REGEXP_FLAGS},
                    {"ignoreCase", REGEXP_FLAGS},
                    {"multiline", REGEXP_FLAGS},
                    {"dotAll", REGEXP_FLAGS},
                    {"unicode", REGEXP_FLAGS},
                    {"unicodeSets", REGEXP_FLAGS},
                    {"sticky", REGEXP_FLAGS},
                    {"toString", REGEXP_TEXT},
                    {"match", REGEXP_MATCH},
                    {"matchAll", REGEXP_MATCH_ALL | REGEXP_HOST},
                    {"replace", REGEXP_REPLACE},
                    {"replaceAll", REGEXP_REPLACE | REGEXP_HOST},
                    {"search", REGEXP_SEARCH},
                    {"split", REGEXP_SPLIT},
                    {"constructor", REGEXP_CONSTRUCTOR | REGEXP_TRANSLATOR},
                    /* The host reads the patterns that these copy. */
                    {"postMessage", REGEXP_SOURCE | REGEXP_FLAGS},
                    {"pushState", REGEXP_SOURCE | REGEXP_FLAGS},
                    {"replaceState", REGEXP_SOURCE | REGEXP_FLAGS}};

static const struct {
  const char *name;
  unsigned parts;
} regexp_exports[] = {{"literalRegExp", REGEXP_OBJECTS},
                      {"newRegExp", REGEXP_OBJECTS | REGEXP_TRANSLATOR},
                      {"getRegExp", REGEXP_ALL}};

static const struct {
  const char *name;
  unsigned parts;
} regexp_installers[] = {
    {"installGroups", REGEXP_GROUPS | REGEXP_MATCH_ALL | REGEXP_TRANSLATOR},
    {"installConstructor", REGEXP_CONSTRUCTOR},
    {"installText", REGEXP_TEXT},
    {"installExec", REGEXP_EXEC},
    {"installFlags", REGEXP_FLAGS},
    {"installHostFlags", REGEXP_HOST},
    {"installSource", REGEXP_SOURCE},
    {"installTest", REGEXP_TEST},
    {"installMatch", REGEXP_MATCH},
    {"installMatchAll", REGEXP_MATCH_ALL},
    {"installReplace", REGEXP_REPLACE},
    {"installSearch", REGEXP_SEARCH},
    {"installSplit", REGEXP_SPLIT},
    {"installTranslator", REGEXP_TRANSLATOR}};

enum {
  REGEXP_NAMES = sizeof regexp_names / sizeof *regexp_names,
  REGEXP_EXPORTS = sizeof regexp_exports / sizeof *regexp_exports,
  REGEXP_INSTALLERS = sizeof regexp_installers / sizeof *regexp_installers
};

#endif
