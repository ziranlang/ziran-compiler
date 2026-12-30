#include "../../driver/json.h"
#include "type_views.h"
#include "type_records.h"
#include "../../core/source.h"
#include "../../../zx/descriptors.h"
#include <stdlib.h>
#include <string.h>

#define TYPE_RECORD_TAG_MASK 0xffffu

static uint32_t function_properties(ZxProgram *p, uint32_t at) {
  uint32_t flags_at = at + 3 + p->descriptors[at + 1];
  uint32_t flags = p->descriptors[flags_at];
  return flags & ZX_TYPE_FN_PROPERTIES
             ? p->descriptors[flags_at + 1 + !!(flags & ZX_TYPE_FN_PARAM_FLAGS)]
             : UINT32_MAX;
}

/* One named record in the collected set: the entry offset it was captured
 * from, its interned name and its tag (an interface or a type alias).
 * NAMED edges register names without records, which only the TypeScript
 * and Python views alias to unknown. */
typedef struct {
  char *name;
  uint32_t at;
  uint32_t tag;
} NamedRecord;

typedef struct {
  ZxRuntime *runtime;
  ZxProgram *p;
  unsigned char *seen; /* by word offset */
  NamedRecord *records;
  uint32_t *found; /* for each string, its place in records + 1 */
  uint32_t *refs;  /* names that NAMED records mention */
  uint32_t ref_count, ref_capacity;
  uint32_t count, capacity;
  uint32_t *parameters, parameter_count;
  /* The record each string names, as offset + 1. A name leads to its record
     through the queue, or a long chain of names would nest that deep. */
  const uint32_t *names;
  uint32_t *owned_names, *queue, queued, queue_capacity;
  /* What may still be printed, in bytes. A few records can mention one another so
     often that their text has no useful end. */
  size_t *left, owned_left;
  int projecting; /* One generic type for the compiler: nothing is collected. */
  int callable, any, literal, protocol, awaitable, overload; /* Python imports */
} Views;

static void *grow(void *data, size_t count, size_t width) {
  void *p = realloc(data, count * width);
  if (!p) {
    zx_error("out of memory");
  }
  return p;
}

static void spend(Views *v, size_t bytes) {
  if (*v->left < bytes) {
    zx_error("the types of this image are too large to print");
  }
  *v->left -= bytes;
}

static char *view_text(Views *v, uint32_t index) {
  char *text = zx_to_utf8(v->runtime, v->p->strings[index]);
  spend(v, strlen(text));
  return text;
}

/* Whether TEXT is an identifier of ECMAScript. An image's own names follow a
   simpler rule, which also lets symbols like an arrow through. */
static int identifier(const char *text) {
  const unsigned char *c = (const unsigned char *)text;
  int first = 1;
  while (*c) {
    uint32_t point = *c++;
    if (point >= 0x80) {
      int more = point >= 0xf0 ? 3 : point >= 0xe0 ? 2 : 1;
      point &= 0x3fu >> more;
      for (; more && (*c & 0xc0) == 0x80; more--) {
        point = point << 6 | (*c++ & 0x3f);
      }
    }
    if (!lex_identifier_point(point, first)) {
      return 0;
    }
    first = 0;
  }
  return !first;
}

/* The name of a type, whose parts dots may separate, cannot be quoted. */
static void check_type_name(const char *text) {
  size_t length = strlen(text) + 1;
  char *part = grow(NULL, length, 1);
  memcpy(part, text, length);
  int valid = 1;
  for (char *at = part, *dot; valid && at; at = dot) {
    dot = strchr(at, '.');
    if (dot) {
      *dot++ = 0;
    }
    valid = identifier(at);
  }
  free(part);
  if (!valid) {
    zx_error("the type name %s is not an identifier, so its declaration cannot be "
             "written",
             text);
  }
}

uint32_t type_views_position(const ZxProgram *p, uint32_t at, unsigned *kinds,
                             uint32_t *label) {
  while (p->descriptors[at] == ZX_TYPE_NOTE &&
         p->descriptors[at + 2] != ZX_TYPE_NOTE_READONLY) {
    uint32_t kind = p->descriptors[at + 2];
    if (kind == ZX_TYPE_NOTE_OPTIONAL || kind == ZX_TYPE_NOTE_REST) {
      *kinds |= 1u << kind;
    } else if (kind == ZX_TYPE_NOTE_LABEL && label) {
      *label = p->descriptors[at + 3];
    }
    at = p->descriptors[at + 1];
  }
  return at;
}

int type_views_bracket(const char *text) {
  size_t length = strlen(text);
  if (length < 3 || *text != '[' || text[length - 1] != ']') {
    return 0;
  }
  char *name = grow(NULL, length, 1);
  memcpy(name, text + 1, length - 2);
  name[length - 2] = 0;
  char *key = strstr(name, ": ");
  int kind = 0;
  if (key) {
    *key = 0;
    key += 2;
    if (!strcmp(key, "string") || !strcmp(key, "number") || !strcmp(key, "symbol")) {
      kind = identifier(name) ? TYPE_VIEWS_INDEX : 0;
    }
  } else if (!strncmp(name, "Symbol.", 7)) {
    kind = identifier(name + 7) ? TYPE_VIEWS_SYMBOL : 0;
  }
  free(name);
  return kind;
}

/* The JSON text gets a heap of its own. The runtime can be a view of another one, which
   nobody disposes. */
static void quoted_text(Views *v, uint32_t index, FILE *out) {
  ZxRuntime scratch = {0};
  char *text = zx_to_utf8(&scratch,
                          compiler_json_write(&scratch, v->p->strings[index],
                                              "compiler semantics/types/type_views.c"));
  zx_dispose(&scratch);
  spend(v, strlen(text));
  fputs(text, out);
  free(text);
}

static void note_ref(Views *v, uint32_t index) {
  if (v->ref_count == v->ref_capacity) {
    v->ref_capacity = v->ref_capacity ? v->ref_capacity * 2 : 16;
    v->refs = grow(v->refs, v->ref_capacity, sizeof *v->refs);
  }
  v->refs[v->ref_count++] = index;
}

static int names_record(uint32_t tag) {
  return tag == ZX_TYPE_OBJECT || tag == ZX_TYPE_ALIAS || tag == ZX_TYPE_TEMPLATE;
}

uint32_t *type_views_names(ZxProgram *p, const uint32_t *own, uint32_t count) {
  uint32_t *names = calloc(p->string_count ? p->string_count : 1, sizeof *names);
  if (!names) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < count; i++) {
    uint32_t name = p->descriptors[own[i] + 1];
    if (names_record(p->descriptors[own[i]] & TYPE_RECORD_TAG_MASK) &&
        name < p->string_count) {
      names[name] = own[i] + 1;
    }
  }
  for (uint32_t at = 0, next = 1; next && at + 2 <= p->descriptor_words; at = next) {
    uint32_t tag = p->descriptors[at] & TYPE_RECORD_TAG_MASK;
    uint32_t name = p->descriptors[at + 1];
    if (names_record(tag) && name < p->string_count && !names[name]) {
      names[name] = at + 1;
    }
    next = type_records_next(p, at);
  }
  return names;
}

