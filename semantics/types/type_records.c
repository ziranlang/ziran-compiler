/* Language-neutral public type descriptors for typed exports.
 *
 * One capture pass mirrors the TypeScript declaration walk in interface.c
 * over the same frontend Type* trees, so both agree on what is public. The
 * output is a flat word table on the ZX program: interned descriptors the
 * image can carry beside each export in any consumer language. Optional
 * parameters outside the single mask word cannot be encoded. */
#include "type_records.h"
#include "view_internal.h"
#include "../../core/frontend.h"
#include "../../frontends/c99/c99.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define TYPE_RECORD_MAX_DEPTH 128
#define PRINT_BUDGET 65536u

typedef struct ParameterScope {
  Node *parameters;
  struct ParameterScope *parent;
} ParameterScope;

/* Capture map: descriptor entries dedupe by their exact word sequence.
 * A builder marks its position, emits one entry's words, and interns from
 * the mark; nested children intern the same way and restore the mark, so a
 * parent's half-built sequence never mixes with a child's words. */
struct TypeRecorder {
  ZxRuntime *runtime;
  ZxProgram *p;
  SourceModule *module;
  Frontend *f;
  uint32_t *offsets;
  uint32_t *lens;
  uint32_t entries, entries_capacity;
  uint32_t first_word; /* where this program's own records begin */
  uint32_t count_base; /* entries merged from imported images before capture */
  uint32_t *slots;     /* descriptor ordinal + 1, 0 = empty */
  uint32_t slot_count;
  uint32_t *pending;
  uint32_t pending_count, pending_capacity;
  /* Declared public types (zxv_type_source text): named shapes by name,
     with state 1 while being captured and 2 once interned, plus declared
     function signatures keyed by export name. */
  char **decl_names;
  uint32_t *decl_offsets;
  unsigned char *decl_state;
  uint32_t decl_count, decl_capacity;
  char **sig_names;
  uint32_t *sig_offsets;
  uint32_t sig_count, sig_capacity;
  ParameterScope *parameters;
  /* Finished types by address. A type is only finished when nothing in it was
     cut short because of the types around it: CUTS counts those places. */
  Type **known_types; /* open addressing, a power of two */
  uint32_t *known_offsets;
  size_t known_count, known_capacity;
  size_t steps;
  size_t lowest; /* The outermost active type that a record omits without its name. */
};

static void *grow(void *data, size_t count, size_t width) {
  if (count > SIZE_MAX / width) {
    zx_error("source size overflow");
  }
  void *p = realloc(data, count * width);
  if (!p) {
    zx_error("out of memory");
  }
  return p;
}

static void emit(TypeRecorder *r, uint32_t word) {
  if (r->pending_count == r->pending_capacity) {
    r->pending_capacity = r->pending_capacity ? r->pending_capacity * 2 : 16;
    r->pending = grow(r->pending, r->pending_capacity, sizeof *r->pending);
  }
  r->pending[r->pending_count++] = word;
}

static uint32_t words_hash(const uint32_t *w, uint32_t n) {
  uint32_t h = 2166136261u;
  for (uint32_t i = 0; i < n; i++) {
    h ^= w[i];
    h *= 16777619u;
  }
  return h;
}

static void rehash(TypeRecorder *r) {
  free(r->slots);
  r->slot_count *= 2;
  r->slots = calloc(r->slot_count, sizeof *r->slots);
  if (!r->slots) {
    zx_error("out of memory");
  }
  for (uint32_t ord = 0; ord < r->entries; ord++) {
    uint32_t at = words_hash(r->p->descriptors + r->offsets[ord], r->lens[ord]) &
                  (r->slot_count - 1);
    while (r->slots[at]) {
      at = (at + 1) & (r->slot_count - 1);
    }
    r->slots[at] = ord + 1;
  }
}

/* Interns pending[mark..] as one entry and restores the mark, whether the
 * sequence was already present or appended. */
static uint32_t intern_at(TypeRecorder *r, uint32_t mark) {
  ZxProgram *p = r->p;
  uint32_t n = r->pending_count - mark;
  uint32_t *seq = r->pending + mark;
  uint32_t at = words_hash(seq, n) & (r->slot_count - 1);
  while (r->slots[at]) {
    uint32_t ord = r->slots[at] - 1;
    if (r->lens[ord] == n &&
        !memcmp(p->descriptors + r->offsets[ord], seq, n * sizeof *seq)) {
      r->pending_count = mark;
      return r->offsets[ord];
    }
    at = (at + 1) & (r->slot_count - 1);
  }
  if (r->entries == r->entries_capacity) {
    r->entries_capacity = r->entries_capacity ? r->entries_capacity * 2 : 64;
    r->offsets = grow(r->offsets, r->entries_capacity, sizeof *r->offsets);
    r->lens = grow(r->lens, r->entries_capacity, sizeof *r->lens);
  }
  if (p->descriptor_words + n < p->descriptor_words) {
    zx_error("too many type descriptors");
  }
  p->descriptors =
      grow(p->descriptors, p->descriptor_words + n, sizeof *p->descriptors);
  memcpy(p->descriptors + p->descriptor_words, seq, n * sizeof *seq);
  uint32_t offset = p->descriptor_words;
  p->descriptor_words += n;
  r->offsets[r->entries] = offset;
  r->lens[r->entries] = n;
  r->slots[at] = ++r->entries;
  r->pending_count = mark;
  if (r->entries * 2 > r->slot_count) {
    rehash(r);
  }
  return offset;
}

static uint32_t scalar(TypeRecorder *r, uint32_t kind) {
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_SCALAR);
  emit(r, kind);
  return intern_at(r, mark);
}

/* An infinite literal has no spelling, so it is any number. An image has no
 * bigint literals either, so those are any bigint. */
static uint32_t literal_record(TypeRecorder *r, Frontend *f, uint32_t kind,
                               const char *text) {
  if (kind == TYPE_BIGINT) {
    return scalar(r, ZX_TYPE_BIGINT);
  }
  if (kind == ZX_NUMBER && !(text[*text == '-'] >= '0' && text[*text == '-'] <= '9')) {
    return scalar(r, ZX_NUMBER);
  }
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_LITERAL);
  emit(r, kind);
  emit(r, frontend_name(f, text));
  return intern_at(r, mark);
}

/* The public name of a declaration, mirroring the declaration walk's
 * recursive_name: the node's own text when it is an exported declaration
 * of this module, otherwise the exported type symbol that declares it. */
static const char *named_of(SourceModule *m, Node *decl) {
  if (!decl) {
    return NULL;
  }
  if (decl->source == &m->source && (decl->flags & F_EXPORT)) {
    return decl->text;
  }
  Scope *scopes[] = {m->scope, m->type_exports};
  for (size_t i = 0; i < 2; i++) {
    for (Symbol *s = scopes[i] ? scopes[i]->symbols : NULL; s; s = s->next) {
      /* C exports can publish types from a separate declaration source. */
      if (s->is_type && (i || (s->declaration->flags & F_EXPORT)) &&
          frontend_resolve(s)->declaration == decl) {
        return s->name;
      }
    }
  }
  return decl->text;
}

static uint32_t named(TypeRecorder *r, Frontend *f, const char *name) {
  if (!name) {
    return scalar(r, ZX_TYPE_UNKNOWN);
  }
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_NAMED);
  emit(r, frontend_name(f, name));
  return intern_at(r, mark);
}

static uint32_t parameter_record(TypeRecorder *r, Frontend *f, const char *name) {
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_PARAMETER);
  emit(r, frontend_name(f, name));
  return intern_at(r, mark);
}

static uint32_t note_record(TypeRecorder *r, uint32_t type, uint32_t kind) {
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_NOTE);
  emit(r, type);
  emit(r, kind);
  emit(r, UINT32_MAX);
  return intern_at(r, mark);
}

static uint32_t readonly_record(TypeRecorder *r, uint32_t list) {
  return note_record(r, list, ZX_TYPE_NOTE_READONLY);
}

static uint32_t array_record(TypeRecorder *r, uint32_t element) {
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_ARRAY);
  emit(r, element);
  return intern_at(r, mark);
}

/* A type parameter with what it extends and what it is when left out. */
static uint32_t variable_record(TypeRecorder *r, uint32_t name, uint32_t constraint,
                                uint32_t otherwise) {
  if (constraint == UINT32_MAX && otherwise == UINT32_MAX) {
    return name;
  }
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_VARIABLE);
  emit(r, name);
  emit(r, (constraint != UINT32_MAX ? ZX_TYPE_VARIABLE_CONSTRAINT : 0u) |
              (otherwise != UINT32_MAX ? ZX_TYPE_VARIABLE_DEFAULT : 0u));
  if (constraint != UINT32_MAX) {
    emit(r, constraint);
  }
  if (otherwise != UINT32_MAX) {
    emit(r, otherwise);
  }
  return intern_at(r, mark);
}

/* The list itself: a rest parameter collects into an array of its own. */
static uint32_t writable_record(TypeRecorder *r, uint32_t at) {
  return r->p->descriptors[at] == ZX_TYPE_NOTE ? r->p->descriptors[at + 1] : at;
}

static uint32_t generic_record(TypeRecorder *r, const uint32_t *parameters,
                               size_t count, uint32_t body) {
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_GENERIC);
  emit(r, (uint32_t)count);
  for (size_t i = 0; i < count; i++) {
    emit(r, parameters[i]);
  }
  emit(r, body);
  return intern_at(r, mark);
}

/* The place of T among the DEPTH active types, or DEPTH. */
static size_t seen_place(Type **seen, size_t depth, const Type *t) {
  size_t i = 0;
  while (i < depth && seen[i] != t) {
    i++;
  }
  return i;
}

static void omit(TypeRecorder *r, size_t place) {
  r->lowest = place < r->lowest ? place : r->lowest;
}

static uint32_t describe(TypeRecorder *, Frontend *, Type *, Type **seen, size_t depth);

enum { TYPE_GENERICS = 64 };

static int mentions_parameter(const TypeRecorder *r, const Node *n) {
  for (; n; n = n->next) {
    if (n->kind == N_TYPE_NAME) {
      for (ParameterScope *s = r->parameters; s; s = s->parent) {
        for (const Node *p = s->parameters; p; p = p->next) {
          if (!strcmp(p->text, n->text)) {
            return 1;
          }
        }
      }
    }
    if (mentions_parameter(r, n->items) || mentions_parameter(r, n->a) ||
        mentions_parameter(r, n->b) || mentions_parameter(r, n->c) ||
        mentions_parameter(r, n->d) || mentions_parameter(r, n->annotation)) {
      return 1;
    }
  }
  return 0;
}

/* Whether the written type N is chosen by an argument that is not known yet, as in
 * `T extends string ? A : B` or `keyof T`. No record says that, and the shape the
 * parameter's constraint gives would refuse correct programs. */
static int depends_on_argument(const TypeRecorder *r, const Node *n) {
  static const char *const chosen[] = {
      "Awaited",  "Exclude",    "Extract",          "InstanceType", "NonNullable",
      "Omit",     "Parameters", "Partial",          "Pick",         "Readonly",
      "Required", "ReturnType", "ThisParameterType"};
  if (!r->parameters || !n) {
    return 0;
  }
  switch (n->kind) {
  case N_TYPE_CONDITIONAL:
  case N_TYPE_INDEX:
  case N_TYPE_KEYOF: {
    Node one = *n;
    one.next = NULL;
    return mentions_parameter(r, &one);
  }
  case N_TYPE_OBJECT:
    /* The members of an object are looked at one by one. */
    for (const Node *member = n->items; member; member = member->next) {
      if ((member->flags & F_MAPPED) && mentions_parameter(r, member)) {
        return 1;
      }
    }
    return 0;
  case N_TYPE_NAME: {
    if (!n->items || !mentions_parameter(r, n->items)) {
      return 0;
    }
    for (size_t i = 0; i < sizeof chosen / sizeof *chosen; i++) {
      if (!strcmp(n->text, chosen[i])) {
        return 1;
      }
    }
    Symbol *s = r->module
                    ? frontend_resolve(frontend_find(r->module->scope, n->text, 1))
                    : NULL;
    Node *decl = s ? s->declaration : NULL;
    if (decl && decl->kind == N_TYPE && decl->type_parameters) {
      TypeRecorder inner = *r;
      ParameterScope scope = {decl->type_parameters, NULL};
      inner.parameters = &scope;
      inner.module = NULL; /* One step: an alias of itself must end. */
      if (depends_on_argument(&inner, decl->annotation)) {
        return 1;
      }
    }
    for (const Node *item = n->items; item; item = item->next) {
      if (depends_on_argument(r, item)) {
        return 1;
      }
    }
    return 0;
  }
  case N_TYPE_FUNCTION:
    /* So are the parts of a generic signature, the only kind that keeps its text. */
    for (const Node *p = n->type_parameters ? NULL : n->items; p; p = p->next) {
      if (depends_on_argument(r, p->annotation)) {
        return 1;
      }
    }
    return !n->type_parameters && depends_on_argument(r, n->a);
  default:
    for (const Node *item = n->items; item; item = item->next) {
      if (depends_on_argument(r, item)) {
        return 1;
      }
    }
    return depends_on_argument(r, n->a) || depends_on_argument(r, n->b);
  }
}

/* The type of a member or a part of a signature that was written as SYNTAX. */
static uint32_t describe_written(TypeRecorder *r, Frontend *f, Type *t,
                                 const Node *syntax, Type **seen, size_t depth) {
  return depends_on_argument(r, syntax) ? scalar(r, ZX_TYPE_UNKNOWN)
                                        : describe(r, f, t, seen, depth);
}

/* The records of a declaration's type parameters. SCOPE is where they are bound. */
static size_t type_generics(TypeRecorder *r, Frontend *f, Scope *scope,
                            Node *parameters, Type **seen, size_t depth,
                            uint32_t *generics) {
  size_t count = 0;
  for (Node *p = parameters; p; p = p->next) {
    if (count == TYPE_GENERICS) {
      zx_error("a public type has more than %d type parameters", TYPE_GENERICS);
    }
    uint32_t name = parameter_record(r, f, p->text),
             bound[2] = {UINT32_MAX, UINT32_MAX};
    Node *written[] = {p->annotation, p->a};
    for (size_t i = 0; i < 2; i++) {
      if (written[i] && (written[i]->type || scope)) {
        bound[i] = describe_written(r, f, frontend_type(f, scope, written[i]),
                                    written[i], seen, depth);
      }
    }
    generics[count++] = variable_record(r, name, bound[0], bound[1]);
  }
  return count;
}

/* The declaration that names a record: an interface, an object type alias or an
 * exported class, whose instances share its name. NULL when nothing does. */
static Node *naming_declaration(const Type *t) {
  Node *decl = t->syntax;
  if (decl && decl->kind == N_TYPE_OBJECT && (decl->flags & F_CLASS) && decl->symbol) {
    decl = decl->symbol->declaration;
    Node *body = decl && decl->kind == N_BIND ? decl->b : decl;
    return decl && (decl->flags & F_EXPORT) && decl->text && body &&
                   !body->type_parameters
               ? decl
               : NULL;
  }
  return decl && (decl->kind == N_INTERFACE || decl->kind == N_TYPE) &&
                 !decl->type_parameters
             ? decl
             : NULL;
}

/* CONSTRUCT is the signature `new` runs, UINT32_MAX for a value without one.
 * It is stored first, as a member named `new`. */
static uint32_t object_record(TypeRecorder *r, Frontend *f, Type *t, Type **seen,
                              size_t depth, uint32_t construct) {
  uint32_t mark = r->pending_count;

  const struct {
    const char *name;
    Type *type;
    unsigned readonly;
  } indexers[] = {{"[key: string]", t->element, t->readonly_string_index},
                  {"[index: number]", t->number_index, t->readonly_number_index},
                  {"[key: symbol]", t->symbol_index, t->readonly_symbol_index}};

  uint32_t count = construct != UINT32_MAX;
  for (size_t i = 0; i < 3; i++) {
    count += indexers[i].type != NULL;
  }
  for (Symbol *p = t->properties; p; p = p->next) {
    count++;
  }
  Node *decl = naming_declaration(t);
  emit(r, ZX_TYPE_OBJECT);
  if (decl) {
    const char *name = named_of(r->module, decl);
    emit(r, name ? frontend_name(f, name) : UINT32_MAX);
  } else {
    emit(r, UINT32_MAX);
  }
  emit(r, count);
  if (construct != UINT32_MAX) {
    emit(r, frontend_name(f, "new"));
    emit(r, construct);
    emit(r, 0);
  }
  for (size_t i = 0; i < 3; i++) {
    if (indexers[i].type) {
      emit(r, frontend_name(f, indexers[i].name));
      emit(r, describe(r, f, indexers[i].type, seen, depth));
      emit(r, 1u | (indexers[i].readonly ? 2u : 0u));
    }
  }
  for (Symbol *p = t->properties; p; p = p->next) {
    emit(r, frontend_name(f, p->name));
    uint32_t type = describe_written(
        r, f, p->type, p->declaration ? p->declaration->annotation : NULL, seen, depth);
    if (!strcmp(p->name, "new") && p->type && p->type->kind == ZX_FUNCTION) {
      /* An ordinary property that happens to be called `new`. A union of one
         keeps it apart from a construct signature. */
      uint32_t at = r->pending_count;
      emit(r, ZX_TYPE_UNION);
      emit(r, 1);
      emit(r, type);
      type = intern_at(r, at);
    }
    emit(r, type);
    int readonly = p->declaration && (p->declaration->flags & F_READONLY);
    emit(r, (p->optional ? 1u : 0u) | (readonly ? 2u : 0u));
  }
  return intern_at(r, mark);
}

static uint32_t optional_parameter_bit(TypeRecorder *r, size_t index) {
  if (index >= 32) {
    zx_error("ZX01 optional parameter index %zu exceeds the mask range 0..31 in %s",
             index, r->module && r->module->path ? r->module->path : "module");
  }
  return UINT32_C(1) << index;
}

/* OWN are the value's properties; CONSTRUCT is the signature of `new` for a
 * value that can also be called, or UINT32_MAX. */
static uint32_t function_record(TypeRecorder *r, Frontend *f, Type *t, Type **seen,
                                size_t depth, Symbol *own, uint32_t construct) {
  ParameterScope *previous_parameters = r->parameters;
  Node *parameters = t->syntax ? t->syntax->type_parameters : NULL;
  size_t generic_count = 0;
  uint32_t generics[TYPE_GENERICS];
  const Node *result = NULL, *input = NULL;
  if (parameters && t->syntax->kind == N_FUNCTION) {
    input = t->syntax->items;
    result = t->syntax->annotation;
  } else if (parameters && t->syntax->kind == N_TYPE_FUNCTION) {
    input = t->syntax->items;
    result = t->syntax->a;
  }
  if (input && input->a && input->a->kind == N_NAME &&
      !strcmp(input->a->text, "this")) {
    input = input->next;
  }
  ParameterScope scope = {parameters, previous_parameters};
  r->parameters = &scope;
  generic_count = type_generics(r, f, t->syntax ? t->syntax->scope : NULL, parameters,
                                seen, depth, generics);
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_FUNCTION);
  emit(r, (uint32_t)t->arity);
  uint32_t optional_mask = 0;
  for (size_t i = 0; i < t->arity; i++, input = input ? input->next : NULL) {
    Type *each = t->parameters[i];
    const Node *written = input ? input->annotation : NULL;
    if (t->rest && i + 1 == t->arity &&
        !(each->syntax && each->syntax->kind == N_TYPE_PARAMETER && each->element &&
          each->element->kind == ZX_ARRAY)) {
      /* A rest parameter reads as an array of its element type, unless a type
       * parameter stands for the whole list. */
      emit(r, array_record(r, describe_written(r, f, each, written, seen, depth)));
    } else {
      /* A bound signature may have required positions after the first
         optional bit. Its call threshold cannot reconstruct the mask. */
      if (t->descriptor_optional_mask
              ? type_parameter_optional(t->descriptor_optional_mask, i)
              : i >= t->required) {
        optional_mask |= optional_parameter_bit(r, i);
      }
      uint32_t parameter = describe_written(r, f, each, written, seen, depth);
      emit(r, t->rest && i + 1 == t->arity ? writable_record(r, parameter) : parameter);
    }
  }
  int guard = (t->predicate || t->assertion) && t->predicate_parameter < t->arity;
  if (guard) {
    emit(r, scalar(r, t->assertion ? ZX_VOID : ZX_BOOLEAN));
  } else {
    emit(r, describe_written(r, f, t->result, result, seen, depth));
  }
  uint32_t properties = UINT32_MAX;
  if (own || construct != UINT32_MAX) {
    Type record = {.kind = ZX_OBJECT, .properties = own};
    properties = object_record(r, f, &record, seen, depth, construct);
  }
  uint32_t flags = t->takes_arguments ? 2u : t->rest && t->arity ? ZX_TYPE_FN_REST : 0u;
  if (properties != UINT32_MAX) {
    flags |= ZX_TYPE_FN_PROPERTIES;
  }
  uint32_t proved = UINT32_MAX;
  if (guard) {
    flags |= ZX_TYPE_FN_GUARD;
    proved = t->predicate ? describe(r, f, t->predicate, seen, depth) : UINT32_MAX;
  }
  emit(r, flags | (optional_mask ? ZX_TYPE_FN_PARAM_FLAGS : 0u));
  if (optional_mask) {
    emit(r, optional_mask);
  }
  if (properties != UINT32_MAX) {
    emit(r, properties);
  }
  if (guard) {
    emit(r, (uint32_t)t->predicate_parameter);
    emit(r, t->assertion ? 1 : 0);
    emit(r, proved);
  }
  uint32_t body = intern_at(r, mark);
  r->parameters = previous_parameters;
  return generic_count ? generic_record(r, generics, generic_count, body) : body;
}

