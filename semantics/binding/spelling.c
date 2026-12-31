/* Names that look like a misspelled one. They come from scopes only, so a compiler
 * without the type checker has them too. */
#include "../../core/frontend.h"
#include <ctype.h>
#include <string.h>

/* Keep the edit distance bounded and exclude inaccessible declarations. */
static size_t spelling_candidate(const char *name, size_t length, const char *candidate,
                                 size_t limit, size_t best, const char **suggestion) {
  size_t size = strlen(candidate);
  size_t delta = size > length ? size - length : length - size;
  if (delta > limit || delta * 10 >= best || (size < 3 && size != length)) {
    return best;
  }
  size_t row[65];
  for (size_t i = 0; i <= length; i++) {
    row[i] = i * 10;
  }
  for (size_t j = 1; j <= size; j++) {
    size_t diagonal = row[0];
    row[0] = j * 10;
    for (size_t i = 1; i <= length; i++) {
      unsigned char a = name[i - 1], b = candidate[j - 1];
      size_t replace = diagonal + (a == b ? 0 : tolower(a) == tolower(b) ? 1 : 20);
      size_t edit = (row[i] < row[i - 1] ? row[i] : row[i - 1]) + 10;
      diagonal = row[i];
      row[i] = replace < edit ? replace : edit;
    }
  }
  if (row[length] < best && (size >= 3 || row[length] < 10)) {
    *suggestion = candidate;
    return row[length];
  }
  return best;
}

const char *frontend_suggest_name(Scope *scope, const char *name, int member,
                                  int space) {
  size_t length = strlen(name);
  if (!length || length > 64) {
    return NULL;
  }
  /* Distances in tenths: case changes cost one, insertions and deletions
   * ten, and an unrelated substitution costs a delete and an insert. */
  size_t best = (length * 2 / 5 + 1) * 10;
  size_t limit = length * 34 / 100;
  if (limit < 2) {
    limit = 2;
  }
  const char *suggestion = NULL;
  for (; scope; scope = scope->parent) {
    for (Symbol *s = scope->symbols; s; s = s->next) {
      int is_namespace =
          s->is_type == SYMBOL_NAMESPACE ||
          (!s->is_type && s->declaration && (s->declaration->flags & F_NAMESPACE));
      if ((space == SYMBOL_NAMESPACE ? !is_namespace : s->is_type != space) ||
          !s->name || (!member && !isalpha((unsigned char)*s->name)) ||
          !strcmp(name, s->name)) {
        continue;
      }
      best = spelling_candidate(name, length, s->name, limit, best, &suggestion);
    }
  }
  if (space == 1) {
    /* Utility types are resolved intrinsically, outside the lexical scopes. */
    static const char *const utilities[] = {
        "Awaited",     "Exclude", "Extract",    "InstanceType", "NoInfer",
        "NonNullable", "Omit",    "Parameters", "Partial",      "Pick",
        "Readonly",    "Record",  "Required",   "ReturnType",   "ThisParameterType"};
    for (size_t i = 0; i < sizeof utilities / sizeof *utilities; i++) {
      best = spelling_candidate(name, length, utilities[i], limit, best, &suggestion);
    }
  }
  return suggestion;
}

const char *frontend_suggest_type(Scope *scope, const char *name) {
  return frontend_suggest_name(scope, name, 0, 1);
}

const char *frontend_suggest_binding(Scope *scope, const char *name) {
  return frontend_suggest_name(scope, name, 0, 0);
}

const char *frontend_suggest_namespace(Scope *scope, const char *name) {
  return frontend_suggest_name(scope, name, 0, SYMBOL_NAMESPACE);
}