int type_views_builtin(const char *name) {
  static const char *const names[] = {"Array",
                                      "ArrayBuffer",
                                      "AsyncGenerator",
                                      "AsyncIterable",
                                      "AsyncIterableIterator",
                                      "AsyncIterator",
                                      "Awaited",
                                      "BigInt64Array",
                                      "BigUint64Array",
                                      "DataView",
                                      "Date",
                                      "Error",
                                      "Exclude",
                                      "Extract",
                                      "Float32Array",
                                      "Float64Array",
                                      "Function",
                                      "Generator",
                                      "InstanceType",
                                      "Int16Array",
                                      "Int32Array",
                                      "Int8Array",
                                      "Iterable",
                                      "IterableIterator",
                                      "Iterator",
                                      "IteratorResult",
                                      "Map",
                                      "NoInfer",
                                      "NonNullable",
                                      "Omit",
                                      "Parameters",
                                      "Partial",
                                      "Pick",
                                      "Promise",
                                      "PromiseLike",
                                      "Readonly",
                                      "ReadonlyArray",
                                      "ReadonlyMap",
                                      "ReadonlySet",
                                      "Record",
                                      "RegExp",
                                      "Required",
                                      "ReturnType",
                                      "Set",
                                      "SharedArrayBuffer",
                                      "ThisParameterType",
                                      "Uint16Array",
                                      "Uint32Array",
                                      "Uint8ClampedArray",
                                      "WeakMap",
                                      "WeakRef",
                                      "WeakSet"};
  static const char *const host[] = {
      "ClickEvent",  "Element",          "FormEvent",      "ImageHandle",
      "KeyEvent",    "PinchEvent",       "PointerEvent",   "Resource",
      "ScrollEvent", "ScrollPhaseEvent", "SelectionEvent", "Signal",
      "ToggleEvent", "WheelEvent"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (!strcmp(names[i], name)) {
      return TYPE_VIEWS_LANGUAGE;
    }
  }
  for (size_t i = 0; i < sizeof host / sizeof *host; i++) {
    if (!strcmp(host[i], name)) {
      return TYPE_VIEWS_HOST;
    }
  }
  return 0;
}

/* Whether a collected record has this name. */
static int find_record(const Views *v, uint32_t name) {
  if (v->projecting) {
    return name < v->p->string_count && v->names[name];
  }
  return name < v->p->string_count && v->found[name];
}

/* Notes that a type leads to the record NAME belongs to. */
static void follow(Views *v, uint32_t name) {
  uint32_t at = v->names && name < v->p->string_count ? v->names[name] : 0;
  if (!at || v->seen[at - 1]) {
    return;
  }
  if (v->queued == v->queue_capacity) {
    v->queue_capacity = v->queue_capacity ? v->queue_capacity * 2 : 16;
    v->queue = grow(v->queue, v->queue_capacity, sizeof *v->queue);
  }
  v->queue[v->queued++] = at - 1;
}

static void add_record(Views *v, uint32_t at, uint32_t tag) {
  uint32_t name = v->p->descriptors[at + 1];
  if (name >= v->p->string_count) {
    return;
  }
  if (find_record(v, name)) {
    return;
  }
  if (v->count == v->capacity) {
    v->capacity = v->capacity ? v->capacity * 2 : 8;
    v->records = grow(v->records, v->capacity, sizeof *v->records);
  }
  v->records[v->count++] = (NamedRecord){view_text(v, name), at, tag};
  v->found[name] = v->count;
}

static void collect(Views *v, uint32_t at, int nested) {
  ZxProgram *p = v->p;
  if (at >= p->descriptor_words || v->seen[at]) {
    return;
  }
  v->seen[at] = 1;
  switch (p->descriptors[at] & TYPE_RECORD_TAG_MASK) {
  case ZX_TYPE_PARAMETER:
    v->parameters = grow(v->parameters, v->parameter_count + 1, sizeof *v->parameters);
    v->parameters[v->parameter_count++] = at;
    return;
  case ZX_TYPE_GENERIC: {
    uint32_t count = p->descriptors[at + 1];
    for (uint32_t k = 0; k <= count; k++) {
      collect(v, p->descriptors[at + 2 + k], nested);
    }
    return;
  }
  case ZX_TYPE_OVERLOAD:
    v->protocol = v->overload = 1;
    /* fall through */
  case ZX_TYPE_TUPLE:
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      collect(v, p->descriptors[at + 2 + k], 1);
    }
    return;
  case ZX_TYPE_SCALAR: {
    uint32_t kind = p->descriptors[at + 1];
    /* The Python stub reads every kind outside its primitive set as Any. */
    v->any |= kind > 3 && kind != 7 && kind != 12;
    v->awaitable |= kind == 11;
    return;
  }
  case ZX_TYPE_NOTE:
    v->any |= p->descriptors[at + 2] != ZX_TYPE_NOTE_READONLY;
    collect(v, p->descriptors[at + 1], 1);
    return;
  case ZX_TYPE_ARRAY:
    collect(v, p->descriptors[at + 1], 1);
    return;
  case ZX_TYPE_PROMISE:
    v->awaitable = 1;
    collect(v, p->descriptors[at + 1], 1);
    return;
  case ZX_TYPE_OBJECT:
    add_record(v, at, ZX_TYPE_OBJECT);
    v->any = 1;
    for (uint32_t k = 0, count = p->descriptors[at + 2]; k < count; k++) {
      collect(v, p->descriptors[at + 3 + 3 * k + 1], 1);
    }
    return;
  case ZX_TYPE_ALIAS:
    add_record(v, at, ZX_TYPE_ALIAS);
    collect(v, p->descriptors[at + 2], nested);
    return;
  case ZX_TYPE_TEMPLATE:
    add_record(v, at, ZX_TYPE_TEMPLATE);
    v->any = 1;
    for (uint32_t k = 0, count = p->descriptors[at + 2]; k <= count; k++) {
      collect(v, p->descriptors[at + 3 + k], 1);
    }
    return;
  case ZX_TYPE_APPLICATION:
    follow(v, p->descriptors[at + 1]);
    v->any = 1;
    for (uint32_t k = 0, count = p->descriptors[at + 2]; k < count; k++) {
      collect(v, p->descriptors[at + 3 + k], 1);
    }
    return;
  case ZX_TYPE_VARIABLE: {
    uint32_t flags = p->descriptors[at + 2];
    collect(v, p->descriptors[at + 1], 1);
    for (uint32_t k = 0; k < (flags & 1) + (flags >> 1); k++) {
      collect(v, p->descriptors[at + 3 + k], 1);
    }
    return;
  }
  case ZX_TYPE_INTERSECTION:
    v->any = 1;
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      collect(v, p->descriptors[at + 2 + k], 1);
    }
    return;
  case ZX_TYPE_LITERAL:
    v->literal = 1;
    return;
  case ZX_TYPE_FUNCTION: {
    v->callable |= nested;
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k <= count; k++) {
      collect(v, p->descriptors[at + 2 + k], 1);
    }
    uint32_t flags = p->descriptors[at + 3 + p->descriptors[at + 1]];
    if (flags & ZX_TYPE_FN_GUARD) {
      collect(v,
              p->descriptors[at + 3 + p->descriptors[at + 1] +
                             zx_type_function_extra(flags)],
              1);
    }
    uint32_t properties = function_properties(p, at);
    if (properties != UINT32_MAX) {
      v->protocol = 1;
      collect(v, properties, 1);
    }
    return;
  }
  case ZX_TYPE_UNION:
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      collect(v, p->descriptors[at + 2 + k], nested);
    }
    return;
  case ZX_TYPE_NAMED:
    note_ref(v, p->descriptors[at + 1]);
    follow(v, p->descriptors[at + 1]);
    v->any = 1;
    return;
  default:
    v->any = 1;
  }
}