static int constructs(const Type *fn, int construct) {
  /* Only its body uses the implementation signature of an overloaded function. */
  if (fn->next && fn->syntax && fn->syntax->kind == N_FUNCTION && fn->syntax->c) {
    return 0;
  }
  return construct ? fn->constructor : !fn->constructor || fn->callable_constructor;
}

/* The properties written with FN, a signature of T. The first ordinary call
 * carries those a construct signature ahead of it holds. */
static Symbol *own_properties(const Type *t, const Type *fn, int construct) {
  const Type *first = t;
  while (first && !constructs(first, 0)) {
    first = first->next;
  }
  return construct                        ? NULL
         : !fn->properties && fn == first ? t->properties
                                          : fn->properties;
}

/* The signatures a value offers to `new`, or to an ordinary call: one record,
 * or an ordered overload. UINT32_MAX when it has none. */
static uint32_t signature_records(TypeRecorder *r, Frontend *f, Type *t, Type **seen,
                                  size_t depth, int construct, uint32_t with) {
  size_t count = 0;
  Type *only = NULL;
  for (Type *fn = t; fn; fn = fn->next) {
    if (constructs(fn, construct)) {
      only = fn;
      count++;
    }
  }
  if (count < 2) {
    return only ? function_record(r, f, only, seen, depth,
                                  own_properties(t, only, construct), with)
                : UINT32_MAX;
  }
  /* Overloads preserve selection order separately from value unions.
     Repeated identical signatures have no extra selection behavior. */
  uint32_t *members = grow(NULL, count, sizeof *members);
  size_t distinct = 0;
  for (Type *fn = t; fn; fn = fn->next) {
    if (!constructs(fn, construct)) {
      continue;
    }
    uint32_t member =
        function_record(r, f, fn, seen, depth, own_properties(t, fn, construct),
                        distinct ? UINT32_MAX : with);
    size_t i = 0;
    while (i < distinct && members[i] != member) {
      i++;
    }
    if (i == distinct) {
      members[distinct++] = member;
    }
  }
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_OVERLOAD);
  emit(r, (uint32_t)distinct);
  for (size_t i = 0; i < distinct; i++) {
    emit(r, members[i]);
  }
  free(members);
  return intern_at(r, mark);
}

/* The parameter of a method of T, or NULL. */
static Type *method_input(Type *t, const char *name) {
  for (Symbol *p = t->properties; p; p = p->next) {
    if (!strcmp(p->name, name)) {
      return p->type && p->type->kind == ZX_FUNCTION && p->type->arity
                 ? p->type->parameters[0]
                 : NULL;
    }
  }
  return NULL;
}

/* An object that is iterated: its name, and what it yields, returns and is sent. */
static uint32_t iteration_type(TypeRecorder *r, Frontend *f, Type *t, Type **seen,
                               size_t depth) {
  Type *arguments[] = {t->result, NULL, NULL};
  if (!strcmp(t->name, "Generator")) {
    arguments[1] = method_input(t, "return");
    arguments[2] = method_input(t, "next");
  }
  uint32_t count = arguments[1] && arguments[2] ? 3 : 1;
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_APPLICATION);
  emit(r, frontend_name(f, t->name));
  emit(r, count);
  for (uint32_t i = 0; i < count; i++) {
    emit(r, describe(r, f, arguments[i], seen, depth));
  }
  return intern_at(r, mark);
}

static int iteration_name(const char *name) {
  static const char *const names[] = {"Generator",     "Iterator",
                                      "Iterable",      "AsyncGenerator",
                                      "AsyncIterator", "AsyncIterable"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (!strcmp(name, names[i])) {
      return 1;
    }
  }
  return 0;
}

/* A type the source language has: its name, and the arguments of a collection. */
static uint32_t language_type(TypeRecorder *r, Frontend *f, Type *t, Type **seen,
                              size_t depth) {
  Type **arguments = t->collection_arguments;
  uint32_t count = arguments ? 1 + !!arguments[1] : 0;
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_APPLICATION);
  emit(r, frontend_name(f, t->name));
  emit(r, count);
  for (uint32_t i = 0; i < count; i++) {
    emit(r, describe(r, f, arguments[i], seen, depth));
  }
  return intern_at(r, mark);
}

/* A generic declaration of the library by name, with the arguments T has. */
/* Whether OWNER is a generic interface, a generic alias or the instance type of a
 * generic class, which has no symbol of its own. */
static int generic_declaration(const Node *owner) {
  return owner && owner->type_parameters &&
         (owner->kind == N_INTERFACE || owner->kind == N_TYPE) &&
         (owner->symbol || owner->flags & F_TEMPLATE);
}

static uint32_t application_record(TypeRecorder *r, Frontend *f, Type *t, Node *decl,
                                   Type **seen, size_t depth) {
  const char *name = named_of(r->module, decl);
  if (!name || type_views_builtin(name)) {
    return scalar(r, ZX_TYPE_UNKNOWN);
  }
  uint32_t count = 0;
  for (Node *p = decl->type_parameters; p; p = p->next) {
    count++;
  }
  uint32_t mark = r->pending_count;
  Node *use = t->scope->owner;
  Node *written = use->kind == N_TYPE_NAME ? use->items : NULL;
  emit(r, ZX_TYPE_APPLICATION);
  emit(r, frontend_name(f, name));
  emit(r, count);
  for (Node *p = decl->type_parameters; p; p = p->next) {
    Symbol *argument = written ? NULL : frontend_find(t->scope, p->text, 1);
    Type *type = written ? written->type : argument ? argument->type : NULL;
    written = written ? written->next : NULL;
    emit(r, describe(r, f, type, seen, depth));
  }
  return intern_at(r, mark);
}

/* The generic declaration that T applies. T may be an application that nothing has
 * expanded yet, with an argument for each parameter. */
static Node *application_of(const Type *t) {
  Node *owner = t->scope ? t->scope->owner : NULL;
  if (owner && owner->kind == N_TYPE_NAME && owner->symbol) {
    Node *decl = owner->symbol->declaration;
    Node *p = decl ? decl->type_parameters : NULL, *a = owner->items;
    for (; p && a && a->type; p = p->next, a = a->next) {
    }
    owner = p || a ? NULL : decl;
  }
  return generic_declaration(owner) ? owner : NULL;
}

/* One position of a tuple. A rest position holds the list it collects. */
static uint32_t position_record(TypeRecorder *r, Frontend *f, Node *item, Type **seen,
                                size_t depth) {
  Type *written = item->a ? item->a->type : NULL;
  if (item->kind != N_TYPE_TUPLE_ITEM) {
    return describe(r, f, item->type, seen, depth);
  }
  if (!(item->flags & F_REST)) {
    return note_record(r, describe(r, f, written ? written : item->type, seen, depth),
                       ZX_TYPE_NOTE_OPTIONAL);
  }
  int variable =
      written && written->syntax && written->syntax->kind == N_TYPE_PARAMETER;
  uint32_t list = variable ? describe(r, f, written, seen, depth)
                           : array_record(r, describe(r, f, item->type, seen, depth));
  return note_record(r, list, ZX_TYPE_NOTE_REST);
}

static uint32_t describe_type(TypeRecorder *r, Frontend *f, Type *t, Type **seen,
                              size_t depth) {
  if (!t) {
    return scalar(r, ZX_TYPE_UNKNOWN);
  }
  /* An application of a generic declaration is written out once. Inside itself it
   * keeps only its name, or a list of lists would never end. So does an exported one
   * inside another: classes that name each other would be written in every order.
   * Only those written out are expanded: each holds the next ones. */
  Node *application = application_of(t);
  if (application) {
    for (size_t i = 0; i < depth; i++) {
      Node *around = seen[i]->scope ? seen[i]->scope->owner : NULL;
      if (around == application ||
          (application->flags & F_EXPORT && generic_declaration(around))) {
        uint32_t written = application_record(r, f, t, application, seen, depth);
        if (r->p->descriptors[written] != ZX_TYPE_APPLICATION) {
          omit(r, i);
        }
        return written;
      }
    }
  }
  t = frontend_expand_application(f, t);
  Node *decl = naming_declaration(t);
  /* A named recursive edge refers to the exported declaration beside the
   * value; anything else keeps the honest unknown. */
  if (depth && t->kind == ZX_OBJECT && decl) {
    for (Symbol *property = t->properties; property; property = property->next) {
      size_t place = seen_place(seen, depth, property->type);
      if (place < depth) {
        if (seen_place(seen, depth, t) == depth && !(decl->flags & F_EXPORT)) {
          omit(r, place);
        }
        return named(r, f, named_of(r->module, decl));
      }
    }
  }
  size_t active = seen_place(seen, depth, t);
  if (active < depth) {
    if (!decl || t->kind != ZX_OBJECT) {
      omit(r, active);
    }
    return decl ? named(r, f, named_of(r->module, decl)) : scalar(r, ZX_TYPE_UNKNOWN);
  }
  if (depth == TYPE_RECORD_MAX_DEPTH) {
    omit(r, 0);
    return scalar(r, ZX_TYPE_UNKNOWN);
  }
  seen[depth++] = t;
  if (t->kind == TYPE_BIGINT) {
    return scalar(r, ZX_TYPE_BIGINT);
  }
  if (t->library_name) {
    if (!strcmp(t->library_name, "Uint8Array")) {
      return scalar(r, ZX_TYPE_BYTES);
    }
    return scalar(r, ZX_TYPE_UNKNOWN);
  }
  if (t->syntax && t->syntax->kind == N_TYPE_PARAMETER) {
    for (ParameterScope *s = r->parameters; s; s = s->parent) {
      for (Node *p = s->parameters; p; p = p->next) {
        if (p == t->syntax) {
          return parameter_record(r, f, p->text);
        }
      }
    }
    return scalar(r, ZX_TYPE_UNKNOWN);
  }
  if (t->numeric_view && t->name) {
    if (!strcmp(t->name, "Uint8Array")) {
      return scalar(r, ZX_TYPE_BYTES);
    }
    return language_type(r, f, t, seen, depth);
  }
  if (t->kind == ZX_OBJECT &&
      (t->collection_arguments ||
       (!decl && t->name &&
        (!strcmp(t->name, "Date") || !strcmp(t->name, "RegExp"))))) {
    return language_type(r, f, t, seen, depth);
  }
  if (t->kind == ZX_OBJECT && t->result && t->name && !decl &&
      iteration_name(t->name)) {
    return iteration_type(r, f, t, seen, depth);
  }
  if (t->kind == TYPE_PROMISE) {
    if (!t->element) {
      return scalar(r, ZX_PROMISE);
    }
    uint32_t element = describe(r, f, t->element, seen, depth);
    uint32_t mark = r->pending_count;
    emit(r, ZX_TYPE_PROMISE);
    emit(r, element);
    return intern_at(r, mark);
  }
  if (t->kind == TYPE_UNKNOWN) {
    return scalar(r, ZX_TYPE_TOP);
  }
  if (t->kind == TYPE_LITERAL && t->element && t->name) {
    return literal_record(r, f, (uint32_t)t->element->kind, t->name);
  }
  if (t->kind == TYPE_NEVER || t->kind == TYPE_SYMBOL ||
      t->kind == TYPE_NON_PRIMITIVE) {
    return scalar(r, t->kind == TYPE_NEVER    ? ZX_TYPE_NEVER
                     : t->kind == TYPE_SYMBOL ? ZX_TYPE_SYMBOL
                                              : ZX_TYPE_NON_PRIMITIVE);
  }
  if (t->kind == TYPE_ANY || t->kind == TYPE_ELEMENT || t->kind == TYPE_LITERAL) {
    return scalar(r, ZX_TYPE_UNKNOWN);
  }
  if (t->kind == TYPE_UNION) {
    /* Arrays of records produce a left-associated union; walk it exactly
     * like the declaration walk, including the cycle stop. */
    size_t count = 1;
    Type *slow = t;
    for (Type *part = t; part->kind == TYPE_UNION;) {
      part = part->element;
      if (++count % 2) {
        slow = slow->element;
      }
      if (slow == part) {
        return scalar(r, ZX_TYPE_UNKNOWN);
      }
    }
    Type *pair[2];
    Type **members = count == 2 ? pair : grow(NULL, count, sizeof *members);
    Type *walk = t;
    for (size_t i = count - 1; i; i--) {
      members[i] = walk->result;
      walk = walk->element;
    }
    members[0] = walk;
    uint32_t mark = r->pending_count;
    emit(r, ZX_TYPE_UNION);
    emit(r, (uint32_t)count);
    for (size_t i = 0; i < count; i++) {
      emit(r, describe(r, f, members[i], seen, depth));
    }
    uint32_t at = intern_at(r, mark);
    if (members != pair) {
      free(members);
    }
    return at;
  }
  if (t->kind == ZX_ARRAY && t->readonly_array) {
    Type list = *t;
    list.readonly_array = 0;
    return readonly_record(r, describe_type(r, f, &list, seen, depth));
  }
  if (t->kind == ZX_ARRAY) {
    if (t->syntax && t->syntax->kind == N_TYPE_TUPLE) {
      size_t positions = 0;
      for (Node *item = t->syntax->items; item; item = item->next) {
        positions++;
      }
      uint32_t mark = r->pending_count;
      emit(r, ZX_TYPE_TUPLE);
      emit(r, (uint32_t)positions);
      for (Node *item = t->syntax->items; item; item = item->next) {
        emit(r, position_record(r, f, item, seen, depth));
      }
      return intern_at(r, mark);
    }
    /* Array augmentation fields (`Array<T> & {...}`) have no vocabulary. */
    return array_record(r, describe(r, f, t->element, seen, depth));
  }
  if (t->kind == ZX_OBJECT) {
    return object_record(r, f, t, seen, depth, UINT32_MAX);
  }
  if (t->kind == ZX_FUNCTION) {
    /* A class is an object with a `new` member and its static properties. A
     * value that can also be called keeps `new` among the call's properties. */
    uint32_t construct = signature_records(r, f, t, seen, depth, 1, UINT32_MAX);
    uint32_t call = signature_records(r, f, t, seen, depth, 0, construct);
    if (call != UINT32_MAX) {
      return call;
    }
    Type record = {.kind = ZX_OBJECT, .properties = t->properties};
    return object_record(r, f, &record, seen, depth, construct);
  }
  if (t->kind == ZX_VOID && t->name) {
    /* `undefined` is a value a caller may keep; `void` is a result to ignore. */
    return scalar(r, ZX_TYPE_UNDEFINED);
  }
  if (t->kind <= ZX_PROMISE) {
    return scalar(r, (uint32_t)t->kind);
  }
  return scalar(r, ZX_TYPE_UNKNOWN);
}

static size_t known_slot(const TypeRecorder *r, const Type *t) {
  size_t at = ((uintptr_t)t >> 4) * 2654435761u & (r->known_capacity - 1);
  while (r->known_types[at] && r->known_types[at] != t) {
    at = (at + 1) & (r->known_capacity - 1);
  }
  return at;
}

static void know(TypeRecorder *r, Type *t, uint32_t offset) {
  if (r->known_count * 2 >= r->known_capacity) {
    Type **types = r->known_types;
    uint32_t *offsets = r->known_offsets;
    size_t capacity = r->known_capacity;
    r->known_capacity = capacity ? capacity * 2 : 256;
    r->known_types = calloc(r->known_capacity, sizeof(Type *));
    r->known_offsets = calloc(r->known_capacity, sizeof *r->known_offsets);
    if (!r->known_types || !r->known_offsets) {
      zx_error("out of memory");
    }
    for (size_t i = 0; i < capacity; i++) {
      if (types[i]) {
        size_t at = known_slot(r, types[i]);
        r->known_types[at] = types[i];
        r->known_offsets[at] = offsets[i];
      }
    }
    free(types);
    free(offsets);
  }
  size_t at = known_slot(r, t);
  r->known_count += !r->known_types[at];
  r->known_types[at] = t;
  r->known_offsets[at] = offset;
}

/* The generic declaration that T applies, or NULL. */
static Node *applied_declaration(const Type *t) {
  Node *owner = t->kind == ZX_OBJECT && t->scope ? t->scope->owner : NULL;
  return generic_declaration(owner) ? owner : NULL;
}

/* Whether a declaration around SCOPE has type parameters that its types can name. */
static int inside_generic(const Scope *scope) {
  for (; scope; scope = scope->parent) {
    if (scope->owner && scope->owner->type_parameters) {
      return 1;
    }
  }
  return 0;
}

/* An interface or a class without type parameters, with none around it. Substitution
 * cannot change it, and its members can lead through all types of a library. */
static int plain_declaration(const Type *t) {
  const Node *decl = t->kind == ZX_OBJECT ? t->syntax : NULL;
  if (!decl || !decl->symbol || decl->type_parameters ||
      (decl->kind != N_INTERFACE &&
       (decl->kind != N_TYPE_OBJECT || !(decl->flags & F_CLASS)))) {
    return 0;
  }
  const Node *named = decl->symbol->declaration;
  const Node *body = named && named->kind == N_BIND ? named->b : named;
  return body && !body->type_parameters && !inside_generic(decl->symbol->scope);
}

/* Whether T cannot stand for the parameters of a signature around it: a plain type, an
 * exported declaration without parameters, or a generic one applied to such types. */
static int closed_type(const Type *t, size_t depth) {
  if (!t || depth == TYPE_GENERICS) {
    return 0;
  }
  if (t->kind < ZX_OBJECT) {
    return 1;
  }
  if (plain_declaration(t)) {
    return 1;
  }
  Node *decl = t->kind == ZX_OBJECT ? naming_declaration(t) : NULL;
  if (decl) {
    return (decl->flags & F_EXPORT) != 0;
  }
  Node *owner = applied_declaration(t);
  if (!owner || !(owner->flags & F_EXPORT)) {
    return 0;
  }
  for (Node *p = owner->type_parameters; p; p = p->next) {
    Symbol *argument = frontend_find(t->scope, p->text, 1);
    if (!argument || !closed_type(argument->type, depth + 1)) {
      return 0;
    }
  }
  return 1;
}

