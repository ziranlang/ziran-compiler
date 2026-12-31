#include "view_internal.h"

uint32_t view_function_properties(ZxProgram *p, uint32_t at) {
  uint32_t flags_at = at + 3 + p->descriptors[at + 1];
  uint32_t flags = p->descriptors[flags_at];
  return flags & ZX_TYPE_FN_PROPERTIES
             ? p->descriptors[flags_at + 1 + !!(flags & ZX_TYPE_FN_PARAM_FLAGS)]
             : UINT32_MAX;
}

void *view_grow(void *data, size_t count, size_t width) {
  void *p = realloc(data, count * width);
  if (!p) {
    zx_error("out of memory");
  }
  return p;
}

void view_spend(Views *v, size_t bytes) {
  if (*v->left < bytes) {
    zx_error("the types of this image are too large to print");
  }
  *v->left -= bytes;
}

char *view_text(Views *v, uint32_t index) {
  char *text = zx_to_utf8(v->runtime, v->p->strings[index]);
  view_spend(v, strlen(text));
  return text;
}

/* A member named `new` whose type is a signature is what `new` runs. A union
   of one marks an ordinary property that happens to have that name. */
int view_construct_member(Views *v, uint32_t name, uint32_t member) {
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

/* A JS reserved word cannot carry an export declaration; the editor view
   aliases it through a valid binding name. */
int view_reserved_word(const char *name) {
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

/* Whether TEXT is an identifier of ECMAScript. An image's own names follow a
   simpler rule, which also lets symbols like an arrow through. */
int view_identifier(const char *text) {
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
void view_check_type_name(const char *text) {
  size_t length = strlen(text) + 1;
  char *part = view_grow(NULL, length, 1);
  memcpy(part, text, length);
  int valid = 1;
  for (char *at = part, *dot; valid && at; at = dot) {
    dot = strchr(at, '.');
    if (dot) {
      *dot++ = 0;
    }
    valid = view_identifier(at);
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
  char *name = view_grow(NULL, length, 1);
  memcpy(name, text + 1, length - 2);
  name[length - 2] = 0;
  char *key = strstr(name, ": ");
  int kind = 0;
  if (key) {
    *key = 0;
    key += 2;
    if (!strcmp(key, "string") || !strcmp(key, "number") || !strcmp(key, "symbol")) {
      kind = view_identifier(name) ? TYPE_VIEWS_INDEX : 0;
    }
  } else if (!strncmp(name, "Symbol.", 7)) {
    kind = view_identifier(name + 7) ? TYPE_VIEWS_SYMBOL : 0;
  }
  free(name);
  return kind;
}

/* The JSON text gets a heap of its own. The runtime can be a view of another one, which
   nobody disposes. */
void view_quoted_text(Views *v, uint32_t index, FILE *out) {
  ZxRuntime scratch = {0};
  char *text = zx_to_utf8(&scratch,
                          compiler_json_write(&scratch, v->p->strings[index],
                                              "compiler semantics/types/type_views.c"));
  zx_dispose(&scratch);
  view_spend(v, strlen(text));
  fputs(text, out);
  free(text);
}

static void note_ref(Views *v, uint32_t index) {
  if (v->ref_count == v->ref_capacity) {
    v->ref_capacity = v->ref_capacity ? v->ref_capacity * 2 : 16;
    v->refs = view_grow(v->refs, v->ref_capacity, sizeof *v->refs);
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
int view_find_record(const Views *v, uint32_t name) {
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
    v->queue = view_grow(v->queue, v->queue_capacity, sizeof *v->queue);
  }
  v->queue[v->queued++] = at - 1;
}

static void add_record(Views *v, uint32_t at, uint32_t tag) {
  uint32_t name = v->p->descriptors[at + 1];
  if (name >= v->p->string_count) {
    return;
  }
  if (view_find_record(v, name)) {
    return;
  }
  if (v->count == v->capacity) {
    v->capacity = v->capacity ? v->capacity * 2 : 8;
    v->records = view_grow(v->records, v->capacity, sizeof *v->records);
  }
  v->records[v->count++] = (NamedRecord){view_text(v, name), at, tag};
  v->found[name] = v->count;
}

static void collect(Views *v, uint32_t at, int nested) {
  ZxProgram *p = v->p;
  if (at >= p->descriptor_words || v->seen[at]) {
    return;
  }
  v->seen[at] = nested ? VIEW_NESTED : VIEW_ROOT;
  switch (p->descriptors[at] & TYPE_RECORD_TAG_MASK) {
  case ZX_TYPE_PARAMETER:
    v->parameters =
        view_grow(v->parameters, v->parameter_count + 1, sizeof *v->parameters);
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
  case ZX_TYPE_TUPLE:
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      collect(v, p->descriptors[at + 2 + k], 1);
    }
    return;
  case ZX_TYPE_NOTE:
  case ZX_TYPE_ARRAY:
  case ZX_TYPE_PROMISE:
    collect(v, p->descriptors[at + 1], 1);
    return;
  case ZX_TYPE_OBJECT:
    add_record(v, at, ZX_TYPE_OBJECT);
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
    for (uint32_t k = 0, count = p->descriptors[at + 2]; k <= count; k++) {
      collect(v, p->descriptors[at + 3 + k], 1);
    }
    return;
  case ZX_TYPE_APPLICATION:
    follow(v, p->descriptors[at + 1]);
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
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      collect(v, p->descriptors[at + 2 + k], 1);
    }
    return;
  case ZX_TYPE_FUNCTION: {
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
    uint32_t properties = view_function_properties(p, at);
    if (properties != UINT32_MAX) {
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
    return;
  default:
    return;
  }
}

/* Collects a type and every named type it leads to. */
void view_collect_all(Views *v, uint32_t at, int nested) {
  collect(v, at, nested);
  while (v->queued) {
    collect(v, v->queue[--v->queued], 0);
  }
}

void view_open(Views *v, ZxRuntime *runtime, const uint32_t *names, const uint32_t *own,
               uint32_t count) {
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
int view_start(Views *v, ZxRuntime *runtime, const uint32_t *roots,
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
      view_collect_all(v, m->exports[i].descriptor, 0);
    }
  }
  for (uint32_t i = 0; i < root_count; i++) {
    view_collect_all(v, roots[i], 0);
  }
  /* A library lists the named types it exports beside its values. */
  uint32_t listed = type_records_public(p);
  for (uint32_t i = 0; listed != UINT32_MAX && i < p->descriptors[listed + 1]; i++) {
    view_collect_all(v, p->descriptors[listed + 2 + i], 0);
  }
  return 1;
}

void view_finish(Views *v) {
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
      view_collect_all(&v, m->exports[i].descriptor, 0);
    }
  }
  uint32_t *hidden = view_grow(NULL, *count ? *count : 1, sizeof *hidden), found = 0;
  for (uint32_t i = 0; i < *count; i++) {
    if (!v.seen[types[i]]) {
      hidden[found++] = types[i];
      view_collect_all(&v, types[i], 0);
    }
  }
  view_finish(&v);
  *count = found;
  return hidden;
}