/* Collects a type and every named type it leads to. */
static void collect_all(Views *v, uint32_t at, int nested) {
  collect(v, at, nested);
  while (v->queued) {
    collect(v, v->queue[--v->queued], 0);
  }
}

static void view_open(Views *v, ZxRuntime *runtime, const uint32_t *names,
                      const uint32_t *own, uint32_t count) {
  ZxProgram *p = &runtime->program;
  *v = (Views){
      .runtime = runtime, .p = p, .names = names, .owned_left = TYPE_VIEWS_TEXT};
  v->left = &v->owned_left;
  if (!names) {
    v->names = v->owned_names = type_views_names(p, own, count);
  }
  v->seen = calloc(p->descriptor_words ? p->descriptor_words : 1, 1);
  v->found = calloc(p->string_count ? p->string_count : 1, sizeof *v->found);
  if (!v->seen || !v->found) {
    zx_error("out of memory");
  }
}

/* Collects the named records reachable from the root module's typed
 * exports, plus any extra roots the caller passes (a C module's declared
 * public types, which print even when no export references them).
 * Returns 0 for a program without descriptors. */
static int view_start(Views *v, ZxRuntime *runtime, const uint32_t *roots,
                      uint32_t root_count) {
  ZxProgram *p = &runtime->program;
  *v = (Views){.runtime = runtime, .p = p};
  if (!p->descriptor_words || p->root >= p->module_count) {
    return 0;
  }
  ZxModule *m = &p->modules[p->root];
  int typed = 0;
  for (uint32_t i = 0; i < m->export_count; i++) {
    typed |= m->exports[i].descriptor != UINT32_MAX;
  }
  if (!typed && !root_count && type_records_public(p) == UINT32_MAX) {
    return 0;
  }
  view_open(v, runtime, NULL, roots, root_count);
  for (uint32_t i = 0; i < m->export_count; i++) {
    if (m->exports[i].descriptor != UINT32_MAX) {
      collect_all(v, m->exports[i].descriptor, 0);
    }
  }
  for (uint32_t i = 0; i < root_count; i++) {
    collect_all(v, roots[i], 0);
  }
  /* A library lists the named types it exports beside its values. */
  uint32_t listed = type_records_public(p);
  for (uint32_t i = 0; listed != UINT32_MAX && i < p->descriptors[listed + 1]; i++) {
    collect_all(v, p->descriptors[listed + 2 + i], 0);
  }
  return 1;
}

static void view_finish(Views *v) {
  for (uint32_t i = 0; i < v->count; i++) {
    free(v->records[i].name);
  }
  free(v->records);
  free(v->refs);
  free(v->found);
  free(v->seen);
  free(v->parameters);
  free(v->owned_names);
  free(v->queue);
}

uint32_t *type_views_unreached(ZxRuntime *runtime, const uint32_t *types,
                               uint32_t *count) {
  ZxProgram *p = &runtime->program;
  Views v;
  view_open(&v, runtime, NULL, types, *count);
  ZxModule *m = &p->modules[p->root];
  for (uint32_t i = 0; i < m->export_count; i++) {
    if (m->exports[i].descriptor != UINT32_MAX) {
      collect_all(&v, m->exports[i].descriptor, 0);
    }
  }
  uint32_t *hidden = grow(NULL, *count ? *count : 1, sizeof *hidden), found = 0;
  for (uint32_t i = 0; i < *count; i++) {
    if (!v.seen[types[i]]) {
      hidden[found++] = types[i];
      collect_all(&v, types[i], 0);
    }
  }
  view_finish(&v);
  *count = found;
  return hidden;
}

/* ---------- TypeScript ---------- */

static void ts_type(Views *v, uint32_t at, FILE *out);
static void ts_result(Views *v, uint32_t at, FILE *out);

/* A JS reserved word cannot carry an export declaration; the editor view
   aliases it through a valid binding name. */
static int reserved_word(const char *name) {
  static const char *words[] = {
      "await",    "break",    "case",      "catch",  "class",      "const",
      "continue", "debugger", "default",   "delete", "do",         "else",
      "enum",     "export",   "extends",   "false",  "finally",    "for",
      "function", "if",       "import",    "in",     "instanceof", "new",
      "null",     "return",   "super",     "switch", "this",       "throw",
      "true",     "try",      "typeof",    "var",    "void",       "while",
      "with",     "yield",    "let",       "static", "implements", "interface",
      "package",  "private",  "protected", "public", NULL};
  for (int k = 0; words[k]; k++) {
    if (!strcmp(name, words[k])) {
      return 1;
    }
  }
  return 0;
}

/* The name of a generic type or of its parameter. The compiler reads it back as
   TypeScript, where a keyword would be read as itself. */
static void ts_name(Views *v, uint32_t name, FILE *out) {
  char *text = view_text(v, name);
  if (v->projecting && reserved_word(text)) {
    zx_error("the keyword %s names a type of an imported image", text);
  }
  check_type_name(text);
  fputs(text, out);
  free(text);
}

/* COUNT variables, their offsets at AT, with the constraints and defaults that
   VARIABLE records give them. */
