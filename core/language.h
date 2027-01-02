#ifndef ZIRAN_LANGUAGE_H
#define ZIRAN_LANGUAGE_H
#include "source.h"

/* Increment for incompatible frontend source changes. Rebuild against exact headers. */
#define ZIRAN_FRONTEND_CORE_CONTRACT 2

/* A direct run can reuse a standalone image when its source snapshot and
 * every input retained by the frontend still match. */
typedef struct ScriptCache {
  Source source;
  const char *compiler_root;
  const char *file; /* Where the image stays. */
  char *inputs;
  size_t length;
  const struct Language *language;
} ScriptCache;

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
  /* A separately loadable copy has its own identity and initialization. */
  int (*file_only)(Frontend *);
  /* Ends work that goes on beside the compiler: no more files, then wait for it. */
  void (*finish)(Arena *);
  void (*wait)(Arena *);
  /* Compatibility modules that generated expressions may import on demand.
   * A null list permits none. Lists end at a null entry. */
  const char *const *libraries;
  const char *await_library; /* Optional module exporting awaitable(value). */
  /* Optional prelink variant for a package path relative to package://. */
  const char *(*record_prefix)(const char *path);
  /* Select the layout for the first libraries in discovery order. */
  const char *(*record_layout)(const char *first, const char *second);
  CompilerImage (*read_script)(ScriptCache *);
  int (*script_inputs)(Frontend *, ScriptCache *);
  void (*write_script)(ScriptCache *, CompilerImage);
  /* Generated Reflect.apply calls always pass an argument array. */
  unsigned apply_array : 1;
  unsigned ieee_power : 1;
  unsigned trace_source : 1;
  unsigned replace_binary_classes : 1;
  unsigned prototype_methods : 1;
  unsigned nonnull_primitives : 1;
  unsigned fixed_methods : 1;      /* Nothing can replace a method or a class. */
  unsigned nan_unit_power : 1;     /* (+/-1) raised to a nonfinite exponent. */
  unsigned private_prototypes : 1; /* Computed reads exclude wrapper methods. */
  unsigned private_patterns : 1;   /* Patterns hide the RegExp interface. */
  unsigned plain_operands : 1;     /* Runtime helpers receive converted values. */
  unsigned tracks_maps : 1;        /* The frontend tracks dictionary creation. */
};
typedef struct Language Language;

/* Each compilation owns its parser state, including recursive imports. */
struct LanguageState {
  const Language *owner;
  void *data;
  struct LanguageState *next;
};

static inline void *language_state(Frontend *f, const Language *owner, size_t size) {
  for (struct LanguageState *state = f->language_states; state; state = state->next) {
    if (state->owner == owner) {
      return state->data;
    }
  }
  struct LanguageState *state = source_alloc(&f->arena, sizeof *state);
  *state =
      (struct LanguageState){owner, source_alloc(&f->arena, size), f->language_states};
  f->language_states = state;
  return state->data;
}

static inline int language_direct(const SourceModule *m) {
  return !m->tree && m->language && m->language->lower;
}

static inline int language_reflects_prototypes(const SourceModule *m) {
  return !m->language || !m->language->private_prototypes;
}

static inline int language_reflects_patterns(const SourceModule *m) {
  return !m->language || !m->language->private_patterns;
}

/* The record for PATH, or NULL when TypeScript or C reads it. Stops with a message when
 * this build has no support for the language. */
const Language *language_of(const char *path);
/* File recognition also works when a parser is omitted from the build. */
int language_extension(const char *suffix);
int language_assembly(const char *suffix);
int language_package_pair(const char *entry, const char *other);
/* Calls every record's finish, or its wait. */
void languages_finish(Arena *);
void languages_wait(Arena *);
#endif