static uint32_t describe(TypeRecorder *r, Frontend *f, Type *t, Type **seen,
                         size_t depth) {
  /* Inside a generic signature a type may stand for its parameters. */
  int lasting = t && t->kind >= ZX_OBJECT, open = 0;
  for (ParameterScope *s = r->parameters; s; s = s->parent) {
    open |= s->parameters != NULL;
  }
  lasting = lasting && (!open || closed_type(t, 0));
  if (lasting && r->known_capacity) {
    size_t at = known_slot(r, t);
    if (r->known_types[at]) {
      return r->known_offsets[at];
    }
  }
  if (r->steps++ == 4000000) {
    zx_error("the exported types of %s are too entangled to write down",
             r->module && r->module->path ? r->module->path : "this module");
  }
  size_t outer = r->lowest;
  r->lowest = SIZE_MAX;
  uint32_t offset = describe_type(r, f, t, seen, depth),
           tag = r->p->descriptors[offset];
  /* A record that omits nothing of the types around it is the same everywhere. A mere
   * reference back to T by its name is not its record. */
  int reference = (tag == ZX_TYPE_NAMED || tag == ZX_TYPE_APPLICATION) &&
                  (naming_declaration(t) || application_of(t));
  if (lasting && r->lowest >= depth && !reference) {
    know(r, t, offset);
  }
  omit(r, outer);
  return offset;
}

TypeRecorder *type_records_start(ZxRuntime *runtime) {
  TypeRecorder *r = calloc(1, sizeof *r);
  if (!r) {
    zx_error("out of memory");
  }
  r->runtime = runtime;
  r->lowest = SIZE_MAX;
  r->p = &runtime->program;
  r->count_base = r->p->descriptor_count;
  r->first_word = r->p->descriptor_words;
  r->slot_count = 256;
  r->slots = calloc(r->slot_count, sizeof *r->slots);
  if (!r->slots) {
    zx_error("out of memory");
  }
  return r;
}

/* Entries are self-delimiting by tag, so one sequential walk covers the
   table. Returns the next entry's offset, 0 when the table ends or a
   validated reader would never have produced the shape. */
uint32_t type_records_next(ZxProgram *p, uint32_t at) {
  if (at + 2 > p->descriptor_words) {
    return 0;
  }
  uint32_t next;
  switch (p->descriptors[at] & TYPE_RECORD_TAG_MASK) {
  case ZX_TYPE_OBJECT:
    next = at + 3 + 3 * p->descriptors[at + 2];
    break;
  case ZX_TYPE_PARAMETER:
  case ZX_TYPE_NAMED:
  case ZX_TYPE_SCALAR:
  case ZX_TYPE_ARRAY:
  case ZX_TYPE_PROMISE:
    next = at + 2;
    break;
  case ZX_TYPE_FUNCTION:
    /* A signature with optional parameters carries one extra word of
       per-parameter optional bits behind its flags. */
    next = at + 4 + p->descriptors[at + 1] +
           zx_type_function_extra(p->descriptors[at + 3 + p->descriptors[at + 1]]);
    break;
  case ZX_TYPE_GENERIC:
    next = at + 3 + p->descriptors[at + 1];
    break;
  case ZX_TYPE_NOTE:
    next = at + 4;
    break;
  case ZX_TYPE_TEMPLATE:
    next = at + 4 + p->descriptors[at + 2];
    break;
  case ZX_TYPE_APPLICATION:
    next = at + 3 + p->descriptors[at + 2];
    break;
  case ZX_TYPE_VARIABLE:
    next = at + 3 + (p->descriptors[at + 2] & 1) + (p->descriptors[at + 2] >> 1);
    break;
  case ZX_TYPE_INTERSECTION:
  case ZX_TYPE_PUBLIC:
  case ZX_TYPE_TUPLE:
  case ZX_TYPE_OVERLOAD:
  case ZX_TYPE_UNION:
    next = at + 2 + p->descriptors[at + 1];
    break;
  case ZX_TYPE_ALIAS:
  case ZX_TYPE_LITERAL:
    next = at + 3;
    break;
  default:
    return 0;
  }
  return next > at && next <= p->descriptor_words ? next : 0;
}

/* Visits the words of the record at AT that hold offsets of other records. */
static void walk_children(ZxProgram *p, uint32_t at, void *ctx,
                          void (*visit)(void *, uint32_t *)) {
  uint32_t *record = p->descriptors + at, first = 0, count = 0, step = 1;
  switch (record[0] & TYPE_RECORD_TAG_MASK) {
  case ZX_TYPE_ARRAY:
  case ZX_TYPE_NOTE:
  case ZX_TYPE_PROMISE:
    first = 1;
    count = 1;
    break;
  case ZX_TYPE_ALIAS:
    first = 2;
    count = 1;
    break;
  case ZX_TYPE_OBJECT:
    first = 4;
    count = record[2];
    step = 3;
    break;
  case ZX_TYPE_FUNCTION: {
    uint32_t flags = record[3 + record[1]];
    if (flags & ZX_TYPE_FN_PROPERTIES) {
      visit(ctx, record + 4 + record[1] + !!(flags & ZX_TYPE_FN_PARAM_FLAGS));
    }
    if (flags & ZX_TYPE_FN_GUARD) {
      uint32_t *type = record + 3 + record[1] + zx_type_function_extra(flags);
      if (*type != UINT32_MAX) {
        visit(ctx, type);
      }
    }
    first = 2;
    count = record[1] + 1;
    break;
  }
  case ZX_TYPE_GENERIC:
    first = 2;
    count = record[1] + 1;
    break;
  case ZX_TYPE_TEMPLATE:
    first = 3;
    count = record[2] + 1;
    break;
  case ZX_TYPE_APPLICATION:
    first = 3;
    count = record[2];
    break;
  case ZX_TYPE_VARIABLE:
    visit(ctx, record + 1);
    first = 3;
    count = (record[2] & 1) + (record[2] >> 1);
    break;
  case ZX_TYPE_INTERSECTION:
  case ZX_TYPE_OVERLOAD:
  case ZX_TYPE_PUBLIC:
  case ZX_TYPE_TUPLE:
  case ZX_TYPE_UNION:
    first = 2;
    count = record[1];
    break;
  }
  for (uint32_t i = 0; i < count; i++) {
    visit(ctx, record + first + i * step);
  }
}

/* The offset of the record that lists a library's further public types, or
   UINT32_MAX. It can only be the last one. */
uint32_t type_records_public(ZxProgram *p) {
  uint32_t last = UINT32_MAX;
  for (uint32_t at = 0, next = 1; next && at < p->descriptor_words; at = next) {
    last = at;
    next = type_records_next(p, at);
  }
  return last != UINT32_MAX && p->descriptors[last] == ZX_TYPE_PUBLIC ? last
                                                                      : UINT32_MAX;
}

static int word_order(const void *a, const void *b) {
  uint32_t left = *(const uint32_t *)a, right = *(const uint32_t *)b;
  return (left > right) - (left < right);
}

/* Lists those of the entry's named types that no exported value leads to. Runs
   once every other record is written. */
void type_records_publish(TypeRecorder *r, const uint32_t *types, uint32_t count) {
  uint32_t *hidden = type_views_unreached(r->runtime, types, &count);
  if (count) {
    qsort(hidden, count, sizeof *hidden, word_order);
    emit(r, ZX_TYPE_PUBLIC);
    emit(r, count);
    for (uint32_t i = 0; i < count; i++) {
      emit(r, hidden[i]);
    }
    intern_at(r, 0);
  }
  free(hidden);
}

/* Visits every word position that carries a string index, in table order,
   so the linker can rebase them and imports can remap them without
   parsing descriptors again. UINT32_MAX positions (anonymous records)
   pass through their callers. */
static void walk_string_refs(ZxProgram *p, uint32_t start, void *ctx,
                             void (*visit)(void *, uint32_t)) {
  uint32_t at = start;
  for (;;) {
    if (at + 2 > p->descriptor_words) {
      return;
    }
    uint32_t tag = p->descriptors[at] & TYPE_RECORD_TAG_MASK;
    if (tag == ZX_TYPE_OBJECT) {
      visit(ctx, at + 1);
      for (uint32_t k = 0, count = p->descriptors[at + 2], next = at + 3;
           k < count && next + 3 <= p->descriptor_words; k++, next += 3) {
        visit(ctx, next);
      }
    } else if (tag == ZX_TYPE_NAMED || tag == ZX_TYPE_PARAMETER ||
               tag == ZX_TYPE_ALIAS || tag == ZX_TYPE_TEMPLATE ||
               tag == ZX_TYPE_APPLICATION) {
      visit(ctx, at + 1);
    } else if (tag == ZX_TYPE_LITERAL) {
      visit(ctx, at + 2);
    } else if (tag == ZX_TYPE_NOTE && p->descriptors[at + 3] != UINT32_MAX) {
      visit(ctx, at + 3);
    }
    uint32_t next = type_records_next(p, at);
    if (!next) {
      return;
    }
    at = next;
  }
}

static void record_ref(void *ctx, uint32_t pos) {
  ZxProgram *p = ctx;
  p->descriptor_strings = grow(p->descriptor_strings, p->descriptor_string_count + 1,
                               sizeof *p->descriptor_strings);
  p->descriptor_strings[p->descriptor_string_count++] = pos;
}

/* One walk over the whole table, recording every word position that carries
   a string index so the linker can keep and rebase them. Rebuilt from
   scratch before linking: capture-time and import-time recording would miss
   whichever table words were appended after their own pass. */
void type_records_refresh_string_refs(ZxProgram *p) {
  free(p->descriptor_strings);
  p->descriptor_strings = NULL;
  p->descriptor_string_count = 0;
  if (!p->descriptor_words) {
    return;
  }
  walk_string_refs(p, 0, p, record_ref);
}

/* The descriptor offsets of every named type the declared text captured
   (interfaces and type aliases), deduplicated, as a malloc'd array the
   caller frees. The views treat these as extra roots so a declared public
   type prints even when no export references it. */
uint32_t *type_records_declared(TypeRecorder *r, uint32_t *count) {
  uint32_t *offsets = NULL, n = 0, capacity = 0;
  for (uint32_t i = 0; i < r->decl_count; i++) {
    if (r->decl_state[i] != 2) {
      continue;
    }
    int duplicate = 0;
    for (uint32_t k = 0; k < n; k++) {
      if (offsets[k] == r->decl_offsets[i]) {
        duplicate = 1;
        break;
      }
    }
    if (duplicate) {
      continue;
    }
    if (n == capacity) {
      capacity = capacity ? capacity * 2 : 8;
      offsets = grow(offsets, capacity, sizeof *offsets);
    }
    offsets[n++] = r->decl_offsets[i];
  }
  *count = n;
  return offsets;
}

void type_records_finish(TypeRecorder *r) {
  if (!r) {
    return;
  }
  r->p->descriptor_count = r->count_base + r->entries;
  free(r->offsets);
  free(r->lens);
  free(r->slots);
  free(r->pending);
  /* The declaration and signature names are arena-owned; only the index
     arrays are heap copies. */
  free(r->decl_names);
  free(r->decl_offsets);
  free(r->decl_state);
  free(r->sig_names);
  free(r->sig_offsets);
  free(r->known_types);
  free(r->known_offsets);
  free(r);
}

uint32_t type_records_export(TypeRecorder *r, Frontend *f, SourceModule *m, Type *t,
                             Node *node) {
  (void)node;
  r->module = m;
  if (!t) {
    return UINT32_MAX;
  }
  Type *seen[TYPE_RECORD_MAX_DEPTH];
  return describe(r, f, t, seen, 0);
}

static uint32_t decl_alias(TypeRecorder *r, const char *name, uint32_t target);

/* Whether the table already names a record NAME. */
static uint32_t type_recorded(TypeRecorder *r, const char *name) {
  uint32_t text = frontend_name(r->f, name);
  for (uint32_t at = r->first_word, next = 1; next && at < r->p->descriptor_words;
       at = next) {
    uint32_t tag = r->p->descriptors[at] & TYPE_RECORD_TAG_MASK;
    if ((tag == ZX_TYPE_OBJECT || tag == ZX_TYPE_ALIAS || tag == ZX_TYPE_TEMPLATE) &&
        r->p->descriptors[at + 1] == text) {
      return at;
    }
    next = type_records_next(r->p, at);
  }
  return UINT32_MAX;
}

/* The named record of a type a library exports. */
static uint32_t record_type(TypeRecorder *r, const char *name, Type *t) {
  uint32_t at = type_recorded(r, name);
  if (at == UINT32_MAX) {
    Type *seen[TYPE_RECORD_MAX_DEPTH];
    uint32_t described = describe(r, r->f, t, seen, 0);
    /* An interface or object alias already carries the name. */
    at = type_recorded(r, name);
    if (at == UINT32_MAX) {
      at = decl_alias(r, name, described);
    }
  }
  return at;
}

static void add_type(uint32_t **types, uint32_t *count, uint32_t *capacity,
                     uint32_t at) {
  if (*count == *capacity) {
    *capacity = *capacity ? *capacity * 2 : 16;
    *types = grow(*types, *capacity, sizeof **types);
  }
  (*types)[(*count)++] = at;
}

/* A generic interface or alias, written out once over its own parameters. */
static uint32_t template_type(TypeRecorder *r, Frontend *f, Symbol *s,
                              Symbol *original) {
  uint32_t at = type_recorded(r, s->name);
  if (at != UINT32_MAX) {
    return at;
  }
  Node *decl = original->declaration;
  Type *body = frontend_symbol_type(f, original);
  Scope *bound = frontend_scope(f, original->scope, decl);
  frontend_declare_type_parameters(f, bound, decl);
  Type *seen[TYPE_RECORD_MAX_DEPTH];
  ParameterScope scope = {decl->type_parameters, r->parameters};
  r->parameters = &scope;
  uint32_t generics[TYPE_GENERICS];
  size_t count = type_generics(r, f, bound, decl->type_parameters, seen, 0, generics);
  uint32_t described = depends_on_argument(r, decl->annotation)
                           ? scalar(r, ZX_TYPE_UNKNOWN)
                           : describe(r, f, body, seen, 0);
  r->parameters = scope.parent;
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_TEMPLATE);
  emit(r, frontend_name(f, s->name));
  emit(r, (uint32_t)count);
  for (size_t i = 0; i < count; i++) {
    emit(r, generics[i]);
  }
  emit(r, described);
  return intern_at(r, mark);
}

uint32_t *type_records_types(TypeRecorder *r, Frontend *f, SourceModule *m,
                             uint32_t *count) {
  uint32_t *types = NULL, capacity = 0;
  *count = 0;
  r->f = f;
  r->module = m;
  Scope *scopes[] = {m->scope, m->type_exports};
  for (size_t i = 0; i < 2; i++) {
    for (Symbol *s = scopes[i] ? scopes[i]->symbols : NULL; s; s = s->next) {
      Type *t = NULL;
      if (!i && !(s->declaration->flags & F_EXPORT)) {
        continue;
      }
      if (!s->is_type) {
        /* A class also names the type of its instances. */
        Type *made = frontend_symbol_type(f, s);
        Node *shape =
            made && made->constructor && made->result ? made->result->syntax : NULL;
        if (shape && shape->kind == N_TYPE_OBJECT && (shape->flags & F_CLASS) &&
            !(made->syntax && made->syntax->type_parameters)) {
          t = made->result;
        }
      } else if (s->is_type == 1) {
        Symbol *original = frontend_resolve(s);
        Node *decl = original->declaration;
        if (decl->type_parameters && original->scope) {
          add_type(&types, count, &capacity, template_type(r, f, s, original));
        } else if (original->scope) {
          Node use = {.kind = N_TYPE_NAME,
                      .source = decl->source,
                      .start = decl->start,
                      .text = original->name};
          t = original->type ? original->type : frontend_type(f, original->scope, &use);
        }
      }
      if (t) {
        add_type(&types, count, &capacity, record_type(r, s->name, t));
      }
    }
  }
  return types;
}

/* ---------- declared public types: zxv_type_source text ---------- */

/* C modules declare their public types beside their exports in TypeScript's
   declaration grammar. The compiler's own parser reads the text and this walk
   turns the syntax into the same records a TypeScript module gets. Nothing here
   is stored as TypeScript: the image carries structured records only. */

typedef struct {
  TypeRecorder *r;
  Frontend *f;
  Node *tree;               /* Every declaration of the text. */
  ParameterScope *generics; /* Type parameters in scope. */
} DeclParser;

static char *decl_text(TypeRecorder *r, uint32_t index) {
  return zx_to_utf8(r->runtime, r->p->strings[index]);
}

static uint32_t decl_literal(DeclParser *d, uint32_t kind, const char *text) {
  return literal_record(d->r, d->f, kind, text);
}

static uint32_t decl_alias(TypeRecorder *r, const char *name, uint32_t target) {
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_ALIAS);
  emit(r, frontend_name(r->f, name));
  emit(r, target);
  return intern_at(r, mark);
}

static int32_t decl_find(TypeRecorder *r, const char *name) {
  for (uint32_t i = 0; i < r->decl_count; i++) {
    if (!strcmp(r->decl_names[i], name)) {
      return (int32_t)i;
    }
  }
  return -1;
}

static int32_t decl_slot(DeclParser *d, const char *name) {
  TypeRecorder *r = d->r;
  int32_t i = decl_find(r, name);
  if (i >= 0) {
    return i;
  }
  if (r->decl_count == r->decl_capacity) {
    r->decl_capacity = r->decl_capacity ? r->decl_capacity * 2 : 8;
    r->decl_names = grow(r->decl_names, r->decl_capacity, sizeof *r->decl_names);
    r->decl_offsets = grow(r->decl_offsets, r->decl_capacity, sizeof *r->decl_offsets);
    r->decl_state = grow(r->decl_state, r->decl_capacity, sizeof *r->decl_state);
  }
  i = (int32_t)r->decl_count++;
  r->decl_names[i] = source_text(&d->f->arena, name, strlen(name));
  r->decl_state[i] = 0;
  return i;
}

/* Marks a name as being captured before its shape is interned, so a
   recursive reference inside the shape reads as a NAMED edge. */
static void decl_mark(DeclParser *d, const char *name) {
  int32_t i = decl_slot(d, name);
  d->r->decl_state[i] = 1;
}

static void decl_register(DeclParser *d, const char *name, uint32_t offset) {
  int32_t i = decl_slot(d, name);
  d->r->decl_offsets[i] = offset;
  d->r->decl_state[i] = 2;
}

/* A declared shape by name, or a NAMED edge when the shape is still being
   captured (a recursive reference) or was never declared here. */
static uint32_t decl_named(DeclParser *d, const char *name) {
  int32_t i = decl_find(d->r, name);
  if (i >= 0 && d->r->decl_state[i] == 2) {
    return d->r->decl_offsets[i];
  }
  return named(d->r, d->f, name);
}

static uint32_t decl_record(DeclParser *d, const char *name, const char **fields,
                            uint32_t *types, const unsigned char *optional,
                            size_t count) {
  TypeRecorder *r = d->r;
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_OBJECT);
  emit(r, name ? frontend_name(d->f, name) : UINT32_MAX);
  emit(r, (uint32_t)count);
  for (size_t i = 0; i < count; i++) {
    emit(r, frontend_name(d->f, fields[i]));
    emit(r, types[i]);
    emit(r, optional ? optional[i] : 0);
  }
  return intern_at(r, mark);
}

void type_records_module(TypeRecorder *r) {
  r->sig_count = 0;
}

static void decl_sign(DeclParser *d, const char *name, uint32_t offset) {
  TypeRecorder *r = d->r;
  for (uint32_t i = 0; i < r->sig_count; i++) {
    if (!strcmp(r->sig_names[i], name)) {
      r->sig_offsets[i] = offset;
      return;
    }
  }
  if (r->sig_count == r->sig_capacity) {
    r->sig_capacity = r->sig_capacity ? r->sig_capacity * 2 : 8;
    r->sig_names = grow(r->sig_names, r->sig_capacity, sizeof *r->sig_names);
    r->sig_offsets = grow(r->sig_offsets, r->sig_capacity, sizeof *r->sig_offsets);
  }
  r->sig_names[r->sig_count] = source_text(&d->f->arena, name, strlen(name));
  r->sig_offsets[r->sig_count++] = offset;
}