static void ts_generics(Views *v, uint32_t at, uint32_t count, FILE *out) {
  ZxProgram *p = v->p;
  fputc('<', out);
  for (uint32_t k = 0; k < count; k++) {
    if (k) {
      fputs(", ", out);
    }
    uint32_t variable = p->descriptors[at + k];
    uint32_t flags = 0;
    if ((p->descriptors[variable] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_VARIABLE) {
      flags = p->descriptors[variable + 2];
      ts_type(v, p->descriptors[variable + 1], out);
    } else {
      ts_type(v, variable, out);
    }
    if (flags & ZX_TYPE_VARIABLE_CONSTRAINT) {
      fputs(" extends ", out);
      ts_type(v, p->descriptors[variable + 3], out);
    }
    if (flags & ZX_TYPE_VARIABLE_DEFAULT) {
      fputs(" = ", out);
      ts_type(v, p->descriptors[variable + 3 + (flags & 1)], out);
    }
  }
  fputc('>', out);
}

/* A type that needs parentheses inside [] or beside & and |. */
static void ts_operand(Views *v, uint32_t at, int unions, FILE *out) {
  uint32_t tag =
      at < v->p->descriptor_words ? v->p->descriptors[at] & TYPE_RECORD_TAG_MASK : 0;
  int paren =
      tag == ZX_TYPE_FUNCTION || tag == ZX_TYPE_GENERIC || tag == ZX_TYPE_OVERLOAD ||
      (unions &&
       (tag == ZX_TYPE_UNION || tag == ZX_TYPE_NOTE || tag == ZX_TYPE_INTERSECTION));
  if (paren) {
    fputc('(', out);
  }
  ts_type(v, at, out);
  if (paren) {
    fputc(')', out);
  }
}

/* One position of a tuple: `T`, `T?`, `...T[]`, `name: T` or `name?: T`. */
static void ts_position(Views *v, uint32_t at, FILE *out) {
  unsigned kinds = 0;
  uint32_t label = UINT32_MAX;
  uint32_t type = type_views_position(v->p, at, &kinds, &label);
  int rest = !!(kinds & (1u << ZX_TYPE_NOTE_REST));
  int optional = !rest && (kinds & (1u << ZX_TYPE_NOTE_OPTIONAL));
  if (rest) {
    fputs("...", out);
  }
  if (label != UINT32_MAX) {
    char *text = view_text(v, label);
    fprintf(out, optional ? "%s?: " : "%s: ", text);
    free(text);
    optional = 0;
  }
  if (optional) {
    ts_operand(v, type, 1, out);
    fputc('?', out);
  } else {
    ts_type(v, type, out);
  }
}

static int ascii(const char *text) {
  while (*text && (unsigned char)*text < 0x80) {
    text++;
  }
  return !*text;
}

/* The name of a member, quoted unless it is an ASCII identifier. TypeScript may
   know fewer letters than this compiler. An index signature
   and a symbol key keep their brackets. */
static void ts_member(Views *v, uint32_t name, FILE *out) {
  char *text = view_text(v, name);
  if ((ascii(text) && identifier(text)) || type_views_bracket(text)) {
    fputs(text, out);
  } else {
    quoted_text(v, name, out);
  }
  free(text);
}

/* A default export has no type name of its own; it is declared locally as
   _kw_default, which the compiler reads back as the default export. */
static const char *ts_export_name(const char *name) {
  return strcmp(name, "default") ? name : "_kw_default";
}

static void ts_parameters(Views *v, uint32_t at, FILE *out) {
  ZxProgram *p = v->p;
  uint32_t count = p->descriptors[at + 1];
  uint32_t flags = p->descriptors[at + 3 + count];
  uint32_t pflags =
      (flags & ZX_TYPE_FN_PARAM_FLAGS) ? p->descriptors[at + 4 + count] : 0;
  fputc('(', out);
  for (uint32_t k = 0; k < count; k++) {
    if (k) {
      fputs(", ", out);
    }
    int rest = (flags & ZX_TYPE_FN_REST) && k + 1 == count;
    fprintf(out, "%sarg%u%s: ", rest ? "..." : "", k,
            !rest && type_parameter_optional(pflags, k) ? "?" : "");
    ts_type(v, p->descriptors[at + 2 + k], out);
  }
  if (flags & 2) {
    /* The packed-arguments bit: the callable accepts any count. */
    if (count) {
      fputs(", ", out);
    }
    fputs("...args: any[]", out);
  }
  fputc(')', out);
}

/* A member named `new` whose type is a signature is what `new` runs. A union
   of one marks an ordinary property that happens to have that name. */
static int construct_member(Views *v, uint32_t name, uint32_t member) {
  if (member >= v->p->descriptor_words) {
    return 0;
  }
  uint32_t tag = v->p->descriptors[member] & TYPE_RECORD_TAG_MASK;
  if (tag != ZX_TYPE_FUNCTION && tag != ZX_TYPE_GENERIC && tag != ZX_TYPE_OVERLOAD) {
    return 0;
  }
  char *text = view_text(v, name);
  int construct = !strcmp(text, "new");
  free(text);
  return construct;
}

/* The construct signature TypeScript requires for newable values, one per
   overload. */
static void ts_construct(Views *v, uint32_t at, FILE *out) {
  ZxProgram *p = v->p;
  uint32_t tag = p->descriptors[at] & TYPE_RECORD_TAG_MASK;
  if (tag == ZX_TYPE_OVERLOAD) {
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      if (k) {
        fputs("; ", out);
      }
      ts_construct(v, p->descriptors[at + 2 + k], out);
    }
    return;
  }
  fputs("new ", out);
  if (tag == ZX_TYPE_GENERIC) {
    ts_generics(v, at + 2, p->descriptors[at + 1], out);
    at = p->descriptors[at + 2 + p->descriptors[at + 1]];
  }
  ts_parameters(v, at, out);
  fputs(": ", out);
  ts_result(v, at, out);
}

/* One member of an object record, its three words at AT. */
static void ts_field(Views *v, uint32_t at, FILE *out) {
  uint32_t name = v->p->descriptors[at], flags = v->p->descriptors[at + 2];
  char *text = view_text(v, name);
  int index = type_views_bracket(text) == TYPE_VIEWS_INDEX;
  free(text);
  if (flags & 2) {
    fputs("readonly ", out);
  }
  ts_member(v, name, out);
  fputs(!index && (flags & 1) ? "?: " : ": ", out);
  ts_type(v, v->p->descriptors[at + 1], out);
}

/* What the call of a function record returns, or proves. */
static void ts_result(Views *v, uint32_t at, FILE *out) {
  ZxProgram *p = v->p;
  uint32_t count = p->descriptors[at + 1], flags = p->descriptors[at + 3 + count];
  if (!(flags & ZX_TYPE_FN_GUARD)) {
    ts_type(v, p->descriptors[at + 2 + count], out);
    return;
  }
  const uint32_t *guard =
      p->descriptors + at + 1 + count + zx_type_function_extra(flags);
  fprintf(out, "%sarg%u", guard[1] ? "asserts " : "", guard[0]);
  if (guard[2] != UINT32_MAX) {
    fputs(" is ", out);
    ts_type(v, guard[2], out);
  }
}

