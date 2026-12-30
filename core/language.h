#ifndef ZIRAN_LANGUAGE_H
#define ZIRAN_LANGUAGE_H
#include "source.h"

/* Increment for incompatible frontend source changes. Rebuild against exact headers. */
#define ZIRAN_FRONTEND_CORE_CONTRACT 1

/* What shared code asks of a source language. Each language defines one record beside
 * its parser, and core/languages.c lists it. A build may leave any of them out.
 * TypeScript reads every other file, and C is part of the core. */
struct Language {
  /* Reads the file into a tree. FILES are the other files of one package. ENTRY is
   * nonzero for the first file of the program. */
  Node *(*parse)(Frontend *, Source *, const char **files, size_t count, int entry);
  /* A language with its own tree sets these two instead. */
  void (*read)(Frontend *, SourceModule *);
  void (*lower)(Frontend *, SourceModule *);
  /* Ends work that goes on beside the compiler: no more files, then wait for it. */
  void (*finish)(Arena *);
  void (*wait)(Arena *);
};
typedef struct Language Language;

/* The record for PATH, or NULL when TypeScript or C reads it. Stops with a message when
 * this build has no support for the language. */
const Language *language_of(const char *path);
/* Calls every record's finish, or its wait. */
void languages_finish(Arena *);
void languages_wait(Arena *);
#endif