/* The descriptor offset of one field of a captured object record. */
static uint32_t decl_field_of(TypeRecorder *r, uint32_t at, const char *name) {
  ZxProgram *p = r->p;
  if (at >= p->descriptor_words ||
      (p->descriptors[at] & TYPE_RECORD_TAG_MASK) != ZX_TYPE_OBJECT) {
    return UINT32_MAX;
  }
  uint32_t count = p->descriptors[at + 2];
  for (uint32_t k = 0; k < count; k++) {
    char *text = decl_text(r, p->descriptors[at + 3 + 3 * k]);
    int match = !strcmp(text, name);
    free(text);
    if (match) {
      return p->descriptors[at + 3 + 3 * k + 1];
    }
  }
  return UINT32_MAX;
}

/* Signatures of one name, in declaration order. */
static uint32_t decl_overload(TypeRecorder *r, uint32_t first, uint32_t next) {
  uint32_t many = (r->p->descriptors[first] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_OVERLOAD;
  uint32_t count = many ? r->p->descriptors[first + 1] : 1;
  for (uint32_t i = 0; i < count; i++) {
    if ((many ? r->p->descriptors[first + 2 + i] : first) == next) {
      return first;
    }
  }
  uint32_t mark = r->pending_count;
  emit(r, ZX_TYPE_OVERLOAD);
  emit(r, count + 1);
  for (uint32_t i = 0; i < count; i++) {
    emit(r, many ? r->p->descriptors[first + 2 + i] : first);
  }
  emit(r, next);
  return intern_at(r, mark);
}

/* A record that lists other records: a union, tuple, intersection or, with
   NAME, the application of a generic declaration. */
static uint32_t decl_list(DeclParser *d, uint32_t tag, const char *name,
                          const uint32_t *items, size_t count) {
  uint32_t mark = d->r->pending_count;
  emit(d->r, tag);
  if (name) {
    emit(d->r, frontend_name(d->f, name));
  }
  emit(d->r, (uint32_t)count);
  for (size_t i = 0; i < count; i++) {
    emit(d->r, items[i]);
  }
  return intern_at(d->r, mark);
}

static uint32_t decl_array(TypeRecorder *r, uint32_t tag, uint32_t element) {
  uint32_t mark = r->pending_count;
  emit(r, tag);
  emit(r, element);
  return intern_at(r, mark);
}

static uint32_t decl_type(DeclParser *d, Node *n);
static void decl_declaration(DeclParser *d, Node *n);

/* The variables a declaration or signature binds; returns their number. */
static size_t decl_generics(DeclParser *d, Node *parameters, uint32_t *generics) {
  size_t count = 0;
  for (Node *p = parameters; p; p = p->next) {
    if (count == 64) {
      zx_error("declared type text has too many type parameters");
    }
    uint32_t at = parameter_record(d->r, d->f, p->text);
    uint32_t initial = p->a ? decl_type(d, p->a) : UINT32_MAX;
    uint32_t bound = p->annotation ? decl_type(d, p->annotation) : UINT32_MAX;
    at = variable_record(d->r, at, bound, initial);
    generics[count++] = at;
  }
  return count;
}

static const char *parameter_name(Node *parameter) {
  Node *name = parameter->a;
  return name && name->kind == N_NAME ? name->text : "";
}

/* PROPERTIES is the object record of a callable's own members, or
   UINT32_MAX. */
static uint32_t decl_function(DeclParser *d, Node *n, uint32_t properties) {
  TypeRecorder *r = d->r;
  ParameterScope scope = {n->type_parameters, d->generics};
  uint32_t generics[64];
  d->generics = &scope;
  size_t generic_count = decl_generics(d, n->type_parameters, generics);
  Node *first = n->items;
  if (first && !strcmp(parameter_name(first), "this")) {
    first = first->next; /* The receiver is not an argument. */
  }
  size_t count = 0;
  for (Node *p = first; p; p = p->next) {
    count++;
  }
  uint32_t mark = r->pending_count, mask = 0, flags = 0;
  emit(r, ZX_TYPE_FUNCTION);
  emit(r, (uint32_t)count);
  size_t i = 0;
  for (Node *p = first; p; p = p->next, i++) {
    uint32_t at =
        p->annotation ? decl_type(d, p->annotation) : scalar(r, ZX_TYPE_UNKNOWN);
    if (p->flags & F_REST) {
      flags |= ZX_TYPE_FN_REST;
      at = writable_record(r, at);
      uint32_t tag = r->p->descriptors[at];
      if (tag != ZX_TYPE_ARRAY && tag != ZX_TYPE_PARAMETER) {
        at = decl_array(r, ZX_TYPE_ARRAY, scalar(r, ZX_TYPE_UNKNOWN));
      }
    } else if (p->flags & F_OPTIONAL) {
      mask |= optional_parameter_bit(r, i);
    }
    emit(r, at);
  }
  Node *guard = n->a && n->a->kind == N_TYPE_PREDICATE ? n->a : NULL;
  uint32_t guarded = 0, proved = UINT32_MAX;
  for (Node *p = guard ? first : NULL; p && strcmp(parameter_name(p), guard->text);
       p = p->next) {
    guarded++;
  }
  if (guarded == count) {
    guard = NULL; /* A guard of the receiver has no record. */
  }
  emit(r, n->a ? decl_type(d, n->a) : scalar(r, ZX_TYPE_UNKNOWN));
  if (guard) {
    flags |= ZX_TYPE_FN_GUARD;
    proved = guard->a ? decl_type(d, guard->a) : UINT32_MAX;
  }
  emit(r, flags | (mask ? ZX_TYPE_FN_PARAM_FLAGS : 0u) |
              (properties != UINT32_MAX ? ZX_TYPE_FN_PROPERTIES : 0u));
  if (mask) {
    emit(r, mask);
  }
  if (properties != UINT32_MAX) {
    emit(r, properties);
  }
  if (guard) {
    emit(r, guarded);
    emit(r, guard->flags & F_ASSERTS ? 1 : 0);
    emit(r, proved);
  }
  uint32_t at = intern_at(r, mark);
  d->generics = scope.parent;
  return generic_count ? generic_record(r, generics, generic_count, at) : at;
}

/* Overloads of N that construct, or that do not. PROPERTIES go with the first. */
static uint32_t decl_signatures(DeclParser *d, Node *n, int construct,
                                uint32_t properties) {
  uint32_t at = UINT32_MAX;
  for (; n; n = n->next) {
    if (!(n->flags & F_CONSTRUCT) == !construct) {
      uint32_t next = decl_function(d, n, at == UINT32_MAX ? properties : UINT32_MAX);
      at = at == UINT32_MAX ? next : decl_overload(d->r, at, next);
    }
  }
  return at;
}

typedef struct {
  const char **names;
  uint32_t *types;
  unsigned char *flags;
  size_t count, capacity;
} DeclFields;

/* Adds a member, or replaces the inherited one of that name. */
static void decl_field(DeclFields *fields, const char *name, uint32_t type,
                       unsigned flags) {
  for (size_t i = 0; i < fields->count; i++) {
    if (!strcmp(fields->names[i], name)) {
      size_t after = fields->count - i - 1;
      memmove((void *)(fields->names + i), fields->names + i + 1,
              after * sizeof *fields->names);
      memmove(fields->types + i, fields->types + i + 1, after * sizeof *fields->types);
      memmove(fields->flags + i, fields->flags + i + 1, after * sizeof *fields->flags);
      fields->count--;
      break;
    }
  }
  if (fields->count == fields->capacity) {
    fields->capacity = fields->capacity ? fields->capacity * 2 : 8;
    fields->names =
        (const char **)grow((void *)fields->names, fields->capacity, sizeof(char *));
    fields->types = grow(fields->types, fields->capacity, sizeof *fields->types);
    fields->flags = grow(fields->flags, fields->capacity, 1);
  }
  fields->names[fields->count] = name;
  fields->types[fields->count] = type;
  fields->flags[fields->count++] = (unsigned char)flags;
}

/* The name a member with an index signature is stored under. */
static const char *decl_indexer(DeclParser *d, Node *member) {
  const char *begin = member->source->text + member->a->name_start, *end = begin;
  while (*end && (isalnum((unsigned char)*end) || *end == '_' || *end == '$' ||
                  (unsigned char)*end >= 0x80)) {
    end++;
  }
  const char *key = member->a->kind == N_TYPE_NAME ? member->a->text : "string";
  if (strcmp(key, "number") && strcmp(key, "symbol")) {
    key = "string";
  }
  size_t length = (size_t)(end - begin) + strlen(key) + 5;
  char *text = source_alloc(&d->f->arena, length);
  snprintf(text, length, "[%.*s: %s]", (int)(end - begin), begin, key);
  return text;
}

/* An object type's record. FIELDS holds the members it inherits. */
static uint32_t decl_object(DeclParser *d, Node *n, const char *name,
                            DeclFields *fields) {
  TypeRecorder *r = d->r;
  uint32_t construct = decl_signatures(d, n->a, 1, UINT32_MAX);
  if (construct != UINT32_MAX) {
    decl_field(fields, "new", construct, 0);
  }
  for (Node *member = n->items; member; member = member->next) {
    if (member->flags & F_MAPPED) {
      return scalar(r, ZX_TYPE_UNKNOWN);
    }
    int method = (member->flags & F_METHOD_NAME) && member->annotation &&
                 member->annotation->kind == N_TYPE_FUNCTION;
    int repeated = 0;
    for (Node *prior = n->items; method && prior != member; prior = prior->next) {
      repeated |= (prior->flags & F_METHOD_NAME) && !strcmp(prior->text, member->text);
    }
    if (repeated) {
      continue; /* The first signature of an overload took them all. */
    }
    int index = !strcmp(member->text, "[]");
    const char *field = index ? decl_indexer(d, member) : member->text;
    uint32_t type = member->annotation ? decl_type(d, member->annotation)
                                       : scalar(r, ZX_TYPE_UNKNOWN);
    for (Node *next = method ? member->next : NULL; next; next = next->next) {
      if ((next->flags & F_METHOD_NAME) && !strcmp(next->text, member->text)) {
        type = decl_overload(r, type, decl_type(d, next->annotation));
      }
    }
    uint32_t tag = r->p->descriptors[type];
    if (!strcmp(field, "new") && (tag == ZX_TYPE_FUNCTION || tag == ZX_TYPE_GENERIC ||
                                  tag == ZX_TYPE_OVERLOAD)) {
      /* A union of one keeps an ordinary property apart from a constructor. */
      type = decl_list(d, ZX_TYPE_UNION, NULL, &type, 1);
    }
    decl_field(fields, field, type,
               (index || (member->flags & F_OPTIONAL) ? 1u : 0u) |
                   (member->flags & F_READONLY ? 2u : 0u));
  }
  int callable = 0;
  for (Node *call = n->a; call; call = call->next) {
    callable |= !(call->flags & F_CONSTRUCT);
  }
  if (!callable) {
    return decl_record(d, name, fields->names, fields->types, fields->flags,
                       fields->count);
  }
  uint32_t properties = fields->count
                            ? decl_record(d, NULL, fields->names, fields->types,
                                          fields->flags, fields->count)
                            : UINT32_MAX;
  uint32_t at = decl_signatures(d, n->a, 0, properties);
  return name ? decl_alias(r, name, at) : at;
}

/* The declaration of NAME in the text, or NULL. */
static Node *decl_find_node(DeclParser *d, const char *name) {
  for (Node *n = d->tree ? d->tree->items : NULL; n; n = n->next) {
    if ((n->kind == N_INTERFACE || n->kind == N_TYPE) && !strcmp(n->text, name)) {
      return n;
    }
  }
  return NULL;
}

static int decl_imported(DeclParser *d, const char *name) {
  for (Node *n = d->tree ? d->tree->items : NULL; n; n = n->next) {
    for (Node *item = n->kind == N_IMPORT ? n->items : NULL; item; item = item->next) {
      if (item->a && item->a->text && !strcmp(item->a->text, name)) {
        return 1;
      }
    }
  }
  return 0;
}

static uint32_t decl_reference(DeclParser *d, Node *n) {
  TypeRecorder *r = d->r;
  const char *text = n->text;

  static const struct {
    const char *name;
    uint32_t kind;
  } scalars[] = {{"string", 3},
                 {"number", 1},
                 {"boolean", 2},
                 {"void", 0},
                 /* Declared undefined keeps its own kind so nullable unions
                    render faithfully; void stays the absent result. */
                 {"undefined", ZX_TYPE_UNDEFINED},
                 /* A declared unknown reads as unknown; the opaque scalar stays
                    the honest dynamic boundary inference records. */
                 {"unknown", ZX_TYPE_TOP},
                 {"null", 7},
                 {"bigint", ZX_TYPE_BIGINT},
                 {"Uint8Array", ZX_TYPE_BYTES},
                 {"ArrayBuffer", ZX_TYPE_BYTES},
                 {"Buffer", ZX_TYPE_BYTES},
                 {"any", ZX_TYPE_UNKNOWN},
                 {"never", ZX_TYPE_NEVER},
                 {"object", ZX_TYPE_NON_PRIMITIVE},
                 {"symbol", ZX_TYPE_SYMBOL},
                 {"unique symbol", ZX_TYPE_SYMBOL},
                 {"this", ZX_TYPE_UNKNOWN}};

  for (ParameterScope *s = d->generics; s; s = s->parent) {
    for (Node *p = s->parameters; p; p = p->next) {
      if (!strcmp(p->text, text)) {
        return parameter_record(r, d->f, text);
      }
    }
  }
  for (size_t i = 0; i < sizeof scalars / sizeof *scalars; i++) {
    if (!strcmp(scalars[i].name, text)) {
      return scalar(r, scalars[i].kind);
    }
  }
  if (!strcmp(text, "true") || !strcmp(text, "false")) {
    return decl_literal(d, 2, text);
  }
  if (strchr(text, '.') || decl_imported(d, text)) {
    return scalar(r, ZX_TYPE_UNKNOWN); /* Another module's type. */
  }
  Node *declaration = decl_find_node(d, text);
  int promise = !strcmp(text, "Promise");
  if (!declaration &&
      (promise || !strcmp(text, "Array") || !strcmp(text, "ReadonlyArray"))) {
    if (!n->items || n->items->next) {
      zx_error("declared type text: '%s' takes one type argument", text);
    }
    uint32_t at = decl_array(r, promise ? ZX_TYPE_PROMISE : ZX_TYPE_ARRAY,
                             decl_type(d, n->items));
    return !strcmp(text, "ReadonlyArray") ? readonly_record(r, at) : at;
  }
  int32_t known = declaration ? -1 : decl_find(r, text);
  int builtin = !declaration && known < 0 && type_views_builtin(text) &&
                frontend_find(d->f->builtins, text, 1);
  if (!n->items && !builtin && !(declaration && declaration->type_parameters)) {
    return decl_named(d, text);
  }
  uint32_t arguments[64];
  size_t count = 0;
  for (Node *item = n->items; item; item = item->next) {
    if (count == 64) {
      zx_error("declared type text gives '%s' too many type arguments", text);
    }
    arguments[count++] = decl_type(d, item);
  }
  size_t most = 0, least = 0;
  for (Node *p = declaration ? declaration->type_parameters : NULL; p; p = p->next) {
    most++;
    least += !p->a;
  }
  if (declaration && (count < least || count > most)) {
    zx_error("declared type text gives '%s' %zu type arguments, not %zu", text, count,
             count < least ? least : most);
  }
  return decl_list(d, ZX_TYPE_APPLICATION, text, arguments, count);
}

/* Unions and intersections nest to the left; this lists their members. */
static uint32_t decl_members(DeclParser *d, Node *n, uint32_t tag) {
  size_t count = 1;
  for (Node *part = n; part->kind == n->kind; part = part->a) {
    count++;
  }
  Node **members = malloc(count * sizeof *members);
  uint32_t *types = malloc(count * sizeof *types);
  if (!members || !types) {
    zx_error("out of memory");
  }
  size_t i = count;
  Node *part = n;
  for (; part->kind == n->kind; part = part->a) {
    members[--i] = part->b;
  }
  members[0] = part;
  for (i = 0; i < count; i++) {
    types[i] = decl_type(d, members[i]);
  }
  uint32_t at = decl_list(d, tag, NULL, types, count);
  free(members);
  free(types);
  return at;
}

static uint32_t decl_tuple(DeclParser *d, Node *n) {
  size_t count = 0;
  for (Node *item = n->items; item; item = item->next) {
    count++;
  }
  uint32_t *types = grow(NULL, count + 1, sizeof *types);
  size_t i = 0;
  for (Node *item = n->items; item; item = item->next, i++) {
    if (item->kind != N_TYPE_TUPLE_ITEM) {
      types[i] = decl_type(d, item);
      continue;
    }
    types[i] =
        note_record(d->r, decl_type(d, item->a),
                    item->flags & F_REST ? ZX_TYPE_NOTE_REST : ZX_TYPE_NOTE_OPTIONAL);
  }
  uint32_t at = decl_list(d, ZX_TYPE_TUPLE, NULL, types, count);
  free(types);
  return at;
}

static uint32_t decl_type(DeclParser *d, Node *n) {
  TypeRecorder *r = d->r;
  switch (n->kind) {
  case N_TYPE_NAME:
    return decl_reference(d, n);
  case N_TYPE_ARRAY:
  case N_TYPE_TUPLE: {
    uint32_t at = n->kind == N_TYPE_TUPLE
                      ? decl_tuple(d, n)
                      : decl_array(r, ZX_TYPE_ARRAY, decl_type(d, n->a));
    return n->flags & F_READONLY ? readonly_record(r, at) : at;
  }
  case N_TYPE_UNION:
    return decl_members(d, n, ZX_TYPE_UNION);
  case N_TYPE_INTERSECTION:
    return decl_members(d, n, ZX_TYPE_INTERSECTION);
  case N_TYPE_LITERAL: {
    char number[48];
    if (n->flags == TOK_NUMBER) {
      zx_format_number(n->number, number, sizeof number);
      return decl_literal(d, ZX_NUMBER, number);
    }
    return decl_literal(d, n->flags == TOK_STRING ? 3 : 2, n->text);
  }
  case N_TYPE_FUNCTION: {
    if (!(n->flags & F_CONSTRUCT)) {
      return decl_function(d, n, UINT32_MAX);
    }
    const char *name = "new";
    uint32_t construct = decl_function(d, n, UINT32_MAX);
    return decl_record(d, NULL, &name, &construct, NULL, 1);
  }
  case N_TYPE_OBJECT: {
    DeclFields fields = {0};
    uint32_t at = decl_object(d, n, NULL, &fields);
    free((void *)fields.names);
    free(fields.types);
    free(fields.flags);
    return at;
  }
  case N_TYPE_INDEX: {
    /* Resolved here, so the record carries the member's type in every
       consumer language. */
    uint32_t object = decl_type(d, n->a);
    if (n->b->kind != N_TYPE_LITERAL || r->p->descriptors[object] != ZX_TYPE_OBJECT) {
      return scalar(r, ZX_TYPE_UNKNOWN);
    }
    uint32_t at = decl_field_of(r, object, n->b->text);
    if (at == UINT32_MAX) {
      zx_error("declared type text has no member '%s' to index", n->b->text);
    }
    return at;
  }
  case N_TYPE_PREDICATE:
    return scalar(r, n->flags & F_ASSERTS ? 0 : ZX_BOOLEAN);
  case N_TYPE_TEMPLATE:
    return scalar(r, ZX_STRING);
  default:
    return scalar(r, ZX_TYPE_UNKNOWN);
  }
}

/* Copies the members of the declared interface BASE, or returns the type an
   interface has beside its own members. */
static uint32_t decl_inherit(DeclParser *d, Node *base, DeclFields *fields,
                             const char *heir) {
  Node *declaration = base->kind == N_TYPE_NAME ? decl_find_node(d, base->text) : NULL;
  int32_t i = declaration ? decl_find(d->r, base->text) : -1;
  if (declaration && (i < 0 || d->r->decl_state[i] != 2)) {
    if (i >= 0 && d->r->decl_state[i] == 1) {
      zx_error("declared type text extends '%s' in a circle", heir);
    }
    decl_declaration(d, declaration);
    i = decl_find(d->r, base->text);
  }
  uint32_t at = decl_type(d, base);
  const uint32_t *record = d->r->p->descriptors + at;
  if (base->items || (declaration && declaration->type_parameters) ||
      record[0] != ZX_TYPE_OBJECT) {
    if (record[0] == ZX_TYPE_NAMED) {
      zx_error("declared type text extends '%s' without its declaration", base->text);
    }
    return at;
  }
  for (uint32_t k = 0, count = record[2]; k < count; k++) {
    record = d->r->p->descriptors + at + 3 + 3 * k;
    char *text = decl_text(d->r, record[0]);
    const char *name = source_text(&d->f->arena, text, strlen(text));
    free(text);
    decl_field(fields, name, record[1], record[2]);
  }
  return UINT32_MAX;
}

static uint32_t decl_interface(DeclParser *d, Node *n, const char *name) {
  DeclFields fields = {0};
  uint32_t bases[65];
  size_t count = 0;
  Node *list[64];
  size_t length = 0;
  for (Node *base = n->a; base;
       base = base->kind == N_TYPE_INTERSECTION ? base->a : NULL) {
    if (length == 64) {
      zx_error("declared type text extends too many interfaces");
    }
    list[length++] = base->kind == N_TYPE_INTERSECTION ? base->b : base;
  }
  while (length) {
    uint32_t base = decl_inherit(d, list[--length], &fields, n->text);
    if (base != UINT32_MAX) {
      bases[count++] = base;
    }
  }
  uint32_t at = decl_object(d, n->annotation, count ? NULL : name, &fields);
  if (count) {
    bases[count++] = at;
    at = decl_list(d, ZX_TYPE_INTERSECTION, NULL, bases, count);
    if (name) {
      at = decl_alias(d->r, name, at);
    }
  }
  free((void *)fields.names);
  free(fields.types);
  free(fields.flags);
  return at;
}

static void decl_declaration(DeclParser *d, Node *n) {
  TypeRecorder *r = d->r;
  if (n->kind == N_IMPORT) {
    return;
  }
  if (n->kind == N_VARIABLES && (n->flags & F_AMBIENT)) {
    /* A C module publishes a typed value beside its export: the declared type
       replaces what inference captured for the export. */
    for (Node *bind = n->items; bind; bind = bind->next) {
      const char *name = bind->a ? bind->a->text : bind->text;
      if (!name || !bind->annotation) {
        zx_error("declared type text expected a name and a type");
      }
      uint32_t at = decl_type(d, bind->annotation);
      Node *prior = d->tree->items;
      int repeated = 0;
      for (; prior != n; prior = prior->next) {
        repeated |= prior->kind == N_VARIABLES && prior->items && prior->items->a &&
                    prior->items->a->text && !strcmp(prior->items->a->text, name);
      }
      decl_sign(d, name,
                repeated ? decl_overload(r, type_records_signature(r, name), at) : at);
    }
    return;
  }
  if (n->kind != N_INTERFACE && n->kind != N_TYPE) {
    zx_error("declared type text expected an interface, a type or a declared value");
  }
  decl_mark(d, n->text);
  uint32_t generics[64];
  ParameterScope scope = {n->type_parameters, d->generics};
  d->generics = &scope;
  size_t count = decl_generics(d, n->type_parameters, generics);
  const char *name = count ? NULL : n->text;
  uint32_t at =
      n->kind == N_INTERFACE ? decl_interface(d, n, name) : decl_type(d, n->annotation);
  d->generics = scope.parent;
  if (count) {
    uint32_t mark = r->pending_count;
    emit(r, ZX_TYPE_TEMPLATE);
    emit(r, frontend_name(d->f, n->text));
    emit(r, (uint32_t)count);
    for (size_t i = 0; i < count; i++) {
      emit(r, generics[i]);
    }
    emit(r, at);
    at = intern_at(r, mark);
  } else if (n->kind == N_TYPE) {
    at = decl_alias(r, n->text, at);
  }
  decl_register(d, n->text, at);
}

void type_records_tree(TypeRecorder *r, Frontend *f, SourceModule *m, Node *tree) {
  r->f = f;
  r->module = m;
  DeclParser d = {.r = r, .f = f, .tree = tree};
  /* Another module may have declared the same names. */
  for (uint32_t i = 0; i < r->decl_count; i++) {
    if (decl_find_node(&d, r->decl_names[i])) {
      r->decl_state[i] = 0;
    }
  }
  for (Node *n = d.tree->items; n; n = n->next) {
    /* An interface that extends a later one has already read it. */
    int32_t i =
        n->kind == N_INTERFACE || n->kind == N_TYPE ? decl_find(r, n->text) : -1;
    if (i < 0 || r->decl_state[i] != 2) {
      decl_declaration(&d, n);
    }
  }
}

/* A function record from finished parts, for the C declarations below. */
static uint32_t decl_signature(DeclParser *d, uint32_t *params, size_t count,
                               uint32_t result, uint32_t optional_mask,
                               uint32_t flags) {
  uint32_t mark = d->r->pending_count;
  emit(d->r, ZX_TYPE_FUNCTION);
  emit(d->r, (uint32_t)count);
  for (size_t i = 0; i < count; i++) {
    emit(d->r, params[i]);
  }
  emit(d->r, result);
  /* The flags word: bit 4 announces the per-parameter optional bits right
     behind it; bit 1 is the packed rest (C varargs) and bit 0 a typed one. */
  emit(d->r, (optional_mask ? ZX_TYPE_FN_PARAM_FLAGS : 0u) | flags);
  if (optional_mask) {
    emit(d->r, optional_mask);
  }
  return intern_at(d->r, mark);
}

/* ---------- declared public types: C declarations ---------- */

/* A module marks itself with zxv_declared_public() and spells its public
   surface in ordinary C: typed prototypes and extern const declarations
   for the exports, typedef struct records with function-pointer members,
   enums whose enumerators name string literals, unions over
   callback-or-nothing, and annotated typedefs as value aliases. The
   scalars are C's own types (double is number, bool is boolean, char
   pointers are strings, void is void, bare zx_value is any); the line
   annotations cover what C has no word for: optional members, arrays,
   index signatures, undefined alternatives, and declared scalar aliases.
   Roles consume annotations in source order, so a one-line prototype maps
   its result before its parameters. */

typedef struct {
  CRecord *record;
  uint32_t offset;
} CDeclShape;

typedef struct {
  TypeRecorder *r;
  Frontend *f;
  SourceModule *m;
  C99 *c;
  DeclParser shim;   /* the decl_* emitters only touch shim.r and shim.f */
  const char **done; /* names this mapper itself already captured */
  size_t done_count, done_capacity;
  size_t depth_guard;
  CType *parameters[64];
  const char *parameter_names[64];
  uint32_t parameter_offsets[64];
  size_t parameter_count;
  CRecord *tuples[64];
  size_t tuple_count;
  CRecord *overloads[64];
  size_t overload_count;
  CDeclShape *shapes;
  size_t shape_count, shape_capacity;
} CDecl;

/* The module's type text says more than C can, so what it declares stays. */
static void cdecl_sign(CDecl *d, const char *name, uint32_t at) {
  if (type_records_signature(d->r, name) == UINT32_MAX) {
    decl_sign(&d->shim, name, at);
  }
}

static void cdecl_fail(CDecl *d, const char *what) {
  zx_error("declared public type %s in %s", what,
           d->m && d->m->path ? d->m->path : "module");
}

/* Attaches one annotation of the given name to a source line, consuming
   it so a second member or parameter sharing the line cannot reuse it. */
static int cdecl_annotation(CDecl *d, size_t line, const char *name) {
  for (CAnnotation *a = d->c->annotations; a; a = a->next) {
    if (!a->used && a->line == line && !strcmp(a->name, name)) {
      a->used = 1;
      return 1;
    }
  }
  return 0;
}

/* The declared public name a ZX_NAME annotation on this line carries,
   consuming it: the field renames to what the C spelling could not be.
   ZX_TYPE_NAME does the same for the type of a typedef. */
static const char *cdecl_annotation_name(CDecl *d, size_t line, const char *kind) {
  for (CAnnotation *a = d->c->annotations; a; a = a->next) {
    if (!a->used && a->line == line && !strcmp(a->name, kind)) {
      a->used = 1;
      return a->value;
    }
  }
  return NULL;
}

/* The declared scalar kind an annotation on this line records, -1 when
   none: C's own types already carry number, boolean, string and void, so
   the annotations only cover what C has no word for. */
static int cdecl_scalar_kind(CDecl *d, size_t line) {
  /* Same table and order as the alias pre-pass in type_records_c99. */
  if (cdecl_annotation(d, line, "ZX_NUMBER")) {
    return 1;
  }
  if (cdecl_annotation(d, line, "ZX_STRING")) {
    return 3;
  }
  if (cdecl_annotation(d, line, "ZX_BOOLEAN")) {
    return 2;
  }
  if (cdecl_annotation(d, line, "ZX_UNDEFINED")) {
    return (int)ZX_TYPE_UNDEFINED;
  }
  if (cdecl_annotation(d, line, "ZX_NULL")) {
    return 7; /* the null scalar kind, beside number and boolean */
  }
  if (cdecl_annotation(d, line, "ZX_VOID")) {
    return 0; /* void spelled as a member or alternative, not a return */
  }
  if (cdecl_annotation(d, line, "ZX_ANY")) {
    return (int)ZX_TYPE_UNKNOWN;
  }
  if (cdecl_annotation(d, line, "ZX_UNKNOWN")) {
    return (int)ZX_TYPE_TOP;
  }
  if (cdecl_annotation(d, line, "ZX_BYTES")) {
    return (int)ZX_TYPE_BYTES; /* the runtime bytes type; C has no word for it */
  }
  return -1;
}

/* The file-scope typedef naming a record, enum or value node by CType
   identity: the public name the declaration carries. */
static const char *cdecl_type_name(CDecl *d, CType *t) {
  /* Typedef lookups cannot use node identity alone: each declarator builds
     its own wrapper around the defined type, so match the shared record and
     enumeration cores beneath the wrappers. */
  for (CVar *v = d->c->file_scope->vars; v; v = v->next) {
    if (v->storage != 3 || !v->type) {
      continue;
    }
    if (v->type == t) {
      return v->name;
    }
    if (t->kind == C_RECORD && v->type->kind == C_RECORD &&
        t->record == v->type->record) {
      return v->name;
    }
    if (t->kind == C_ENUM && v->type->kind == C_ENUM &&
        t->enumeration == v->type->enumeration) {
      return v->name;
    }
  }
  return NULL;
}

static int cdecl_done(CDecl *d, const char *name) {
  for (size_t i = 0; i < d->done_count; i++) {
    if (!strcmp(d->done[i], name)) {
      return 1;
    }
  }
  return 0;
}

static void cdecl_done_add(CDecl *d, const char *name) {
  if (d->done_count == d->done_capacity) {
    d->done_capacity = d->done_capacity ? d->done_capacity * 2 : 8;
    d->done = grow(d->done, d->done_capacity, sizeof *d->done);
  }
  d->done[d->done_count++] = name;
}

/* The bracketed field text an indexer member reads as, matching the view
   text the declared sections replace. */
static const char *cdecl_indexer(CDecl *d, const char *name, const char *key) {
  char buffer[160];
  size_t n = strlen(name), k = strlen(key);
  if (n + k + 5 >= sizeof buffer) {
    cdecl_fail(d, "indexer name is too long");
    return "[]";
  }
  size_t at = 0;
  buffer[at++] = '[';
  memcpy(buffer + at, name, n);
  at += n;
  buffer[at++] = ':';
  buffer[at++] = ' ';
  memcpy(buffer + at, key, k);
  at += k;
  buffer[at++] = ']';
  return source_text(&d->f->arena, buffer, at);
}

static uint32_t cdecl_type(CDecl *d, CType *t, size_t line);

static int cdecl_same_type(CType *a, CType *b) {
  return a == b || (a && b && a->kind == C_RECORD && b->kind == C_RECORD &&
                    a->record == b->record);
}

/* Generic declaration-only records are never C values at the boundary. Each
   export binds the variables reached by its C shape, in declaration order. */
static uint64_t cdecl_parameters_walk(CDecl *d, CType *t, CType **seen, size_t depth) {
  if (!t || depth == TYPE_RECORD_MAX_DEPTH) {
    return 0;
  }
  for (size_t i = 0; i < d->parameter_count; i++) {
    if (cdecl_same_type(t, d->parameters[i])) {
      return UINT64_C(1) << i;
    }
  }
  for (size_t i = 0; i < depth; i++) {
    if (cdecl_same_type(t, seen[i])) {
      return 0;
    }
  }
  seen[depth] = t;
  uint64_t result = 0;
  if (t->kind == C_RECORD) {
    for (CMember *m = t->record ? t->record->fields : NULL; m; m = m->next) {
      result |= cdecl_parameters_walk(d, m->type, seen, depth + 1);
    }
  } else if (t->kind == C_FUNCTION) {
    for (size_t i = 0; i < t->param_count; i++) {
      result |= cdecl_parameters_walk(d, t->params[i], seen, depth + 1);
    }
    result |= cdecl_parameters_walk(d, t->base, seen, depth + 1);
  } else if (t->kind == C_POINTER || t->kind == C_ARRAY) {
    result |= cdecl_parameters_walk(d, t->base, seen, depth + 1);
  }
  return result;
}

static uint64_t cdecl_parameters(CDecl *d, CType *t, size_t depth) {
  CType *seen[TYPE_RECORD_MAX_DEPTH];
  return cdecl_parameters_walk(d, t, seen, depth);
}

static int cdecl_tuple(CDecl *d, CType *t) {
  for (size_t i = 0; i < d->tuple_count; i++) {
    if (t && t->kind == C_RECORD && t->record == d->tuples[i]) {
      return 1;
    }
  }
  return 0;
}

static int cdecl_overload(CDecl *d, CType *t) {
  for (size_t i = 0; i < d->overload_count; i++) {
    if (t && t->kind == C_RECORD && t->record == d->overloads[i]) {
      return 1;
    }
  }
  return 0;
}

static uint32_t cdecl_bind(CDecl *d, CType *t, uint32_t signature) {
  uint64_t used = cdecl_parameters(d, t, 0);
  uint32_t parameters[64];
  size_t count = 0;
  for (size_t i = 0; i < d->parameter_count; i++) {
    if (used & (UINT64_C(1) << i)) {
      parameters[count++] = d->parameter_offsets[i];
    }
  }
  return count ? generic_record(d->r, parameters, count, signature) : signature;
}

/* A function type: the result first (its spelling shares the declaration
   line with the parameters', and token order decides), then parameters
   with their optional mask. C varargs set the packed-rest bit: the view
   prints `...args: any[]` behind the named parameters, and the callable
   reads as accepting extras, which is what a rest callable is. */
static uint32_t cdecl_function(CDecl *d, CType *t, size_t result_line) {
  /* A use of a declared function-type typedef reads as its alias, the
     way a record use reads as the record's typedef name. */
  const char *alias = cdecl_type_name(d, t);
  if (alias && cdecl_done(d, alias) && !cdecl_parameters(d, t, 0)) {
    return named(d->r, d->f, alias);
  }
  if (t->param_count > 63) {
    cdecl_fail(d, "has too many parameters");
    return scalar(d->r, ZX_TYPE_UNKNOWN);
  }
  uint32_t result = cdecl_type(d, t->base, result_line);
  /* Each ZX_ARRAY on the declaration line adds one nesting level, so
     `ZX_ARRAY ZX_ARRAY double` reads number[][]. */
  while (cdecl_annotation(d, result_line, "ZX_ARRAY")) {
    uint32_t mark = d->r->pending_count;
    emit(d->r, ZX_TYPE_ARRAY);
    emit(d->r, result);
    result = intern_at(d->r, mark);
  }
  if (cdecl_annotation(d, result_line, "ZX_PROMISE")) {
    uint32_t mark = d->r->pending_count;
    emit(d->r, ZX_TYPE_PROMISE);
    emit(d->r, result);
    result = intern_at(d->r, mark);
  }
  uint32_t params[64];
  uint32_t optional_mask = 0;
  for (size_t i = 0; i < t->param_count; i++) {
    size_t pline = t->param_lines ? t->param_lines[i] : 0;
    /* The parameter claims its marker before the parameters of a callback it
       declares on the same line. */
    int optional = cdecl_annotation(d, pline, "ZX_OPTIONAL");
    params[i] = cdecl_type(d, t->params[i], pline);
    /* ZX_ARRAY on the parameter's line reads the parameter as an array of
       its declared element type, one nesting level per instance. */
    while (cdecl_annotation(d, pline, "ZX_ARRAY")) {
      uint32_t mark = d->r->pending_count;
      emit(d->r, ZX_TYPE_ARRAY);
      emit(d->r, params[i]);
      params[i] = intern_at(d->r, mark);
    }
    if (optional) {
      optional_mask |= optional_parameter_bit(d->r, i);
    }
  }
  return decl_signature(&d->shim, params, (uint32_t)t->param_count, result,
                        optional_mask, t->variadic ? 2u : 0u);
}

/* An enum reads as a union of its enumerators' string literals, each
   stripped of the enum-name prefix the C spelling carries. The caller
   resolves the name: the typedef registrar passes the typedef's own name. */
static uint32_t cdecl_enum(CDecl *d, CType *t, const char *name) {
  if (name && cdecl_done(d, name)) {
    return named(d->r, d->f, name);
  }
  if (t->enumeration && t->enumeration->count > 64) {
    cdecl_fail(d, "enum has too many enumerators");
    return scalar(d->r, ZX_TYPE_UNKNOWN);
  }
  uint32_t members[64];
  size_t count = 0;
  /* The parser prepends enumerators, so collect first and emit in source
     order. */
  for (CEnumerator *it = t->enumeration ? t->enumeration->members : NULL; it;
       it = it->next) {
    const char *lit = it->name;
    if (name) {
      size_t n = strlen(name);
      if (!strncmp(it->name, name, n) && it->name[n] == '_') {
        lit = it->name + n + 1;
      }
    }
    const char *declared = cdecl_annotation_name(d, it->line, "ZX_NAME");
    if (declared) {
      lit = declared;
    }
    members[count++] = decl_literal(&d->shim, 3, lit);
  }
  {
    size_t lo = 0, hi = count ? count - 1 : 0;
    while (lo < hi) {
      uint32_t swap = members[lo];
      members[lo] = members[hi];
      members[hi] = swap;
      lo++;
      hi--;
    }
  }
  uint32_t mark = d->r->pending_count;
  emit(d->r, ZX_TYPE_UNION);
  emit(d->r, (uint32_t)count);
  for (size_t k = 0; k < count; k++) {
    emit(d->r, members[k]);
  }
  uint32_t at = intern_at(d->r, mark);
  if (!name) {
    return at;
  }
  cdecl_done_add(d, name);
  decl_mark(&d->shim, name);
  uint32_t alias = decl_alias(d->r, name, at);
  decl_register(&d->shim, name, alias);
  return named(d->r, d->f, name);
}

/* A union reads as a union of its member types; a named union registers
   under its typedef as an alias, the shape the views print. */
static uint32_t cdecl_union(CDecl *d, CType *t, const char *name) {
  if (name && cdecl_done(d, name)) {
    return named(d->r, d->f, name);
  }
  size_t alternatives = 0;
  for (CMember *memb = t->record ? t->record->fields : NULL; memb; memb = memb->next) {
    alternatives++;
  }
  if (alternatives > 64) {
    cdecl_fail(d, "union has too many alternatives");
    return scalar(d->r, ZX_TYPE_UNKNOWN);
  }
  uint32_t members[64];
  size_t count = 0;
  for (CMember *memb = t->record ? t->record->fields : NULL; memb; memb = memb->next) {
    members[count++] = cdecl_type(d, memb->type, memb->line);
  }
  uint32_t mark = d->r->pending_count;
  emit(d->r, ZX_TYPE_UNION);
  emit(d->r, (uint32_t)count);
  for (size_t k = 0; k < count; k++) {
    emit(d->r, members[k]);
  }
  uint32_t at = intern_at(d->r, mark);
  if (!name) {
    return at;
  }
  cdecl_done_add(d, name);
  decl_mark(&d->shim, name);
  uint32_t alias = decl_alias(d->r, name, at);
  decl_register(&d->shim, name, alias);
  return named(d->r, d->f, name);
}

static uint32_t cdecl_overload_record(CDecl *d, CType *t) {
  uint32_t members[64];
  size_t count = 0;
  for (CMember *m = t->record->fields; m; m = m->next) {
    if (count == 64 || m->type->kind != C_POINTER || !m->type->base ||
        m->type->base->kind != C_FUNCTION) {
      cdecl_fail(d, "overload requires 1-64 function pointer members");
    }
    uint32_t signature = cdecl_function(d, m->type->base, m->line);
    signature = cdecl_bind(d, m->type->base, signature);
    for (size_t i = 0; i < count; i++) {
      if (members[i] == signature) {
        cdecl_fail(d, "has duplicate overload signatures");
      }
    }
    members[count++] = signature;
  }
  if (!count) {
    cdecl_fail(d, "overload requires 1-64 function pointer members");
  }
  uint32_t mark = d->r->pending_count;
  emit(d->r, ZX_TYPE_OVERLOAD);
  emit(d->r, (uint32_t)count);
  for (size_t i = 0; i < count; i++) {
    emit(d->r, members[i]);
  }
  return intern_at(d->r, mark);
}

/* A struct reads as a named object record; members carry the annotations
   recorded on their lines. An anonymous struct stays inline, unnamed. The
   caller resolves the name: a typedef's own name, else the struct tag. */
static uint32_t cdecl_record_shape(CDecl *d, CType *t, const char *name) {
  CRecord *rec = t->record;
  if (cdecl_overload(d, t)) {
    return cdecl_overload_record(d, t);
  }
  int tuple = cdecl_tuple(d, t);
  int dependent = cdecl_parameters(d, t, 0) != 0;
  if (tuple || dependent) {
    name = NULL;
  }
  if (!tuple && !dependent && !name && rec && rec->tag && !rec->is_union &&
      strncmp(rec->tag, "<anonymous.", 11)) {
    name = rec->tag;
  }
  if (name && cdecl_done(d, name)) {
    return named(d->r, d->f, name);
  }
  if (rec && rec->is_union) {
    return cdecl_union(d, t, name);
  }
  if (!rec || !rec->complete) {
    cdecl_fail(d, name ? name : "anonymous struct is incomplete");
    return scalar(d->r, ZX_TYPE_UNKNOWN);
  }
  if (name) {
    cdecl_done_add(d, name);
    decl_mark(&d->shim, name);
  }
  const char **fields = NULL;
  uint32_t *types = NULL;
  unsigned char *optional = NULL;
  size_t capacity = 0, count = 0;
  for (CMember *memb = rec->fields; memb; memb = memb->next) {
    if (count == capacity) {
      capacity = capacity ? capacity * 2 : 8;
      fields = (const char **)grow((void *)fields, capacity, sizeof *fields);
      types = grow(types, capacity, sizeof *types);
      optional = grow(optional, capacity, sizeof *optional);
    }
    size_t line = memb->line;
    const char *field = memb->name;
    const char *key = NULL;
    if (cdecl_annotation(d, line, "ZX_STRING_INDEX")) {
      key = "string";
    } else if (cdecl_annotation(d, line, "ZX_NUMBER_INDEX")) {
      key = "number";
    }
    unsigned char opt = (unsigned char)(cdecl_annotation(d, line, "ZX_OPTIONAL") |
                                        2 * cdecl_annotation(d, line, "ZX_READONLY"));
    uint32_t mt = cdecl_type(d, memb->type, line);
    while (cdecl_annotation(d, line, "ZX_ARRAY")) {
      uint32_t mark = d->r->pending_count;
      emit(d->r, ZX_TYPE_ARRAY);
      emit(d->r, mt);
      mt = intern_at(d->r, mark);
    }
    /* Boolean-literal members: C has no literal types, so ZX_TRUE and
       ZX_FALSE name the literal the way the one-enumerator enum names a
       string literal. */
    if (cdecl_annotation(d, line, "ZX_TRUE")) {
      mt = decl_literal(&d->shim, 2, "true");
    } else if (cdecl_annotation(d, line, "ZX_FALSE")) {
      mt = decl_literal(&d->shim, 2, "false");
    }
    if (key) {
      field = cdecl_indexer(d, memb->name, key);
      opt = 1;
    } else {
      /* A member whose C name differs from the declared public name
         (a C reserved word) renames through ZX_NAME. */
      const char *declared = cdecl_annotation_name(d, line, "ZX_NAME");
      if (declared) {
        field = declared;
      }
    }
    fields[count] = field;
    types[count] = mt;
    optional[count] = opt;
    count++;
  }
  uint32_t at;
  if (tuple) {
    uint32_t mark = d->r->pending_count;
    emit(d->r, ZX_TYPE_TUPLE);
    emit(d->r, (uint32_t)count);
    for (size_t i = 0; i < count; i++) {
      if (optional[i]) {
        cdecl_fail(d, "tuple positions must be required and mutable");
      }
      emit(d->r, types[i]);
    }
    at = intern_at(d->r, mark);
  } else {
    at = decl_record(&d->shim, name, fields, types, optional, count);
  }
  free((void *)fields);
  free(types);
  free(optional);
  if (name) {
    decl_register(&d->shim, name, at);
    return named(d->r, d->f, name);
  }
  return at;
}

static uint32_t cdecl_record(CDecl *d, CType *t, const char *name) {
  if (!cdecl_tuple(d, t) && !cdecl_overload(d, t) && !cdecl_parameters(d, t, 0)) {
    return cdecl_record_shape(d, t, name);
  }
  /* Dependent records stay inline under each export's binder. Map their
     declarations once: expanding them again would consume field annotations
     twice and widen a nullable or optional member on subsequent uses. */
  for (size_t i = 0; i < d->shape_count; i++) {
    if (d->shapes[i].record == t->record) {
      return d->shapes[i].offset;
    }
  }
  uint32_t offset = cdecl_record_shape(d, t, name);
  if (d->shape_count == d->shape_capacity) {
    d->shape_capacity = d->shape_capacity ? d->shape_capacity * 2 : 8;
    d->shapes = grow(d->shapes, d->shape_capacity, sizeof *d->shapes);
  }
  d->shapes[d->shape_count++] = (CDeclShape){t->record, offset};
  return offset;
}

static uint32_t cdecl_type(CDecl *d, CType *t, size_t line) {
  if (!t || d->depth_guard >= TYPE_RECORD_MAX_DEPTH) {
    return scalar(d->r, ZX_TYPE_UNKNOWN);
  }
  for (size_t i = 0; i < d->parameter_count; i++) {
    if (cdecl_same_type(t, d->parameters[i])) {
      return d->parameter_offsets[i];
    }
  }
  switch (t->kind) {
  case C_VALUE: {
    int kind = cdecl_scalar_kind(d, line);
    return scalar(d->r, kind < 0 ? (int)ZX_TYPE_UNKNOWN : kind);
  }
  case C_BOOL:
    return scalar(d->r, 2);
  case C_CHAR:
  case C_SCHAR:
  case C_UCHAR:
  case C_SHORT:
  case C_USHORT:
  case C_INT:
  case C_UINT:
  case C_LONG:
  case C_ULONG:
  case C_LLONG:
  case C_ULLONG:
  case C_FLOAT:
  case C_DOUBLE:
    return scalar(d->r, 1);
  case C_VOID:
    return scalar(d->r, 0);
  case C_ENUM:
    return cdecl_enum(d, t, cdecl_type_name(d, t));
  case C_RECORD:
    return cdecl_record(d, t, cdecl_type_name(d, t));
  case C_ARRAY: {
    if (t->base && t->base->kind == C_CHAR) {
      return scalar(d->r, 3); /* a C character buffer reads as text */
    }
    d->depth_guard++;
    uint32_t element = cdecl_type(d, t->base, line);
    d->depth_guard--;
    uint32_t mark = d->r->pending_count;
    emit(d->r, ZX_TYPE_ARRAY);
    emit(d->r, element);
    return intern_at(d->r, mark);
  }
  case C_POINTER: {
    CType *base = t->base;
    if (base && base->kind == C_CHAR) {
      return scalar(d->r, 3); /* a C string reads as text */
    }
    if (base && base->kind == C_FUNCTION) {
      d->depth_guard++;
      uint32_t fn = cdecl_function(d, base, line);
      d->depth_guard--;
      return fn;
    }
    return scalar(d->r, ZX_TYPE_UNKNOWN); /* an opaque pointer stays dynamic */
  }
  case C_FUNCTION: {
    d->depth_guard++;
    uint32_t fn = cdecl_function(d, t, line);
    d->depth_guard--;
    return fn;
  }
  default:
    return scalar(d->r, ZX_TYPE_UNKNOWN);
  }
}

/* The name an extern declaration publishes: "default" has no C spelling. */
static const char *exported_name(C99 *c, const CVar *v) {
  if (v->storage == 2) {
    for (CAnnotation *a = c->annotations; a; a = a->next) {
      if (a->line == v->line && a->value && !strcmp(a->name, "ZX_NAME")) {
        return a->value;
      }
    }
  }
  return v->name;
}

void type_records_c99(TypeRecorder *r, Frontend *f, SourceModule *m, C99 *c) {
  if (!c || !c->declared_public || !c->exports || !c->file_scope) {
    return;
  }
  r->f = f;
  r->module = m;
  CDecl d;
  memset(&d, 0, sizeof d);
  d.r = r;
  d.f = f;
  d.m = m;
  d.c = c;
  d.shim.r = r;
  d.shim.f = f;

  /* Named typedefs register in source order, the order the views print:
     annotated scalars first, then enums, unions, records, and typedefs of
     already-named types. The file keeps declarations newest-first, so walk
     the collected list backward. */
  static const struct {
    const char *name;
    uint32_t kind;
  } scalar_annotations[] = {{"ZX_NUMBER", 1},
                            {"ZX_STRING", 3},
                            {"ZX_BOOLEAN", 2},
                            {"ZX_UNDEFINED", ZX_TYPE_UNDEFINED},
                            {"ZX_NULL", 7},
                            {"ZX_ANY", ZX_TYPE_UNKNOWN},
                            {"ZX_UNKNOWN", ZX_TYPE_TOP}};

  size_t typedef_count = 0;
  for (CVar *v = c->file_scope->vars; v; v = v->next) {
    /* Tokens of this compile carry a NULL file: the scope holds this
       unit's own declarations (and its headers'). Named imports arrive
       with their own path, which must not become roots here. */
    if (v->storage == 3 && v->name && v->type &&
        (!v->file || (c->file && !strcmp(v->file, c->file)))) {
      typedef_count++;
    }
  }
  CVar **typedefs = grow(NULL, typedef_count ? typedef_count : 1, sizeof *typedefs);
  size_t at = 0;
  for (CVar *v = c->file_scope->vars; v; v = v->next) {
    if (v->storage == 3 && v->name && v->type &&
        (!v->file || (c->file && !strcmp(v->file, c->file)))) {
      typedefs[at++] = v;
    }
  }

  /* C has resolved every use of these names, so for this walk the public ones
     stand in their place wherever a declaration refers to the type. */
  const char **written = grow(NULL, typedef_count ? typedef_count : 1, sizeof *written);
  for (size_t i = 0; i < typedef_count; i++) {
    written[i] = typedefs[i]->name;
    const char *name = cdecl_annotation_name(&d, typedefs[i]->line, "ZX_TYPE_NAME");
    if (name) {
      typedefs[i]->name = name;
    }
  }

  for (size_t i = typedef_count; i-- > 0;) {
    CVar *v = typedefs[i];
    int parameter = cdecl_annotation(&d, v->line, "ZX_PARAMETER");
    int tuple = cdecl_annotation(&d, v->line, "ZX_TUPLE");
    int overload = cdecl_annotation(&d, v->line, "ZX_OVERLOAD");
    if (!parameter && !tuple && !overload) {
      continue;
    }
    if (v->type->kind != C_RECORD || !v->type->record ||
        parameter + tuple + overload != 1 ||
        (overload ? !v->type->record->is_union : v->type->record->is_union)) {
      cdecl_fail(&d,
                 "parameter/tuple require struct typedefs; overload requires a union");
    }
    if (parameter) {
      if (d.parameter_count == 64) {
        cdecl_fail(&d, "has too many type variables");
      }
      size_t n = d.parameter_count++;
      d.parameters[n] = v->type;
      d.parameter_names[n] = v->name;
      d.parameter_offsets[n] = parameter_record(r, f, v->name);
    } else if (tuple) {
      if (d.tuple_count == 64) {
        cdecl_fail(&d, "has too many tuple declarations");
      }
      d.tuples[d.tuple_count++] = v->type->record;
    } else {
      if (d.overload_count == 64) {
        cdecl_fail(&d, "has too many overload declarations");
      }
      d.overloads[d.overload_count++] = v->type->record;
    }
  }

  /* Cores already named, to chain typedefs of typedefs onto them. */
  typedef struct {
    const void *key; /* the shared node, record, or enumeration pointer */
    const char *name;
    unsigned char scalar; /* the entry is a scalar alias */
  } CoreName;

  /* Each typedef registers up to three keys: its node plus its record or
     enumeration core. */
  CoreName *cores =
      grow(NULL, typedef_count ? typedef_count * 3 + 1 : 1, sizeof *cores);
  size_t core_count = 0;
  for (size_t i = typedef_count; i-- > 0;) {
    CVar *v = typedefs[i];
    const char *name = v->name;
    /* Dependent helper shapes stay inline under their export's binder. */
    if (cdecl_parameters(&d, v->type, 0) || cdecl_tuple(&d, v->type) ||
        cdecl_overload(&d, v->type)) {
      continue;
    }
    if (cdecl_done(&d, name)) {
      continue;
    }
    int found = -1;
    for (size_t s = 0; s < sizeof scalar_annotations / sizeof *scalar_annotations;
         s++) {
      if (cdecl_annotation(&d, v->line, scalar_annotations[s].name)) {
        found = (int)s;
        break;
      }
    }
    uint32_t target;
    unsigned char scalar_alias = 0;
    /* The shape a node, record, or enumeration already names makes this
       typedef an alias onto that name: the shape prints once, under its
       first name. Struct, union, and enumeration aliases land here too,
       not only plain typedef chains. */
    const void *keys[3] = {v->type, NULL, NULL};
    size_t key_count = 1;
    if (v->type->kind == C_RECORD && v->type->record) {
      keys[key_count++] = v->type->record;
    }
    if (v->type->kind == C_ENUM && v->type->enumeration) {
      keys[key_count++] = v->type->enumeration;
    }
    const char *existing = NULL;
    unsigned char existing_scalar = 0;
    for (size_t k = 0; k < key_count && !existing; k++) {
      for (size_t e = 0; e < core_count; e++) {
        if (cores[e].key == keys[k] && (!cores[e].scalar || v->type->kind == C_VALUE)) {
          existing = cores[e].name;
          existing_scalar = cores[e].scalar;
          break;
        }
      }
    }
    if (found >= 0) {
      target = scalar(d.r, scalar_annotations[found].kind);
      scalar_alias = 1;
      cdecl_done_add(&d, name);
      decl_mark(&d.shim, name);
      uint32_t alias = decl_alias(d.r, name, target);
      decl_register(&d.shim, name, alias);
    } else if (existing) {
      /* A typedef of another typedef: alias onto the earlier name. */
      cdecl_done_add(&d, name);
      decl_mark(&d.shim, name);
      uint32_t alias = decl_alias(d.r, name, named(d.r, d.f, existing));
      decl_register(&d.shim, name, alias);
      scalar_alias = existing_scalar;
    } else if (v->type->kind == C_ENUM) {
      target = cdecl_enum(&d, v->type, name);
    } else if (v->type->kind == C_RECORD) {
      if (v->type->record && v->type->record->is_union) {
        target = cdecl_union(&d, v->type, name);
      } else {
        target = cdecl_record(&d, v->type, name);
      }
    } else if (v->type->kind == C_FUNCTION ||
               (v->type->kind == C_POINTER && v->type->base &&
                v->type->base->kind == C_FUNCTION)) {
      /* A function-type typedef registers under its own name so signatures
         the views name as aliases keep their alias. */
      uint32_t fn = cdecl_function(
          &d, v->type->kind == C_FUNCTION ? v->type : v->type->base, v->line);
      cdecl_done_add(&d, name);
      decl_mark(&d.shim, name);
      uint32_t alias = decl_alias(d.r, name, fn);
      decl_register(&d.shim, name, alias);
    } else {
      /* Nothing earlier names this shape and it carries none itself: the
         alias would dangle, so leave the name to plain inference. */
      continue;
    }
    /* Remember what this typedef named so later typedefs chain onto it. */
    const void *reg_keys[3] = {v->type, NULL, NULL};
    size_t reg_count = 1;
    if (v->type->kind == C_RECORD && v->type->record) {
      reg_keys[reg_count++] = v->type->record;
    }
    if (v->type->kind == C_ENUM && v->type->enumeration) {
      reg_keys[reg_count++] = v->type->enumeration;
    }
    for (size_t k = 0; k < reg_count; k++) {
      cores[core_count].key = reg_keys[k];
      cores[core_count].name = name;
      cores[core_count].scalar = scalar_alias;
      core_count++;
    }
  }
  free(cores);
  for (CExport *e = c->exports; e; e = e->next) {
    /* The export's own file-scope declaration carries its declared type;
       an export bound to a bare expression keeps what inference reached.
       The bound expression's first identifier names the function that
       serves the export, so a same-name internal helper never hijacks
       the view: a different function leaves the export to inference. */
    CVar *bound = NULL;
    if (e->call && e->call->args && e->call->args->next &&
        e->call->args->next->kind == CX_CALL && e->call->args->next->args &&
        e->call->args->next->args->kind == CX_NAME) {
      const char *impl = e->call->args->next->args->text;
      for (CVar *v = c->file_scope->vars; v; v = v->next) {
        if (v->name && !strcmp(v->name, impl)) {
          bound = v;
          break;
        }
      }
    }
    CVar *var = NULL;
    for (CVar *v = c->file_scope->vars; v; v = v->next) {
      if (v->is_global && v->name && !strcmp(exported_name(c, v), e->name) &&
          (!v->file || (c->file && !strcmp(v->file, c->file)))) {
        var = v;
        break;
      }
    }
    if (!var || !var->type) {
      continue;
    }
    if (bound && bound != var && var->type->kind == C_FUNCTION && var->storage == 1) {
      continue; /* a static body of the same name is an internal helper */
    }
    CType *t = var->type;
    if (t->kind == C_VALUE) {
      int kind = cdecl_scalar_kind(&d, var->line);
      if (kind < 0) {
        continue; /* bare zx_value, no declared kind: inference keeps it */
      }
      uint32_t at = scalar(d.r, (uint32_t)kind);
      /* ZX_ARRAY on the declaration line reads the constant as an array
         of its declared element type, one nesting level per instance. */
      while (cdecl_annotation(&d, var->line, "ZX_ARRAY")) {
        uint32_t mark = d.r->pending_count;
        emit(d.r, ZX_TYPE_ARRAY);
        emit(d.r, at);
        at = intern_at(d.r, mark);
      }
      cdecl_sign(&d, e->name, at);
      continue;
    }
    uint32_t signature = cdecl_type(&d, t, var->line);
    uint64_t used = cdecl_parameters(&d, t, 0);
    if (used && !cdecl_overload(&d, t)) {
      if (t->kind != C_FUNCTION) {
        cdecl_fail(&d, "type variables require an exported function signature");
      }
      signature = cdecl_bind(&d, t, signature);
    }
    cdecl_sign(&d, e->name, signature);
  }
  free(d.done);
  free(d.shapes);
  /* One walk consumes each annotation once (two members may share a line),
     but the annotations belong to the C99 parse, not to this walk: clear
     the flags so a second walk of the same unit sees them all again. */
  for (CAnnotation *a = c->annotations; a; a = a->next) {
    a->used = 0;
  }
  for (size_t i = 0; i < typedef_count; i++) {
    typedefs[i]->name = written[i];
  }
  free(written);
  free(typedefs);
}

uint32_t type_records_signature(TypeRecorder *r, const char *name) {
  for (uint32_t i = 0; i < r->sig_count; i++) {
    if (!strcmp(r->sig_names[i], name)) {
      return r->sig_offsets[i];
    }
  }
  return UINT32_MAX;
}

typedef struct {
  ZxProgram *p;
  uint32_t *places; /* for each old offset the new one + 1, or KEEP */
  uint32_t *queue, count, capacity;
} Compaction;

enum { COMPACT_KEEP = UINT32_MAX };

static void keep_record(void *ctx, uint32_t *child) {
  Compaction *c = ctx;
  if (c->places[*child]) {
    return;
  }
  c->places[*child] = COMPACT_KEEP;
  if (c->count == c->capacity) {
    c->capacity = c->capacity ? c->capacity * 2 : 64;
    c->queue = grow(c->queue, c->capacity, sizeof *c->queue);
  }
  c->queue[c->count++] = *child;
}

static void place_child(void *ctx, uint32_t *child) {
  *child = ((Compaction *)ctx)->places[*child] - 1;
}

/* Whether the use at AT means the library's generic type, and RECORD is a type of the
   program that only has the same name. */
static int library_application(const ZxProgram *p, uint32_t at, uint32_t record) {
  if (p->descriptors[at] != ZX_TYPE_APPLICATION ||
      (p->descriptors[record] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_TEMPLATE) {
    return 0;
  }
  char *name = zx_to_utf8(NULL, p->strings[p->descriptors[at + 1]]);
  int builtin = type_views_builtin(name);
  free(name);
  return builtin;
}

/* Keeps what the records in the queue lead to, and marks the names without a record in
   MISSING. Returns how many uses they have. */
static uint32_t keep_reached(Compaction *c, const uint32_t *names,
                             unsigned char *missing) {
  ZxProgram *p = c->p;
  uint32_t unknown = 0;
  while (c->count) {
    uint32_t at = c->queue[--c->count];
    uint32_t tag = p->descriptors[at] & TYPE_RECORD_TAG_MASK;
    walk_children(p, at, c, keep_record);
    if (tag == ZX_TYPE_NAMED || tag == ZX_TYPE_APPLICATION) {
      uint32_t record = names[p->descriptors[at + 1]];
      if (record--) {
        if (!library_application(p, at, record)) {
          keep_record(c, &record);
        }
      } else if (missing) {
        missing[p->descriptors[at + 1]] = 2;
        unknown++;
      }
    }
  }
  return unknown;
}

unsigned char *type_records_missing(ZxProgram *p, uint32_t *types, uint32_t count) {
  Compaction c = {.p = p, .places = calloc(p->descriptor_words + 1, sizeof *c.places)};
  unsigned char *missing = calloc(p->string_count + 1, 1);
  if (!c.places || !missing) {
    zx_error("out of memory");
  }
  const ZxModule *root = &p->modules[p->root];
  for (uint32_t i = 0; i < root->export_count; i++) {
    uint32_t descriptor = root->exports[i].descriptor;
    if (descriptor != UINT32_MAX) {
      keep_record(&c, &descriptor);
    }
  }
  for (uint32_t i = 0; i < count; i++) {
    keep_record(&c, &types[i]);
  }
  uint32_t *names = type_views_names(p, types, count);
  uint32_t unknown = keep_reached(&c, names, missing);
  free(names);
  free(c.places);
  free(c.queue);
  if (!unknown) {
    free(missing);
    return NULL;
  }
  for (uint32_t i = 0; i < p->string_count; i++) {
    if (missing[i]) {
      char *name = zx_to_utf8(NULL, p->strings[i]);
      missing[i] = type_views_builtin(name) ? 1 : 2;
      free(name);
    }
  }
  return missing;
}

/* An image explains the values it exports itself. The types of modules within it
   and of packages it was built from served this compilation, and go. */
void type_records_compact(ZxProgram *p, uint32_t *types, uint32_t count, int keep) {
  if (!p->descriptor_words) {
    return;
  }
  uint32_t *names = type_views_names(p, types, count);
  Compaction c = {.p = p, .places = calloc(p->descriptor_words, sizeof *c.places)};
  if (!c.places) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < p->module_count; i++) {
    for (uint32_t k = 0; k < p->modules[i].export_count; k++) {
      uint32_t *descriptor = &p->modules[i].exports[k].descriptor;
      if (i != p->root) {
        *descriptor = UINT32_MAX;
      } else if (*descriptor != UINT32_MAX) {
        keep_record(&c, descriptor);
      }
    }
  }
  for (uint32_t i = 0; keep && i < count; i++) {
    keep_record(&c, &types[i]);
  }
  uint32_t listed = type_records_public(p);
  if (listed != UINT32_MAX) {
    keep_record(&c, &listed);
  }
  keep_reached(&c, names, NULL);
  /* Children come first, so one pass in table order moves every record. */
  uint32_t words = 0;
  p->descriptor_count = 0;
  for (uint32_t at = 0, next = 1; next && at < p->descriptor_words; at = next) {
    next = type_records_next(p, at);
    if (!c.places[at]) {
      continue;
    }
    uint32_t length = (next ? next : p->descriptor_words) - at;
    walk_children(p, at, &c, place_child);
    memmove(p->descriptors + words, p->descriptors + at,
            length * sizeof *p->descriptors);
    c.places[at] = words + 1;
    words += length;
    p->descriptor_count++;
  }
  p->descriptor_words = words;
  ZxModule *root = &p->modules[p->root];
  for (uint32_t k = 0; k < root->export_count; k++) {
    if (root->exports[k].descriptor != UINT32_MAX) {
      place_child(&c, &root->exports[k].descriptor);
    }
  }
  for (uint32_t i = 0; keep && i < count; i++) {
    place_child(&c, &types[i]);
  }
  free(c.places);
  free(c.queue);
  free(names);
}

/* The dump mirrors the table a reader would walk: every entry is
   self-delimiting by tag, so sequential parsing needs no side table. */
static const char *scalar_name(uint32_t kind) {
  if (kind == ZX_TYPE_TOP) {
    return "unknown";
  }
  if (kind == ZX_TYPE_UNDEFINED) {
    return "undefined";
  }
  if (kind >= ZX_TYPE_BIGINT) {
    static const char *const names[] = {"bigint", "never", "object", "symbol"};
    return kind <= ZX_TYPE_SYMBOL ? names[kind - ZX_TYPE_BIGINT] : "invalid";
  }
  static const char *names[] = {"void",   "number",   "boolean", "string", "array",
                                "object", "function", "null",    "cell",   "userdata",
                                "table",  "promise",  "bytes",   "unknown"};
  return kind < sizeof names / sizeof *names ? names[kind] : "invalid";
}

/* Descriptor names are identifiers, but the table is untrusted input: JSON
   consumers get escaping at the only free-text positions of a record. */
static void json_text(FILE *out, const char *text) {
  for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
    if (*c == '"' || *c == '\\') {
      fprintf(out, "\\%c", *c);
    } else if (*c < 0x20) {
      fprintf(out, "\\u%04x", *c);
    } else if (*c == '/' && c > (const unsigned char *)text && c[-1] == '*') {
      fputs("\\/", out); /* The text may stand in a C comment. */
    } else {
      fputc(*c, out);
    }
  }
}