static void ts_type(Views *v, uint32_t at, FILE *out) {
  ZxProgram *p = v->p;
  if (at >= p->descriptor_words) {
    fputs("unknown", out);
    return;
  }
  spend(v, 8);
  switch (p->descriptors[at] & TYPE_RECORD_TAG_MASK) {
  case ZX_TYPE_PARAMETER:
    ts_name(v, p->descriptors[at + 1], out);
    return;
  case ZX_TYPE_TUPLE:
    fputc('[', out);
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      if (k) {
        fputs(", ", out);
      }
      ts_position(v, p->descriptors[at + 2 + k], out);
    }
    fputc(']', out);
    return;
  case ZX_TYPE_GENERIC: {
    uint32_t body = p->descriptors[at + 2 + p->descriptors[at + 1]];
    uint32_t properties = function_properties(p, body);
    if (properties != UINT32_MAX) {
      fputc('(', out);
    }
    ts_generics(v, at + 2, p->descriptors[at + 1], out);
    ts_parameters(v, body, out);
    fputs(" => ", out);
    ts_result(v, body, out);
    if (properties != UINT32_MAX) {
      fputs(") & ", out);
      ts_type(v, properties, out);
    }
    return;
  }
  case ZX_TYPE_OVERLOAD:
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      if (k) {
        fputs(" & ", out);
      }
      fputc('(', out);
      ts_type(v, p->descriptors[at + 2 + k], out);
      fputc(')', out);
    }
    return;
  case ZX_TYPE_SCALAR:
    switch (p->descriptors[at + 1]) {
    case 0:
      fputs("void", out);
      break;
    case 1:
      fputs("number", out);
      break;
    case 2:
      fputs("boolean", out);
      break;
    case 3:
      fputs("string", out);
      break;
    case 7:
      fputs("null", out);
      break;
    case 11:
      fputs("Promise<unknown>", out);
      break;
    case 12:
      fputs("Uint8Array", out);
      break;
    case ZX_TYPE_UNDEFINED:
      fputs("undefined", out);
      break;
    case ZX_TYPE_TOP:
      fputs("unknown", out);
      break;
    case ZX_TYPE_BIGINT:
      fputs("bigint", out);
      break;
    case ZX_TYPE_NEVER:
      fputs("never", out);
      break;
    case ZX_TYPE_NON_PRIMITIVE:
      fputs("object", out);
      break;
    case ZX_TYPE_SYMBOL:
      fputs("symbol", out);
      break;
    default:
      /* The opaque scalar: a dynamic value crossing the boundary. The
         editor view reads it as any, matching the in-memory contract. */
      fputs("any", out);
    }
    return;
  case ZX_TYPE_PROMISE:
    fputs("Promise<", out);
    ts_type(v, p->descriptors[at + 1], out);
    fputc('>', out);
    return;
  case ZX_TYPE_NOTE:
    if (p->descriptors[at + 2] == ZX_TYPE_NOTE_READONLY) {
      fputs("readonly ", out);
    }
    ts_type(v, p->descriptors[at + 1], out);
    return;
  case ZX_TYPE_ARRAY:
    ts_operand(v, p->descriptors[at + 1], 1, out);
    fputs("[]", out);
    return;
  case ZX_TYPE_OBJECT: {
    uint32_t name = p->descriptors[at + 1];
    if (name != UINT32_MAX) {
      char *text = view_text(v, name);
      fputs(find_record(v, name) ? ts_export_name(text) : "unknown", out);
      free(text);
      return;
    }
    fputs("{ ", out);
    for (uint32_t k = 0, count = p->descriptors[at + 2], at2 = at + 3; k < count;
         k++, at2 += 3) {
      if (k) {
        fputs("; ", out);
      }
      uint32_t member = p->descriptors[at2 + 1];
      if (construct_member(v, p->descriptors[at2], member)) {
        ts_construct(v, member, out);
        continue;
      }
      ts_field(v, at2, out);
    }
    fputs(" }", out);
    return;
  }
  case ZX_TYPE_FUNCTION: {
    uint32_t properties = function_properties(p, at);
    if (properties != UINT32_MAX) {
      fputc('(', out);
    }
    ts_parameters(v, at, out);
    fputs(" => ", out);
    ts_result(v, at, out);
    if (properties != UINT32_MAX) {
      fputs(") & ", out);
      ts_type(v, properties, out);
    }
    return;
  }
  case ZX_TYPE_UNION:
    for (uint32_t k = 0, count = p->descriptors[at + 1], at2 = at + 2; k < count;
         k++, at2++) {
      if (k) {
        fputs(" | ", out);
      }
      /* A function-typed member needs its own parentheses, or the trailing
         members read as its return type. */
      ts_operand(v, p->descriptors[at2], 0, out);
    }
    return;
  case ZX_TYPE_INTERSECTION:
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      if (k) {
        fputs(" & ", out);
      }
      ts_operand(v, p->descriptors[at + 2 + k], 1, out);
    }
    return;
  case ZX_TYPE_APPLICATION: {
    char *text = view_text(v, p->descriptors[at + 1]);
    uint32_t count = p->descriptors[at + 2];
    int builtin = type_views_builtin(text);
    int known = find_record(v, p->descriptors[at + 1]) || builtin;
    if (builtin == TYPE_VIEWS_HOST) {
      fputs("import(\"ziran\").", out);
    }
    fputs(known ? text : "any", out);
    for (uint32_t k = 0; known && k < count; k++) {
      fputs(k ? ", " : "<", out);
      ts_type(v, p->descriptors[at + 3 + k], out);
    }
    if (known && count) {
      fputc('>', out);
    }
    free(text);
    return;
  }
  case ZX_TYPE_NAMED: {
    char *text = view_text(v, p->descriptors[at + 1]);
    fputs(find_record(v, p->descriptors[at + 1]) ? ts_export_name(text) : "unknown",
          out);
    free(text);
    return;
  }
  case ZX_TYPE_ALIAS: {
    char *text = view_text(v, p->descriptors[at + 1]);
    fputs(ts_export_name(text), out);
    free(text);
    return;
  }
  case ZX_TYPE_LITERAL: {
    char *text = view_text(v, p->descriptors[at + 2]);
    if (p->descriptors[at + 1] == 3) {
      quoted_text(v, p->descriptors[at + 2], out);
    } else {
      fputs(text, out);
    }
    free(text);
    return;
  }
  default:
    fputs("unknown", out);
  }
}

static void ts_reserved(Views *v, const char *local, uint32_t name, int odd,
                        FILE *out) {
  fprintf(out, ";\nexport { _kw_%s as ", local);
  if (odd) {
    quoted_text(v, name, out);
  } else {
    fputs(local, out);
  }
  fputs(" };\n", out);
}

/* Starts the declaration of a type. A name such as Color.Red is declared inside a
   namespace that holds nothing but types, which may share the name of a value. */
static void ts_open(const char *keyword, const char *name, FILE *out) {
  const char *dot = strrchr(name, '.');
  if (dot) {
    fprintf(out, "export namespace %.*s {\n", (int)(dot - name), name);
  }
  if (!dot && !strcmp(name, "default")) {
    fprintf(out, "%s %s", keyword, ts_export_name(name));
    return;
  }
  fprintf(out, "export %s %s", keyword, dot ? dot + 1 : name);
}

static void ts_close(const char *name, FILE *out) {
  fputs(strchr(name, '.') ? "\n}\n" : "\n", out);
}

/* The declaration of a generic type. */
static void ts_template(Views *v, uint32_t at, FILE *out) {
  uint32_t count = v->p->descriptors[at + 2];
  char *name = view_text(v, v->p->descriptors[at + 1]);
  ts_open("type", name, out);
  ts_generics(v, at + 3, count, out);
  fputs(" = ", out);
  ts_type(v, v->p->descriptors[at + 3 + count], out);
  fputc(';', out);
  ts_close(name, out);
  free(name);
}

void type_views_ts_template(ZxRuntime *runtime, uint32_t template,
                            const uint32_t *names, size_t *left, FILE *out) {
  Views v = {.runtime = runtime,
             .p = &runtime->program,
             .names = names,
             .left = left,
             .projecting = 1};
  ts_template(&v, template, out);
}

/* A generic function's signature without the properties its value has. */
void type_views_ts_signature(ZxRuntime *runtime, uint32_t at, const uint32_t *names,
                             size_t *left, FILE *out) {
  Views v = {.runtime = runtime,
             .p = &runtime->program,
             .names = names,
             .left = left,
             .projecting = 1};
  uint32_t body = v.p->descriptors[at + 2 + v.p->descriptors[at + 1]];
  ts_generics(&v, at + 2, v.p->descriptors[at + 1], out);
  ts_parameters(&v, body, out);
  fputs(" => ", out);
  ts_result(&v, body, out);
}

void type_views_ts_type(ZxRuntime *runtime, uint32_t descriptor, FILE *out) {
  Views v;
  view_open(&v, runtime, NULL, NULL, 0);
  collect_all(&v, descriptor, 1);
  ts_type(&v, descriptor, out);
  view_finish(&v);
}

void type_views_ts(ZxRuntime *runtime, FILE *out) {
  type_views_ts_roots(runtime, out, NULL, 0);
}