static void print_text(FILE *out, const char *text, uint32_t *budget) {
  size_t cost = strlen(text) / 16;
  json_text(out, text);
  *budget -= cost < *budget ? (uint32_t)cost : *budget;
}

/* Named types are written out wherever they occur, so types that mention each
   other twice double with every step. BUDGET is what is left to print. With
   WRITTEN, a byte per descriptor word, each is written out once and then named. */
static void print_record(ZxRuntime *runtime, ZxProgram *p, uint32_t at, FILE *out,
                         int depth, uint32_t *budget, unsigned char *written) {
  if (depth > 32 || at >= p->descriptor_words || !*budget || !--*budget) {
    fputs("?", out);
    return;
  }
  uint32_t tag = p->descriptors[at] & TYPE_RECORD_TAG_MASK;
  uint32_t left = p->descriptor_words - at;
  char *text;
  switch (tag) {
  case ZX_TYPE_PARAMETER:
  case ZX_TYPE_TUPLE:
  case ZX_TYPE_GENERIC:
  case ZX_TYPE_OVERLOAD:
  case ZX_TYPE_APPLICATION:
  case ZX_TYPE_INTERSECTION: {
    /* Each of these looks through the whole table. */
    uint32_t cost = p->descriptor_words / 64;
    *budget -= cost < *budget ? cost : *budget;
    type_views_ts_type(runtime, at, out);
    return;
  }
  case ZX_TYPE_SCALAR:
    if (left < 2) {
      fputs("?", out);
      return;
    }
    fputs(scalar_name(p->descriptors[at + 1]), out);
    return;
  case ZX_TYPE_ARRAY:
    if (left < 2) {
      fputs("?", out);
      return;
    }
    fputc('[', out);
    print_record(runtime, p, p->descriptors[at + 1], out, depth + 1, budget, written);
    fputc(']', out);
    return;
  case ZX_TYPE_NOTE:
    if (left < 4) {
      fputs("?", out);
      return;
    }
    if (p->descriptors[at + 2] == ZX_TYPE_NOTE_READONLY) {
      fputs("readonly ", out);
    }
    print_record(runtime, p, p->descriptors[at + 1], out, depth + 1, budget, written);
    return;
  case ZX_TYPE_PROMISE:
    if (left < 2) {
      fputs("?", out);
      return;
    }
    fputs("Promise<", out);
    print_record(runtime, p, p->descriptors[at + 1], out, depth + 1, budget, written);
    fputc('>', out);
    return;
  case ZX_TYPE_NAMED:
    if (left < 2 || p->descriptors[at + 1] >= p->string_count) {
      fputs("?", out);
      return;
    }
    text = zx_to_utf8(runtime, p->strings[p->descriptors[at + 1]]);
    print_text(out, text, budget);
    free(text);
    return;
  case ZX_TYPE_OBJECT: {
    if (left < 3) {
      fputs("?", out);
      return;
    }
    uint32_t name = p->descriptors[at + 1], count = p->descriptors[at + 2];
    if (name != UINT32_MAX && name < p->string_count) {
      text = zx_to_utf8(runtime, p->strings[name]);
      print_text(out, text, budget);
      free(text);
      if (written) {
        if (written[at]) {
          return;
        }
        written[at] = 1;
      }
      fputc(' ', out);
    }
    fputs("{ ", out);
    uint32_t at2 = at + 3;
    for (uint32_t i = 0; i < count && at2 + 3 <= p->descriptor_words; i++) {
      if (i) {
        fputs(", ", out);
      }
      uint32_t field = p->descriptors[at2];
      if (field < p->string_count) {
        text = zx_to_utf8(runtime, p->strings[field]);
        print_text(out, text, budget);
        free(text);
      } else {
        fputs("?", out);
      }
      if (p->descriptors[at2 + 2] & 1) {
        fputs("?: ", out);
      } else {
        fputs(": ", out);
      }
      print_record(runtime, p, p->descriptors[at2 + 1], out, depth + 1, budget,
                   written);
      at2 += 3;
    }
    fputs(" }", out);
    return;
  }
  case ZX_TYPE_FUNCTION: {
    if (left < 2) {
      fputs("?", out);
      return;
    }
    uint32_t count = p->descriptors[at + 1];
    uint32_t at2 = at + 2;
    uint32_t flags_at = at + 3 + count;
    uint32_t flags = flags_at < p->descriptor_words ? p->descriptors[flags_at] : 0;
    if (flags & ZX_TYPE_FN_PROPERTIES) {
      fputc('(', out);
    }
    fputc('(', out);
    for (uint32_t i = 0; i < count && at2 < p->descriptor_words; i++) {
      if (i) {
        fputs(", ", out);
      }
      if ((flags & ZX_TYPE_FN_REST) && i + 1 == count) {
        fputs("...", out);
      }
      uint32_t param = p->descriptors[at2++];
      print_record(runtime, p, param, out, depth + 1, budget, written);
    }
    if (at + 3 + count < p->descriptor_words && (p->descriptors[at + 3 + count] & 2)) {
      /* The packed-arguments bit: the callable accepts any count. */
      fputs(count ? ", ...args" : "...args", out);
    }
    fputs(") => ", out);
    if (at2 < p->descriptor_words) {
      print_record(runtime, p, p->descriptors[at2++], out, depth + 1, budget, written);
    }
    if (flags & ZX_TYPE_FN_PROPERTIES) {
      uint32_t property_at = flags_at + 1 + !!(flags & ZX_TYPE_FN_PARAM_FLAGS);
      fputs(") & ", out);
      print_record(runtime, p, p->descriptors[property_at], out, depth + 1, budget,
                   written);
    }
    return;
  }
  case ZX_TYPE_UNION: {
    if (left < 2) {
      fputs("?", out);
      return;
    }
    uint32_t count = p->descriptors[at + 1], at2 = at + 2;
    for (uint32_t i = 0; i < count && at2 < p->descriptor_words; i++) {
      if (i) {
        fputs(" | ", out);
      }
      print_record(runtime, p, p->descriptors[at2++], out, depth + 1, budget, written);
    }
    return;
  }
  case ZX_TYPE_ALIAS:
    if (left < 3 || p->descriptors[at + 1] >= p->string_count) {
      fputs("?", out);
      return;
    }
    text = zx_to_utf8(runtime, p->strings[p->descriptors[at + 1]]);
    print_text(out, text, budget);
    free(text);
    return;
  case ZX_TYPE_LITERAL: {
    if (left < 3 || p->descriptors[at + 2] >= p->string_count) {
      fputs("?", out);
      return;
    }
    text = zx_to_utf8(runtime, p->strings[p->descriptors[at + 2]]);
    if (p->descriptors[at + 1] == 3) {
      fputc('"', out);
      print_text(out, text, budget);
      fputc('"', out);
    } else if (p->descriptors[at + 1] == 2) {
      fputs(text, out);
    } else {
      fputs(text, out);
    }
    free(text);
    return;
  }
  default:
    fputs("?", out);
  }
}

void type_records_dump(ZxRuntime *runtime, FILE *out) {
  ZxProgram *p = &runtime->program;
  if (!p->descriptors || p->root >= p->module_count) {
    return;
  }
  ZxModule *m = &p->modules[p->root];
  for (uint32_t i = 0; i < m->export_count; i++) {
    ZxExport *e = &m->exports[i];
    if (e->descriptor == UINT32_MAX) {
      continue;
    }
    fprintf(out, "export %s = ", zx_to_utf8(runtime, p->strings[e->name]));
    uint32_t budget = PRINT_BUDGET;
    print_record(runtime, p, e->descriptor, out, 0, &budget, NULL);
    fputc('\n', out);
  }
}

void type_records_print(ZxRuntime *runtime, uint32_t descriptor, uint32_t *budget,
                        unsigned char *written, FILE *out) {
  ZxProgram *p = &runtime->program;
  if (descriptor >= p->descriptor_words) {
    fputs("?", out);
    return;
  }
  uint32_t part = *budget < PRINT_BUDGET ? *budget : PRINT_BUDGET, left = part;
  print_record(runtime, p, descriptor, out, 0, &left, written);
  *budget -= part - left;
}

typedef struct {
  ZxProgram *p;
  uint32_t (*resolve)(void *, uint32_t);
  void *ctx;
} MergeRefs;