void type_views_ts_roots(ZxRuntime *runtime, FILE *out, const uint32_t *roots,
                         uint32_t root_count) {
  Views v;
  if (!view_start(&v, runtime, roots, root_count)) {
    return;
  }
  ZxProgram *p = v.p;
  ZxModule *m = &p->modules[p->root];
  fputs("// Generated from the ZX01 image descriptor table.\n", out);
  for (uint32_t i = 0; i < v.count; i++) {
    check_type_name(v.records[i].name);
    if (v.records[i].tag == ZX_TYPE_ALIAS) {
      ts_open("type", v.records[i].name, out);
      fputs(" = ", out);
      ts_type(&v, p->descriptors[v.records[i].at + 2], out);
      fputc(';', out);
      ts_close(v.records[i].name, out);
      continue;
    }
    if (v.records[i].tag == ZX_TYPE_TEMPLATE) {
      ts_template(&v, v.records[i].at, out);
      continue;
    }
    ts_open("interface", v.records[i].name, out);
    fputs(" {\n", out);
    uint32_t at = v.records[i].at;
    for (uint32_t k = 0, count = p->descriptors[at + 2], at2 = at + 3; k < count;
         k++, at2 += 3) {
      uint32_t member = p->descriptors[at2 + 1];
      fputs("  ", out);
      if (construct_member(&v, p->descriptors[at2], member)) {
        ts_construct(&v, member, out);
      } else {
        ts_field(&v, at2, out);
      }
      fputs(";\n", out);
    }
    fputc('}', out);
    ts_close(v.records[i].name, out);
  }
  for (uint32_t i = 0; i < v.ref_count; i++) {
    if (!find_record(&v, v.refs[i])) {
      char *name = view_text(&v, v.refs[i]);
      check_type_name(name);
      ts_open("type", name, out);
      fputs(" = unknown;", out);
      ts_close(name, out);
      free(name);
    }
  }
  for (uint32_t i = 0; i < m->export_count; i++) {
    ZxExport *e = &m->exports[i];
    if (e->descriptor == UINT32_MAX || e->descriptor >= p->descriptor_words) {
      continue;
    }
    char *name = view_text(&v, e->name);
    /* An export that TypeScript cannot declare by its name is declared under
       another one. */
    int odd = !identifier(name), reserved = odd || reserved_word(name);
    char number[16];
    snprintf(number, sizeof number, "%u", i);
    const char *local = odd ? number : name;
    if ((p->descriptors[e->descriptor] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_FUNCTION &&
        function_properties(p, e->descriptor) == UINT32_MAX) {
      uint32_t at = e->descriptor;
      if (reserved) {
        fprintf(out, "declare const _kw_%s: ", local);
      } else {
        fprintf(out, "export declare function %s", name);
      }
      ts_parameters(&v, at, out);
      fputs(reserved ? " => " : ": ", out);
      ts_result(&v, at, out);
      if (reserved) {
        ts_reserved(&v, local, e->name, odd, out);
      } else {
        fputs(";\n", out);
      }
    } else if (reserved) {
      fprintf(out, "declare const _kw_%s: ", local);
      ts_type(&v, e->descriptor, out);
      ts_reserved(&v, local, e->name, odd, out);
    } else {
      fprintf(out, "export declare const %s: ", name);
      ts_type(&v, e->descriptor, out);
      fputs(";\n", out);
    }
    free(name);
  }
  view_finish(&v);
}

/* ---------- C ---------- */

static const char *c_type(uint32_t at, ZxProgram *p) {
  if (at >= p->descriptor_words) {
    return "void *";
  }
  uint32_t tag = p->descriptors[at] & TYPE_RECORD_TAG_MASK;
  if (tag == ZX_TYPE_ALIAS) {
    return c_type(p->descriptors[at + 2], p);
  }
  if (tag == ZX_TYPE_LITERAL) {
    return p->descriptors[at + 1] == 1 ? "double" : "const char *";
  }
  if (tag != ZX_TYPE_SCALAR) {
    return "void *";
  }
  switch (p->descriptors[at + 1]) {
  case 0:
    return "void";
  case 1:
    return "double";
  case 2:
    return "int";
  case 3:
    return "const char *";
  default:
    return "void *";
  }
}

void type_views_header(ZxRuntime *runtime, FILE *out) {
  Views v;
  if (!view_start(&v, runtime, NULL, 0)) {
    return;
  }
  ZxProgram *p = v.p;
  ZxModule *m = &p->modules[p->root];
  fputs("/* Generated from the ZX01 image descriptor table. Numbers pass as\n"
        "   double, booleans as int and strings as const char *; every other\n"
        "   shape crosses as an opaque handle through the runtime's value\n"
        "   API. A named type is written out where it first appears. */\n#include "
        "<stdint.h>\n\n",
        out);
  uint32_t budget = TYPE_RECORDS_BUDGET;
  unsigned char *written = grow(NULL, p->descriptor_words + 1, 1);
  memset(written, 0, p->descriptor_words + 1);
  for (uint32_t i = 0; i < m->export_count; i++) {
    ZxExport *e = &m->exports[i];
    if (e->descriptor == UINT32_MAX || e->descriptor >= p->descriptor_words) {
      continue;
    }
    char *name = view_text(&v, e->name);
    if (!identifier(name)) {
      free(name); /* C has no way to name it. */
      continue;
    }
    fputs("/* ", out);
    type_records_print(runtime, e->descriptor, &budget, written, out);
    fprintf(out, " */\nextern %s %s(", c_type(e->descriptor, p), name);
    if ((p->descriptors[e->descriptor] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_FUNCTION) {
      uint32_t at = e->descriptor, count = p->descriptors[at + 1];
      uint32_t flags_at = at + 3 + count;
      int packed =
          flags_at < p->descriptor_words && (p->descriptors[flags_at] & 2) != 0;
      for (uint32_t k = 0; k < count; k++) {
        if (k) {
          fputs(", ", out);
        }
        fprintf(out, "%s arg%u", c_type(p->descriptors[at + 2 + k], p), k);
      }
      if (packed) {
        /* The packed-arguments bit: the callable accepts any count. */
        fputs(count ? ", ..." : "...", out);
      } else if (!count) {
        fputs("void", out);
      }
    } else {
      fputs("void", out);
    }
    fputs(");\n", out);
    free(name);
  }
  free(written);
  view_finish(&v);
}

/* ---------- Lua ---------- */

void type_views_lua(ZxRuntime *runtime, FILE *out) {
  Views v;
  if (!view_start(&v, runtime, NULL, 0)) {
    return;
  }
  ZxProgram *p = v.p;
  ZxModule *m = &p->modules[p->root];
  fputs("-- Generated from the ZX01 image descriptor table.\n"
        "-- A named type is written out where it first appears.\n",
        out);
  uint32_t budget = TYPE_RECORDS_BUDGET;
  unsigned char *written = grow(NULL, p->descriptor_words + 1, 1);
  memset(written, 0, p->descriptor_words + 1);
  for (uint32_t i = 0; i < m->export_count; i++) {
    ZxExport *e = &m->exports[i];
    if (e->descriptor == UINT32_MAX || e->descriptor >= p->descriptor_words) {
      continue;
    }
    char *name = view_text(&v, e->name);
    fputs("-- ", out);
    if (identifier(name)) {
      fputs(name, out);
    } else {
      quoted_text(&v, e->name, out);
    }
    fputs(": ", out);
    free(name);
    type_records_print(runtime, e->descriptor, &budget, written, out);
    fputc('\n', out);
  }
  free(written);
  view_finish(&v);
}

/* ---------- Python ---------- */

static int py_identifier(const char *text) {
  static const char *const words[] = {
      "False",  "None",   "True",    "and",      "as",       "assert", "async",
      "await",  "break",  "class",   "continue", "def",      "del",    "elif",
      "else",   "except", "finally", "for",      "from",     "global", "if",
      "import", "in",     "is",      "lambda",   "nonlocal", "not",    "or",
      "pass",   "raise",  "return",  "try",      "while",    "with",   "yield"};
  int valid = identifier(text) && !strchr(text, '$');
  for (size_t i = 0; valid && i < sizeof words / sizeof *words; i++) {
    valid = strcmp(text, words[i]) != 0;
  }
  return valid;
}

/* A type's name, which in Python can have neither dots nor dollar signs. */
static char *py_name(Views *v, uint32_t index) {
  char *text = view_text(v, index);
  for (char *c = text; *c; c++) {
    if (*c == '.' || *c == '$') {
      *c = '_';
    }
  }
  if (!strcmp(text, "default")) {
    /* A module cannot use one name for a type and a value. */
    text = grow(text, sizeof "_default", 1);
    memcpy(text, "_default", sizeof "_default");
    return text;
  }
  if (!py_identifier(text)) {
    size_t length = strlen(text);
    text = grow(text, length + 2, 1);
    text[length] = '_';
    text[length + 1] = 0;
  }
  return text;
}

static void py_type(Views *v, uint32_t at, FILE *out) {
  ZxProgram *p = v->p;
  if (at >= p->descriptor_words) {
    fputs("Any", out);
    return;
  }
  spend(v, 8);
  switch (p->descriptors[at] & TYPE_RECORD_TAG_MASK) {
  case ZX_TYPE_PARAMETER: {
    char *name = py_name(v, p->descriptors[at + 1]);
    fputs(name, out);
    free(name);
    return;
  }
  case ZX_TYPE_GENERIC:
    py_type(v, p->descriptors[at + 2 + p->descriptors[at + 1]], out);
    return;
  case ZX_TYPE_OVERLOAD:
    fprintf(out, "_Overload%u", at);
    return;
  case ZX_TYPE_TUPLE:
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      unsigned kinds = 0;
      type_views_position(p, p->descriptors[at + 2 + k], &kinds, NULL);
      if (kinds) {
        fputs("tuple[Any, ...]", out); /* Python has no optional positions. */
        return;
      }
    }
    fputs("tuple[", out);
    if (!p->descriptors[at + 1]) {
      fputs("()", out);
    }
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      if (k) {
        fputs(", ", out);
      }
      py_type(v, p->descriptors[at + 2 + k], out);
    }
    fputc(']', out);
    return;
  case ZX_TYPE_SCALAR:
    switch (p->descriptors[at + 1]) {
    case 1:
      fputs("float", out);
      break;
    case 2:
      fputs("bool", out);
      break;
    case 3:
      fputs("str", out);
      break;
    case 0:
    case 7:
      fputs("None", out);
      break;
    case 12:
      fputs("bytes", out);
      break;
    case 11:
      fputs("Awaitable[Any]", out);
      break;
    default:
      fputs("Any", out);
    }
    return;
  case ZX_TYPE_NOTE:
    py_type(v, p->descriptors[at + 1], out);
    return;
  case ZX_TYPE_ARRAY:
    fputs("list[", out);
    py_type(v, p->descriptors[at + 1], out);
    fputc(']', out);
    return;
  case ZX_TYPE_PROMISE:
    fputs("Awaitable[", out);
    py_type(v, p->descriptors[at + 1], out);
    fputc(']', out);
    return;
  case ZX_TYPE_OBJECT: {
    uint32_t name = p->descriptors[at + 1];
    if (name != UINT32_MAX) {
      char *text = py_name(v, name);
      fputs(find_record(v, name) ? text : "Any", out);
      free(text);
      return;
    }
    fputs("dict[str, Any]", out);
    return;
  }
  case ZX_TYPE_FUNCTION: {
    if (function_properties(p, at) != UINT32_MAX) {
      fprintf(out, "_Callable%u", at);
      return;
    }
    uint32_t count = p->descriptors[at + 1];
    uint32_t flags_at = at + 3 + count;
    if (flags_at < p->descriptor_words &&
        (p->descriptors[flags_at] & ZX_TYPE_FN_REST)) {
      fputs("Callable[..., ", out);
      py_type(v, p->descriptors[at + 2 + count], out);
      fputc(']', out);
      return;
    }
    fputs("Callable[[", out);
    for (uint32_t k = 0; k < count; k++) {
      if (k) {
        fputs(", ", out);
      }
      py_type(v, p->descriptors[at + 2 + k], out);
    }
    if (flags_at < p->descriptor_words && (p->descriptors[flags_at] & 2)) {
      /* The packed-arguments bit: the callable accepts any count. */
      fputs("..., ", out);
    }
    fputs("], ", out);
    py_type(v, p->descriptors[at + 2 + count], out);
    fputc(']', out);
    return;
  }
  case ZX_TYPE_UNION:
    for (uint32_t k = 0, count = p->descriptors[at + 1], at2 = at + 2; k < count;
         k++, at2++) {
      if (k) {
        fputs(" | ", out);
      }
      py_type(v, p->descriptors[at2], out);
    }
    return;
  case ZX_TYPE_NAMED: {
    char *text = py_name(v, p->descriptors[at + 1]);
    fputs(find_record(v, p->descriptors[at + 1]) ? text : "Any", out);
    free(text);
    return;
  }
  case ZX_TYPE_ALIAS: {
    char *text = py_name(v, p->descriptors[at + 1]);
    fputs(find_record(v, p->descriptors[at + 1]) ? text : "Any", out);
    free(text);
    return;
  }
  case ZX_TYPE_LITERAL: {
    char *text = view_text(v, p->descriptors[at + 2]);
    fputs("Literal[", out);
    if (p->descriptors[at + 1] == 3) {
      quoted_text(v, p->descriptors[at + 2], out);
    } else if (p->descriptors[at + 1] == 2) {
      /* Python spells its booleans capitalized. */
      fputs(strcmp(text, "false") == 0 ? "False" : "True", out);
    } else {
      fputs(text, out);
    }
    fputc(']', out);
    free(text);
    return;
  }
  default:
    fputs("Any", out);
  }
}