static void merge_ref(void *ctx, uint32_t pos) {
  MergeRefs *w = ctx;
  uint32_t *word = &w->p->descriptors[pos];
  if (*word != UINT32_MAX) {
    *word = w->resolve(w->ctx, *word);
  }
}

static void rebase_child(void *ctx, uint32_t *child) {
  *child += *(uint32_t *)ctx;
}

void type_records_merge(ZxProgram *p, ZxProgram *q,
                        uint32_t (*resolve)(void *, uint32_t), void *ctx) {
  if (!q->descriptor_words || !q->descriptors) {
    return;
  }
  if (p->descriptor_words > UINT32_MAX - q->descriptor_words) {
    zx_error("too many type descriptors");
  }
  /* Only the image itself exports the types its last record lists. */
  uint32_t listed = type_records_public(q);
  if (listed != UINT32_MAX) {
    q->descriptor_words = listed;
    q->descriptor_count--;
  }
  uint32_t base = p->descriptor_words;
  p->descriptors =
      grow(p->descriptors, base + q->descriptor_words, sizeof *p->descriptors);
  memcpy(p->descriptors + base, q->descriptors,
         q->descriptor_words * sizeof *q->descriptors);
  p->descriptor_count += q->descriptor_count;
  p->descriptor_words = base + q->descriptor_words;
  /* Child offsets are local to the imported table, just like export roots.
     Rebase only appended records; string names, counts and flags are not edges. */
  for (uint32_t at = base; base && at < p->descriptor_words;) {
    uint32_t next = type_records_next(p, at);
    walk_children(p, at, &base, rebase_child);
    if (!next) {
      break;
    }
    at = next;
  }
  MergeRefs w = {p, resolve, ctx};
  /* Only the appended input words carry input-table indices; rebasing the
     host's own entries through the input's string map would corrupt them. */
  walk_string_refs(p, base, &w, merge_ref);
}

/* ---------- descriptor reading: import-time type binding ---------- */

/* Rebuilds frontend Types from a descriptor table so a binary import binds
   its types from the image itself, in every source language. Two passes:
   named records register first, so a NAMED edge closes a cycle regardless
   of entry order; then every entry reads fully, memoized by offset. */
struct TypeViews {
  Frontend *f;
  ZxRuntime *runtime;
  ZxProgram *p;
  Type **memo; /* by word offset */
  Type **named;
  uint32_t named_count, named_capacity;
  /* Aliases register in pass one and take their target's type after the
     full read, when the target entry is filled. */
  Symbol **alias_syms;
  uint32_t *alias_at;
  uint32_t alias_count, alias_capacity;
  uint32_t *records; /* type_views_names */
  size_t syntax_left;
  Source *source;
  uint32_t *slots; /* for each string, its place in named + 1 */
  Scope *scope;
};

static const char *descriptor_text(TypeViews *r, uint32_t index) {
  char *text = zx_to_utf8(r->runtime, r->p->strings[index]);
  char *copy = source_text(&r->f->arena, text, strlen(text));
  free(text);
  return copy;
}

static Type *read_type(TypeViews *r, uint32_t at);

static Type *read_named(TypeViews *r, uint32_t name) {
  uint32_t slot = name < r->p->string_count ? r->slots[name] : 0;
  return slot ? r->named[slot - 1] : NULL;
}

static Type *read_syntax(TypeViews *r, Node *n) {
  return frontend_type(r->f, r->scope ? r->scope : r->f->builtins, n);
}

/* Syntax for types that are already read. */
static Node *read_node(TypeViews *r, int kind) {
  Source *source = source_alloc(&r->f->arena, sizeof *source);
  *source = (Source){"#descriptor.ts", "", 0, &r->f->arena};
  return source_node(source, kind, 0);
}

static Node *read_item(TypeViews *r, uint32_t at) {
  Node *item = read_node(r, N_TYPE_NAME);
  item->text = "unknown";
  item->type = read_type(r, at);
  return item;
}

/* The member's key kind when it is an index signature, or -1. */
static int read_indexer(const char *name) {
  if (type_views_bracket(name) != TYPE_VIEWS_INDEX) {
    return -1;
  }
  const char *key = strchr(name, ':') + 2;
  return !strncmp(key, "number", 6)   ? ZX_NUMBER
         : !strncmp(key, "symbol", 6) ? TYPE_SYMBOL
                                      : ZX_STRING;
}

#include "descriptor_syntax.h"