/* Parameters after the first, each written ", name: type". */
static void py_parameters(Views *v, uint32_t at, FILE *out) {
  ZxProgram *p = v->p;
  uint32_t count = p->descriptors[at + 1], flags = p->descriptors[at + 3 + count];
  uint32_t mask = flags & ZX_TYPE_FN_PARAM_FLAGS ? p->descriptors[at + 4 + count] : 0;
  for (uint32_t k = 0; k < count; k++) {
    int rest = (flags & ZX_TYPE_FN_REST) && k + 1 == count;
    fprintf(out, ", %sarg%u: ", rest ? "*" : "", k);
    uint32_t type = p->descriptors[at + 2 + k];
    py_type(v, rest ? p->descriptors[type + 1] : type, out);
    if (type_parameter_optional(mask, k)) {
      fputs(" = ...", out);
    }
  }
  if (flags & 2) {
    fputs(", *args: Any", out);
  }
}

/* A class is called to make an instance: the signature its `new` member has. */
static uint32_t py_signature(Views *v, uint32_t at) {
  ZxProgram *p = v->p;
  if ((p->descriptors[at] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_OBJECT) {
    for (uint32_t k = 0, count = p->descriptors[at + 2]; k < count; k++) {
      uint32_t member = p->descriptors[at + 4 + 3 * k];
      if (construct_member(v, p->descriptors[at + 3 + 3 * k], member) &&
          (p->descriptors[member] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_FUNCTION) {
        return member;
      }
    }
  }
  return at;
}

/* Whether a class body can spell every member of an object record. */
static int py_members(Views *v, uint32_t at) {
  uint32_t count = v->p->descriptors[at + 2];
  int valid = count != 0;
  for (uint32_t k = 0; valid && k < count; k++) {
    char *field = view_text(v, v->p->descriptors[at + 3 + 3 * k]);
    valid = py_identifier(field);
    free(field);
  }
  return valid;
}

void type_views_python(ZxRuntime *runtime, FILE *out) {
  Views v;
  if (!view_start(&v, runtime, NULL, 0)) {
    return;
  }
  ZxProgram *p = v.p;
  ZxModule *m = &p->modules[p->root];
  fputs("# Generated from the ZX01 image descriptor table.\n", out);
  if (v.count || v.callable || v.any || v.literal || v.protocol || v.awaitable ||
      v.parameter_count) {
    fputs("from typing import ", out);
    int first = 1;
    if (v.callable) {
      fputs("Callable", out);
      first = 0;
    }
    if (v.any) {
      fprintf(out, "%sAny", first ? "" : ", ");
      first = 0;
    }
    if (v.literal) {
      fprintf(out, "%sLiteral", first ? "" : ", ");
      first = 0;
    }
    if (v.count) {
      fprintf(out, "%sTypedDict", first ? "" : ", ");
      first = 0;
    }
    if (v.protocol) {
      fprintf(out, "%sProtocol", first ? "" : ", ");
      first = 0;
    }
    if (v.awaitable) {
      fprintf(out, "%sAwaitable", first ? "" : ", ");
      first = 0;
    }
    if (v.parameter_count) {
      fprintf(out, "%sTypeVar", first ? "" : ", ");
      first = 0;
    }
    if (v.overload) {
      fprintf(out, "%soverload", first ? "" : ", ");
    }
    fputc('\n', out);
  }
  for (uint32_t i = 0; i < v.parameter_count; i++) {
    uint32_t name = p->descriptors[v.parameters[i] + 1];
    char *text = py_name(&v, name);
    fprintf(out, "%s = TypeVar(", text);
    quoted_text(&v, name, out);
    fputs(")\n", out);
    free(text);
  }
  for (uint32_t i = 0; i < v.count; i++) {
    free(v.records[i].name);
    v.records[i].name = py_name(&v, p->descriptors[v.records[i].at + 1]);
    if (v.records[i].tag == ZX_TYPE_ALIAS) {
      fprintf(out, "\n\n%s = ", v.records[i].name);
      py_type(&v, p->descriptors[v.records[i].at + 2], out);
      continue;
    }
    if (v.records[i].tag == ZX_TYPE_TEMPLATE) {
      continue; /* An applied generic type reads as Any. */
    }
    uint32_t at = v.records[i].at;
    if (!py_members(&v, at)) {
      fprintf(out, "\n\n%s = dict[str, Any]\n", v.records[i].name);
      continue;
    }
    fprintf(out, "\n\nclass %s(TypedDict):\n", v.records[i].name);
    for (uint32_t k = 0, count = p->descriptors[at + 2], at2 = at + 3; k < count;
         k++, at2 += 3) {
      char *field = view_text(&v, p->descriptors[at2]);
      fprintf(out, "    %s: ", field);
      free(field);
      py_type(&v, p->descriptors[at2 + 1], out);
      fputc('\n', out);
    }
  }
  for (uint32_t at = 0; at < p->descriptor_words; at++) {
    if (!v.seen[at] ||
        (p->descriptors[at] & TYPE_RECORD_TAG_MASK) != ZX_TYPE_OVERLOAD) {
      continue;
    }
    fprintf(out, "\n\nclass _Overload%u(Protocol):\n", at);
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      uint32_t fn = p->descriptors[at + 2 + k];
      if ((p->descriptors[fn] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_GENERIC) {
        fn = p->descriptors[fn + 2 + p->descriptors[fn + 1]];
      }
      if (count > 1) {
        fputs("    @overload\n", out);
      }
      fputs("    def __call__(self", out);
      uint32_t arity = p->descriptors[fn + 1];
      py_parameters(&v, fn, out);
      fputs(") -> ", out);
      py_type(&v, p->descriptors[fn + 2 + arity], out);
      fputs(": ...\n", out);
    }
  }
  for (uint32_t at = 0; at < p->descriptor_words; at++) {
    if (!v.seen[at] ||
        (p->descriptors[at] & TYPE_RECORD_TAG_MASK) != ZX_TYPE_FUNCTION) {
      continue;
    }
    uint32_t properties = function_properties(p, at);
    if (properties == UINT32_MAX) {
      continue;
    }
    fprintf(out, "\n\nclass _Callable%u(Protocol):\n", at);
    int members = py_members(&v, properties);
    for (uint32_t k = 0, count = p->descriptors[properties + 2]; members && k < count;
         k++) {
      uint32_t field_at = properties + 3 + 3 * k;
      char *field = view_text(&v, p->descriptors[field_at]);
      fprintf(out, "    %s: ", field);
      free(field);
      py_type(&v, p->descriptors[field_at + 1], out);
      fputc('\n', out);
    }
    fputs("    def __call__(self", out);
    uint32_t count = p->descriptors[at + 1];
    py_parameters(&v, at, out);
    fputs(") -> ", out);
    py_type(&v, p->descriptors[at + 2 + count], out);
    fputs(": ...\n", out);
  }
  for (uint32_t i = 0; i < v.ref_count; i++) {
    if (!find_record(&v, v.refs[i])) {
      char *name = py_name(&v, v.refs[i]);
      fprintf(out, "\n\n%s: Any = Any\n", name);
      free(name);
    }
  }
  for (uint32_t i = 0; i < m->export_count; i++) {
    ZxExport *e = &m->exports[i];
    if (e->descriptor == UINT32_MAX || e->descriptor >= p->descriptor_words) {
      continue;
    }
    char *name = view_text(&v, e->name);
    if (!py_identifier(name)) {
      free(name); /* A stub has no way to name it. */
      continue;
    }
    uint32_t at = py_signature(&v, e->descriptor);
    if ((p->descriptors[at] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_FUNCTION &&
        function_properties(p, at) == UINT32_MAX) {
      uint32_t count = p->descriptors[at + 1], flags = p->descriptors[at + 3 + count];
      fprintf(out, "\n\ndef %s(", name);
      for (uint32_t k = 0; k < count; k++) {
        int rest = (flags & ZX_TYPE_FN_REST) && k + 1 == count;
        uint32_t type = p->descriptors[at + 2 + k];
        fprintf(out, "%s%sarg%u: ", k ? ", " : "", rest ? "*" : "", k);
        if (!rest) {
          py_type(&v, type, out);
        } else if (p->descriptors[type] == ZX_TYPE_ARRAY) {
          py_type(&v, p->descriptors[type + 1], out);
        } else {
          fputs("Any", out);
        }
      }
      if (flags & 2) {
        /* The packed-arguments bit: the callable accepts any count. */
        fputs(count ? ", *args: Any" : "*args: Any", out);
      }
      fputs(") -> ", out);
      py_type(&v, p->descriptors[at + 2 + count], out);
      fputs(": ...\n", out);
    } else {
      fprintf(out, "\n\n%s: ", name);
      py_type(&v, e->descriptor, out);
      fputc('\n', out);
    }
    free(name);
  }
  view_finish(&v);
}