static void read_indexes(TypeViews *r, Type *t, uint32_t at) {
  for (uint32_t k = 0, count = r->p->descriptors[at + 2]; k < count; k++) {
    const uint32_t *field = r->p->descriptors + at + 3 + 3 * k;
    int key = read_indexer(descriptor_text(r, field[0]));
    if (key < 0) {
      continue;
    }
    Type *value = read_type(r, field[1]);
    unsigned readonly = field[2] >> 1;
    if (key == ZX_NUMBER) {
      t->number_index = value;
      t->readonly_number_index = readonly;
    } else if (key == TYPE_SYMBOL) {
      t->symbol_index = value;
      t->readonly_symbol_index = readonly;
    } else {
      t->element = value;
      t->readonly_string_index = readonly;
    }
  }
}

static Symbol *read_properties(TypeViews *r, uint32_t at, uint32_t count) {
  Symbol *first = NULL, **link = &first;
  for (uint32_t k = 0; k < count; k++) {
    uint32_t at2 = at + 3 + 3 * k;
    uint32_t tag = r->p->descriptors[r->p->descriptors[at2 + 1]] & TYPE_RECORD_TAG_MASK;
    if ((tag == ZX_TYPE_FUNCTION || tag == ZX_TYPE_GENERIC ||
         tag == ZX_TYPE_OVERLOAD) &&
        !strcmp(descriptor_text(r, r->p->descriptors[at2]), "new")) {
      continue; /* read_construct takes it. */
    }
    if (read_indexer(descriptor_text(r, r->p->descriptors[at2])) >= 0) {
      continue; /* read_indexes takes it. */
    }
    Symbol *field = source_alloc(&r->f->arena, sizeof *field);
    *field = (Symbol){.name = descriptor_text(r, r->p->descriptors[at2]),
                      .type = read_type(r, r->p->descriptors[at2 + 1]),
                      .optional = (int)(r->p->descriptors[at2 + 2] & 1)};
    if (r->p->descriptors[at2 + 2] >> 1) {
      field->declaration = read_node(r, N_PROPERTY);
      field->declaration->flags = F_READONLY;
    }
    *link = field;
    link = &field->next;
  }
  return first;
}

/* The signatures `new` runs, taken from a record's member of that name. */
static Type *read_construct(TypeViews *r, uint32_t at) {
  ZxProgram *p = r->p;
  for (uint32_t k = 0, count = p->descriptors[at + 2]; k < count; k++) {
    uint32_t member = p->descriptors[at + 4 + 3 * k];
    uint32_t tag = p->descriptors[member] & TYPE_RECORD_TAG_MASK;
    if ((tag != ZX_TYPE_FUNCTION && tag != ZX_TYPE_GENERIC &&
         tag != ZX_TYPE_OVERLOAD) ||
        strcmp(descriptor_text(r, p->descriptors[at + 3 + 3 * k]), "new")) {
      continue;
    }
    Type *first = NULL, **link = &first;
    for (Type *fn = read_type(r, member); fn; fn = fn->next) {
      Type *copy = source_alloc(&r->f->arena, sizeof *copy);
      *copy = *fn;
      copy->constructor = 1;
      copy->next = NULL;
      *link = copy;
      link = &copy->next;
    }
    return first;
  }
  return NULL;
}

/* Gives a callable the properties of OBJECT and the signatures `new` runs. */
static void read_value(TypeViews *r, Type *t, uint32_t object) {
  Type *construct = read_construct(r, object);
  Symbol *properties = read_properties(r, object, r->p->descriptors[object + 2]);
  if (construct) {
    /* The checker looks for construct signatures at the head. */
    Type *call = source_alloc(&r->f->arena, sizeof *call);
    *call = *t;
    *t = *construct;
    Type *last = t;
    while (last->next) {
      last = last->next;
    }
    last->next = call;
    /* A class has no call signatures, so this is a function with new. */
    t->construct_signature = 1;
  }
  t->properties = properties;
  read_indexes(r, t, object);
}

static Type *read_type(TypeViews *r, uint32_t at) {
  ZxProgram *p = r->p;
  if (at >= p->descriptor_words || r->memo[at]) {
    return at < p->descriptor_words ? r->memo[at] : NULL;
  }
  Type *t = NULL;
  switch (p->descriptors[at] & TYPE_RECORD_TAG_MASK) {
  case ZX_TYPE_PARAMETER:
    /* Variable entries are bound under their generic descriptor. They are
       not independent exported types or globally shared inference variables. */
    t = frontend_primitive(r->f, TYPE_UNKNOWN);
    break;
  case ZX_TYPE_OVERLOAD: {
    /* Each member may hold several signatures; construct signatures come with
       the first one and stay ahead of every call. */
    Type **link = &t;
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      for (Type *fn = read_type(r, p->descriptors[at + 2 + k]); fn; fn = fn->next) {
        Type *copy = source_alloc(&r->f->arena, sizeof *copy);
        *copy = *fn;
        copy->next = NULL;
        *link = copy;
        link = &copy->next;
      }
    }
    break;
  }
  case ZX_TYPE_GENERIC: {
    uint32_t body = p->descriptors[at + 2 + p->descriptors[at + 1]];
    uint32_t flags_at = body + 3 + p->descriptors[body + 1];
    uint32_t flags = p->descriptors[flags_at];
    t = read_syntax(r, syntax_function(r, at, 0));
    if (flags & ZX_TYPE_FN_PROPERTIES) {
      read_value(r, t,
                 p->descriptors[flags_at + 1 + !!(flags & ZX_TYPE_FN_PARAM_FLAGS)]);
    }
    break;
  }
  case ZX_TYPE_TUPLE: {
    Node *tuple = read_node(r, N_TYPE_TUPLE);
    Node **tail = &tuple->items;
    for (uint32_t k = 0, count = p->descriptors[at + 1]; k < count; k++) {
      unsigned kinds = 0;
      uint32_t inner = type_views_position(p, p->descriptors[at + 2 + k], &kinds, NULL);
      Node *item = read_item(r, inner);
      if (kinds) {
        *tail = read_node(r, N_TYPE_TUPLE_ITEM);
        (*tail)->flags = kinds & (1u << ZX_TYPE_NOTE_REST) ? F_REST : F_OPTIONAL;
        (*tail)->a = item;
      } else {
        *tail = item;
      }
      tail = &(*tail)->next;
    }
    t = read_syntax(r, tuple);
    break;
  }
  case ZX_TYPE_INTERSECTION: {
    Node *all = read_item(r, p->descriptors[at + 2]);
    for (uint32_t k = 1, count = p->descriptors[at + 1]; k < count; k++) {
      Node *both = read_node(r, N_TYPE_INTERSECTION);
      both->a = all;
      both->b = read_item(r, p->descriptors[at + 2 + k]);
      all = both;
    }
    t = read_syntax(r, all);
    break;
  }
  case ZX_TYPE_APPLICATION: {
    Node *use = read_node(r, N_TYPE_NAME);
    use->text = descriptor_text(r, p->descriptors[at + 1]);
    uint32_t record = r->records[p->descriptors[at + 1]];
    int template = record && p->descriptors[record - 1] == ZX_TYPE_TEMPLATE;
    if (!template && !type_views_builtin(use->text)) {
      t = frontend_primitive(r->f, TYPE_ANY);
      break;
    }
    Node **tail = &use->items;
    for (uint32_t k = 0, count = p->descriptors[at + 2]; k < count; k++) {
      /* Pick and its like look at members, so read a named record first. */
      uint32_t item = p->descriptors[at + 3 + k];
      uint32_t named = p->descriptors[item] == ZX_TYPE_NAMED
                           ? r->records[p->descriptors[item + 1]]
                           : 0;
      if (named && p->descriptors[named - 1] == ZX_TYPE_OBJECT) {
        read_type(r, named - 1);
      }
      *tail = read_item(r, item);
      tail = &(*tail)->next;
    }
    /* Without a template the name means the library's type, also when the program has a
       type of that name. */
    t = template ? read_syntax(r, use) : frontend_type(r->f, r->f->builtins, use);
    break;
  }
  case ZX_TYPE_SCALAR: {
    uint32_t kind = p->descriptors[at + 1];
    if (kind == ZX_TYPE_BYTES) {
      Node *bytes = read_node(r, N_TYPE_NAME);
      bytes->text = "Uint8Array";
      t = frontend_type(r->f, r->f->builtins, bytes);
    } else if (kind == ZX_TYPE_UNDEFINED) {
      t = frontend_undefined(r->f);
    } else if (kind == ZX_TYPE_TOP) {
      t = frontend_primitive(r->f, TYPE_UNKNOWN);
    } else if (kind == ZX_PROMISE) {
      t = frontend_promise(r->f, NULL);
    } else if (kind >= ZX_TYPE_BIGINT && kind <= ZX_TYPE_SYMBOL) {
      static const int kinds[] = {TYPE_BIGINT, TYPE_NEVER, TYPE_NON_PRIMITIVE,
                                  TYPE_SYMBOL};
      t = frontend_primitive(r->f, kinds[kind - ZX_TYPE_BIGINT]);
    } else if (kind > ZX_PROMISE) {
      /* The opaque scalar is the dynamic boundary: read it as any. */
      t = frontend_primitive(r->f, TYPE_ANY);
    } else {
      t = frontend_primitive(r->f, (int)kind);
    }
    break;
  }
  case ZX_TYPE_NOTE:
    t = read_type(r, p->descriptors[at + 1]);
    if (p->descriptors[at + 2] == ZX_TYPE_NOTE_READONLY && t && t->kind == ZX_ARRAY) {
      Type *list = frontend_primitive(r->f, ZX_ARRAY);
      *list = *t;
      list->readonly_array = 1;
      if (t->syntax) {
        list->syntax =
            source_node(t->syntax->source, t->syntax->kind, t->syntax->start);
        *list->syntax = *t->syntax;
        list->syntax->flags |= F_READONLY;
      }
      t = list;
    }
    break;
  case ZX_TYPE_ARRAY:
    t = frontend_primitive(r->f, ZX_ARRAY);
    t->element = read_type(r, p->descriptors[at + 1]);
    break;
  case ZX_TYPE_PROMISE:
    t = frontend_promise(r->f, read_type(r, p->descriptors[at + 1]));
    break;
  case ZX_TYPE_OBJECT: {
    uint32_t name = p->descriptors[at + 1];
    if (name != UINT32_MAX && name < p->string_count) {
      t = read_named(r, name);
    }
    if (!t) {
      t = frontend_primitive(r->f, ZX_OBJECT);
    }
    r->memo[at] = t;
    Type *construct = read_construct(r, at);
    Symbol *properties = read_properties(r, at, p->descriptors[at + 2]);
    if (construct) {
      /* Edges to this record hold its address, so the shape changes in place. */
      *t = *construct;
      /* Only a class lists its prototype. */
      Symbol *known = properties;
      while (known && strcmp(known->name, "prototype")) {
        known = known->next;
      }
      t->construct_signature = !known;
    }
    t->properties = properties;
    read_indexes(r, t, at);
    break;
  }
  case ZX_TYPE_FUNCTION: {
    uint32_t count = p->descriptors[at + 1];
    uint32_t flags_at = at + 3 + count;
    uint32_t flags = flags_at < p->descriptor_words ? p->descriptors[flags_at] : 0;
    int packed = (flags & 2) != 0;
    /* Bit 4 announces a word of per-parameter optional bits right after
       the flags; optionals trail, so the first set bit ends the required
       prefix. Readers that predate the bit skip it. */
    uint32_t pflags =
        (flags & ZX_TYPE_FN_PARAM_FLAGS) && flags_at + 1 < p->descriptor_words
            ? p->descriptors[flags_at + 1]
            : 0;
    t = frontend_primitive(r->f, ZX_FUNCTION);
    if (packed) {
      /* The packed-arguments bit: the callable takes raw arguments of any
         count, matching the source-level inference. */
      t->takes_arguments = 1;
      t->arity = 0;
      t->required = 0;
    } else {
      t->arity = count;
      t->descriptor_optional_mask = pflags;
      uint32_t required = count;
      for (uint32_t k = 0; k < count; k++) {
        if (type_parameter_optional(pflags, k)) {
          required = k;
          break;
        }
      }
      t->required = required;
    }
    t->parameters =
        source_alloc(&r->f->arena, (count ? count : 1) * sizeof *t->parameters);
    for (uint32_t k = 0; k < count; k++) {
      t->parameters[k] = read_type(r, p->descriptors[at + 2 + k]);
    }
    if ((flags & ZX_TYPE_FN_REST) && count) {
      /* The checker holds the type of one collected argument. */
      t->rest = 1;
      Type *each = t->parameters[count - 1]->element;
      t->parameters[count - 1] = each ? each : frontend_primitive(r->f, TYPE_ANY);
      t->required = t->required < count ? t->required : count - 1;
    }
    t->result = read_type(r, p->descriptors[at + 2 + count]);
    if (flags & ZX_TYPE_FN_GUARD) {
      const uint32_t *guard =
          p->descriptors + flags_at + zx_type_function_extra(flags) - 2;
      t->predicate_parameter = guard[0];
      t->assertion = (int)guard[1];
      t->predicate = guard[2] != UINT32_MAX ? read_type(r, guard[2]) : NULL;
    }
    if (flags & ZX_TYPE_FN_PROPERTIES) {
      read_value(r, t,
                 p->descriptors[flags_at + 1 + !!(flags & ZX_TYPE_FN_PARAM_FLAGS)]);
    }
    break;
  }
  case ZX_TYPE_UNION: {
    uint32_t count = p->descriptors[at + 1];
    if (!count) {
      t = frontend_primitive(r->f, TYPE_UNKNOWN);
      break;
    }
    Type **members = malloc(count * sizeof *members);
    if (!members) {
      zx_error("out of memory");
    }
    for (uint32_t k = 0; k < count; k++) {
      members[k] = read_type(r, p->descriptors[at + 2 + k]);
    }
    t = members[0];
    for (uint32_t k = 1; k < count; k++) {
      Type *part = frontend_primitive(r->f, TYPE_UNION);
      part->element = t;
      part->result = members[k];
      t = part;
    }
    free(members);
    break;
  }
  case ZX_TYPE_NAMED: {
    t = read_named(r, p->descriptors[at + 1]);
    if (!t) {
      t = frontend_primitive(r->f, TYPE_UNKNOWN);
    }
    break;
  }
  case ZX_TYPE_ALIAS: {
    /* The target precedes the alias; NAMED edges hold the registered
       placeholder, so the target's shape is copied into it in place. */
    Type *target = read_type(r, p->descriptors[at + 2]);
    Type *placeholder = read_named(r, p->descriptors[at + 1]);
    if (placeholder && placeholder != target) {
      *placeholder = *target;
      t = placeholder;
    } else {
      t = target;
    }
    break;
  }
  case ZX_TYPE_LITERAL: {
    /* A literal keeps its value so narrowing and comparisons stay exact. */
    uint32_t kind = p->descriptors[at + 1];
    const char *text = descriptor_text(r, p->descriptors[at + 2]);
    t = frontend_primitive(r->f, TYPE_LITERAL);
    t->element = frontend_primitive(r->f, kind == 3   ? ZX_STRING
                                          : kind == 2 ? ZX_BOOLEAN
                                                      : ZX_NUMBER);
    t->name = text;
    break;
  }
  default:
    t = frontend_primitive(r->f, TYPE_UNKNOWN);
  }
  r->memo[at] = t;
  return t;
}

TypeViews *type_records_bind(Frontend *f, ZxRuntime *runtime, Scope *type_exports) {
  ZxProgram *p = &runtime->program;
  TypeViews *r = calloc(1, sizeof *r);
  if (!r) {
    zx_error("out of memory");
  }
  *r = (TypeViews){
      .f = f,
      .runtime = runtime,
      .p = p,
      .memo = calloc(p->descriptor_words ? p->descriptor_words : 1, sizeof *r->memo),
      .named =
          malloc((p->descriptor_count ? p->descriptor_count : 1) * sizeof *r->named),
      .records = type_views_names(p, NULL, 0),
      .syntax_left = 4 * 1024 * 1024,
      .source = source_alloc(&f->arena, sizeof *r->source),
      .slots = calloc(p->string_count ? p->string_count : 1, sizeof *r->slots)};
  *r->source = (Source){"#descriptor.ts", "", 0, &f->arena};
  r->scope = type_exports;
  if (!r->memo || !r->slots || !r->named) {
    zx_error("out of memory");
  }
  /* Pass one registers every named record so NAMED edges resolve before
     their record entry is read; with a scope, importers can name them. */
  for (uint32_t at = 0; at + 2 <= p->descriptor_words;) {
    uint32_t tag = p->descriptors[at] & TYPE_RECORD_TAG_MASK;
    if (tag == ZX_TYPE_OBJECT || tag == ZX_TYPE_ALIAS) {
      uint32_t name = p->descriptors[at + 1];
      if (name != UINT32_MAX && name < p->string_count) {
        const char *text = descriptor_text(r, name);
        if (!r->slots[name]) {
          Source *source = source_alloc(&f->arena, sizeof *source);
          *source = (Source){"", text, strlen(text), &f->arena};
          Node *node =
              source_node(source, tag == ZX_TYPE_ALIAS ? N_TYPE : N_INTERFACE, 0);
          node->text = text;
          node->flags = F_EXPORT;
          if (tag == ZX_TYPE_ALIAS) {
            /* The alias registers a placeholder so NAMED edges to the name
               resolve; it takes its target's shape once the table is read. */
            node->annotation = source_node(source, N_TYPE_OBJECT, 0);
            Type *record = frontend_primitive(f, TYPE_UNKNOWN);
            r->named[r->named_count++] = record;
            r->slots[name] = r->named_count;
            if (r->alias_count == r->alias_capacity) {
              r->alias_capacity = r->alias_capacity ? r->alias_capacity * 2 : 8;
              r->alias_syms =
                  grow(r->alias_syms, r->alias_capacity, sizeof *r->alias_syms);
              r->alias_at = grow(r->alias_at, r->alias_capacity, sizeof *r->alias_at);
            }
            r->alias_syms[r->alias_count] =
                type_exports ? frontend_declare(f, type_exports, text, node, 1) : NULL;
            if (r->alias_syms[r->alias_count]) {
              r->alias_syms[r->alias_count]->type = record;
            }
            r->alias_at[r->alias_count++] = at;
          } else {
            /* The name resolution reads the declaration's annotation before it
               reads the symbol's type; give the minted interface a body so the
               descriptor-built record stays the type of its name. */
            node->annotation = source_node(source, N_TYPE_OBJECT, 0);
            Type *record = frontend_primitive(f, ZX_OBJECT);
            record->syntax = node;
            r->named[r->named_count++] = record;
            r->slots[name] = r->named_count;
            if (type_exports) {
              Symbol *s = frontend_declare(f, type_exports, text, node, 1);
              s->type = record;
            }
          }
        }
      }
    }
    if (tag == ZX_TYPE_TEMPLATE && type_exports) {
      Node *declaration = read_declaration(r, at);
      declaration->symbol =
          frontend_declare(f, type_exports, declaration->text, declaration, 1);
    }
    uint32_t next = type_records_next(p, at);
    if (!next) {
      break;
    }
    at = next;
  }
  /* Pass two fills the named skeletons and what they mention. Exported values
     are read when asked for. A record that mentions a type parameter is only
     read within the declaration that binds it. */
  for (uint32_t at = 0; at + 2 <= p->descriptor_words;) {
    uint32_t tag = p->descriptors[at] & TYPE_RECORD_TAG_MASK;
    if (tag == ZX_TYPE_ALIAS ||
        (tag == ZX_TYPE_OBJECT && p->descriptors[at + 1] != UINT32_MAX)) {
      read_type(r, at);
    }
    uint32_t next = type_records_next(p, at);
    if (!next) {
      break;
    }
    at = next;
  }
  for (uint32_t i = 0; i < r->alias_count; i++) {
    if (r->alias_syms[i]) {
      r->alias_syms[i]->type = read_type(r, r->alias_at[i]);
    }
  }
  return r;
}

Type *type_records_bound(TypeViews *r, uint32_t descriptor) {
  if (descriptor == UINT32_MAX || descriptor >= r->p->descriptor_words) {
    return NULL;
  }
  return read_type(r, descriptor);
}

void type_records_unbind(TypeViews *r) {
  free(r->memo);
  free(r->named);
  free(r->alias_syms);
  free(r->alias_at);
  free(r->records);
  free(r->slots);
  free(r);
}
