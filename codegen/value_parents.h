/* The parents that ziran/javascript/parents makes for the kinds of values below the
 * classes. An image names the kinds that its live code can ask for. */

enum {
  EVERY, /* As a new realm does. */
  VALUE_KINDS = 128,
  RECORDS = 1,
  GENERATOR_FUNCTIONS = 5,
  ASYNC_GENERATOR_FUNCTIONS = 6,
  GENERATORS = 10 /* What they make has a kind this much higher. */
};

/* Which code can have a value of the kind. */
enum { ANY_CODE, LATER, TABLES, BYTES, BIG, SYMBOLS, SHARED };

typedef struct {
  const char *maker, *names, *symbols; /* Texts of well-known symbols. */
  unsigned char kind, last, base, source;
  unsigned short builtin; /* The constructor, or 0. */
} ValueParent;

/* NAMES has the keys that the maker gives, except the methods that the image registers.
 * A value of the kind has one with a star itself, so reading it asks for nothing.
 * Entries with one base come after it. */
static const ValueParent value_parents[] = {
    {"recordParent", "constructor __proto__", "", 1, 1, 0, ANY_CODE, ZX_BUILTIN_OBJECT},
    {"listParent", "constructor", "iterator", 2, 2, 1, ANY_CODE, ZX_BUILTIN_ARRAY},
    {"functionParent", "constructor *length *name caller arguments", "hasInstance", 3,
     3, 1, ANY_CODE, 0},
    {"asyncParent", "constructor", "toStringTag", 4, 4, 3, LATER, 0},
    {"generatorFunctionParent", "constructor prototype", "toStringTag", 5, 5, 3, SHARED,
     0},
    {"asyncGeneratorFunctionParent", "constructor prototype", "toStringTag", 6, 6, 3,
     SHARED, 0},
    {"truthParent", "constructor", "", 7, 7, 1, ANY_CODE, ZX_BUILTIN_BOOLEAN},
    {"numberParent", "constructor", "", 8, 8, 1, ANY_CODE, ZX_BUILTIN_NUMBER},
    {"textParent", "constructor *length", "iterator", 9, 9, 1, ANY_CODE,
     ZX_BUILTIN_STRING},
    {"bigParent", "constructor", "", 10, 10, 1, BIG, ZX_BUILTIN_BIGINT},
    {"symbolParent", "constructor", "", 11, 11, 1, SYMBOLS, ZX_BUILTIN_SYMBOL},
    {"promiseParent", "constructor then catch finally", "toStringTag", 12, 12, 1, LATER,
     0},
    {"iteratorParent", "constructor", "iterator", 13, 13, 1, SHARED, 0},
    {"asyncIteratorParent", "", "asyncIterator", 14, 14, 1, SHARED, 0},
    {"generatorParent", "constructor", "toStringTag", 15, 15, 13, SHARED, 0},
    {"asyncGeneratorParent", "constructor", "toStringTag", 16, 16, 14, SHARED, 0},
    {"viewParent", "constructor buffer byteLength byteOffset length",
     "iterator toStringTag", 17, 17, 1, BYTES, 0},
    {"itemsParent", "next", "iterator toStringTag", 20, 23, 13, ANY_CODE, 0},
    {"mapParent", "constructor", "iterator toStringTag", 32, 32, 1, TABLES,
     ZX_BUILTIN_MAP},
    {"setParent", "constructor keys", "iterator toStringTag", 33, 33, 1, TABLES,
     ZX_BUILTIN_SET},
    {"weakMapParent", "constructor", "toStringTag", 34, 34, 1, TABLES,
     ZX_BUILTIN_WEAK_MAP},
    {"weakSetParent", "constructor", "toStringTag", 35, 35, 1, TABLES,
     ZX_BUILTIN_WEAK_SET},
    {"weakRefParent", "constructor", "toStringTag", 36, 36, 1, TABLES,
     ZX_BUILTIN_WEAK_REF},
    {"registryParent", "constructor", "toStringTag", 37, 37, 1, TABLES,
     ZX_BUILTIN_FINALIZATION_REGISTRY},
    {"numericParent",
     "constructor byteLength maxByteLength resizable detached slice resize transfer "
     "transferToFixedLength",
     "toStringTag", 49, 49, 1, BYTES, 0},
    {"numericParent", "constructor BYTES_PER_ELEMENT", "toStringTag", 50, 59, 17, BYTES,
     0},
    {"numericParent",
     "constructor buffer byteLength byteOffset getInt8 getUint8 getInt16 getUint16 "
     "getInt32 getUint32 getFloat16 getFloat32 getFloat64 getBigInt64 getBigUint64 "
     "setInt8 setUint8 setInt16 setUint16 setInt32 setUint32 setFloat16 setFloat32 "
     "setFloat64 setBigInt64 setBigUint64",
     "toStringTag", 60, 60, 1, BYTES, 0},
    {"numericParent", "constructor BYTES_PER_ELEMENT", "toStringTag", 61, 62, 17, BYTES,
     0},
    {"numericParent", "constructor byteLength maxByteLength growable slice grow",
     "toStringTag", 63, 63, 1, BYTES, 0},
    {"errorParent", "constructor name message toString stack", "", 64, 64, 1, ANY_CODE,
     ZX_BUILTIN_ERROR},
    {"evalErrorParent", "constructor name message", "", 65, 65, 64, TABLES,
     ZX_BUILTIN_EVAL_ERROR},
    {"rangeErrorParent", "constructor name message", "", 66, 66, 64, ANY_CODE,
     ZX_BUILTIN_RANGE_ERROR},
    {"referenceErrorParent", "constructor name message", "", 67, 67, 64, ANY_CODE,
     ZX_BUILTIN_REFERENCE_ERROR},
    {"syntaxErrorParent", "constructor name message", "", 68, 68, 64, ANY_CODE,
     ZX_BUILTIN_SYNTAX_ERROR},
    {"typeErrorParent", "constructor name message", "", 69, 69, 64, ANY_CODE,
     ZX_BUILTIN_TYPE_ERROR},
    {"uriErrorParent", "constructor name message", "", 70, 70, 64, ANY_CODE,
     ZX_BUILTIN_URI_ERROR},
    {"aggregateErrorParent", "constructor name message", "", 71, 71, 64, TABLES,
     ZX_BUILTIN_AGGREGATE_ERROR},
    {"suppressedErrorParent", "constructor name message", "", 72, 72, 64, TABLES,
     ZX_BUILTIN_SUPPRESSED_ERROR}};

/* The kinds by the names that PROTOTYPE takes for them. */
static const char *const value_parent_names[] = {[EVERY] = "ShadowRealmConstructor",
                                                 "Object",
                                                 "Array",
                                                 "Function",
                                                 "AsyncFunction",
                                                 "GeneratorFunction",
                                                 "AsyncGeneratorFunction",
                                                 "Boolean",
                                                 "Number",
                                                 "String",
                                                 "BigInt",
                                                 "Symbol",
                                                 "Promise",
                                                 "Iterator",
                                                 "AsyncIterator",
                                                 "Generator",
                                                 "AsyncGenerator",
                                                 "TypedArray",
                                                 [32] = "Map",
                                                 "Set",
                                                 "WeakMap",
                                                 "WeakSet",
                                                 "WeakRef",
                                                 "FinalizationRegistry",
                                                 [49] = "ArrayBuffer",
                                                 "Int8Array",
                                                 "Uint8Array",
                                                 "Uint8ClampedArray",
                                                 "Int16Array",
                                                 "Uint16Array",
                                                 "Int32Array",
                                                 "Uint32Array",
                                                 "Float32Array",
                                                 "Float64Array",
                                                 "Float16Array",
                                                 "DataView",
                                                 "BigInt64Array",
                                                 "BigUint64Array",
                                                 "SharedArrayBuffer",
                                                 [64] = "Error",
                                                 "EvalError",
                                                 "RangeError",
                                                 "ReferenceError",
                                                 "SyntaxError",
                                                 "TypeError",
                                                 "URIError",
                                                 "AggregateError",
                                                 "SuppressedError"};

/* What live code does that can lead to a parent. */
typedef struct {
  unsigned char *names; /* By text: 1 as a value, 2 as the name of a called method. */
  unsigned char asked[VALUE_KINDS];
  unsigned char builtins[UINT16_MAX + 1];
  uint32_t name_count;
  int reflects, waits, bytes;
} ParentUse;

/* PROTOTYPE with a kind or name that the code gives itself asks for that one only. */
static void note_asked(const ZxProgram *p, ParentUse *use, const ZxInstruction *value) {
  if (value && value->op == ZX_OP_NUMBER) {
    uint64_t bits = (uint64_t)value->args[2] << 32 | value->args[1];
    double kind;
    memcpy(&kind, &bits, sizeof kind);
    if (kind >= 1 && kind < VALUE_KINDS) {
      use->asked[(int)kind] = 1;
    }
  } else if (value && value->op == ZX_OP_STRING) {
    const ZxHeap *name = p->strings[value->args[1]].heap;
    for (size_t i = 0; i < sizeof value_parent_names / sizeof *value_parent_names;
         i++) {
      const char *known = value_parent_names[i];
      size_t n = 0;
      while (known && n < name->length && name->text[n] == (unsigned char)known[n]) {
        n++;
      }
      if (known && n == name->length && !known[n]) {
        use->asked[i] = 1;
      }
    }
  } else {
    use->reflects = 1;
  }
}

static int one_builtin(uint32_t id, const uint16_t *ids, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (ids[i] == id) {
      return 1;
    }
  }
  return 0;
}

static void note_parent_use(const Link *link, uint32_t function, ParentUse *use) {
  /* They give or follow parents of any value, or read its keys by names made at run
   * time. */
  static const uint16_t reflecting[] = {ZX_BUILTIN_GET_PROTOTYPE_OF,
                                        ZX_BUILTIN_OBJECT_SET_PROTOTYPE};
  const ZxProgram *p = link->program;
  const ZxFunction *fn = &p->functions[function];
  int adapter = link->modules[fn->module].adapter;
  const unsigned char *omitted = link->omitted[function];
  uint32_t registers = fn->registers + 1;
  const ZxInstruction **def = calloc(registers, sizeof *def);
  if (!def) {
    zx_error("out of memory");
  }
  use->waits |= fn->result == ZX_RESULT_ASYNC;
  for (uint32_t pc = 0; pc < fn->length; pc++) {
    const ZxInstruction *op = &fn->code[pc];
    if (omitted && omitted[pc]) {
      continue;
    }
    switch (op->op) {
    case ZX_OP_STRING:
      use->names[op->args[1]] |= adapter ? 4 : 1;
      break;
    case ZX_OP_METHOD:
    case ZX_OP_METHOD_SPREAD:
      use->names[op->args[2]] |= 2;
      break;
    case ZX_OP_BUILTIN:
      use->builtins[op->args[1] & UINT16_MAX] = 1;
      use->reflects |=
          one_builtin(op->args[1], reflecting, sizeof reflecting / sizeof *reflecting);
      break;
    case ZX_OP_NATIVE:
    case ZX_OP_SERVICE:
    case ZX_OP_VALUE_SERVICE:
      use->bytes = use->waits = 1;
      break;
    case ZX_OP_CALL: {
      const ZxInstruction *callee = op->args[1] < registers ? def[op->args[1]] : NULL;
      if (callee && callee->op == ZX_OP_BUILTIN &&
          callee->args[1] == ZX_BUILTIN_PROTOTYPE && op->count > 2) {
        note_asked(p, use, op->args[2] < registers ? def[op->args[2]] : NULL);
      }
      /* A function that gets PROTOTYPE itself can ask for any kind. */
      for (uint32_t i = 2; i < op->count; i++) {
        const ZxInstruction *value = op->args[i] < registers ? def[op->args[i]] : NULL;
        use->asked[EVERY] |= value && value->op == ZX_OP_BUILTIN &&
                             value->args[1] == ZX_BUILTIN_PROTOTYPE;
      }
      break;
    }
    default:
      break;
    }
    if (op->count && op->args[0] < registers) {
      def[op->args[0]] = op;
    }
  }
  free(def);
}

/* Whether LIST holds a text that live code names in one of the WAYS. */
static int names_one(Frontend *f, const ParentUse *use, const char *list, int ways) {
  char name[32];
  while (*list) {
    size_t length = strcspn(list, " ");
    snprintf(name, sizeof name, "%.*s", (int)length, list);
    uint32_t text = *name == '*' ? UINT32_MAX : frontend_name(f, name);
    if (text < use->name_count && use->names[text] & ways) {
      return 1;
    }
    list += length + (list[length] == ' ');
  }
  return 0;
}

/* Whether live code names a method that the image registers for KIND as a value. */
static int names_method(Link *link, const ParentUse *use, unsigned kind) {
  static const unsigned char kinds[] = {8, 9, 2, 17};
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    if (kinds[source_methods[i].core / SOURCE_METHOD_KIND] == kind &&
        names_one(link->frontend, use, source_methods[i].name, 1)) {
      return 1;
    }
  }
  for (size_t i = 0; kind >= 32 && kind < 38 && i < SOURCE_TABLE_METHODS; i++) {
    if (names_one(link->frontend, use, source_table_methods[i].name, 1)) {
      return 1;
    }
  }
  return 0;
}

static int can_occur(const Frontend *f, const ParentUse *use,
                     const ValueParent *parent) {
  if (f->only_view_parents && parent->source != BYTES) {
    return 0;
  }
  switch (parent->source) {
  case LATER:
    return use->waits || use->builtins[ZX_BUILTIN_ASYNC_RUN];
  case TABLES:
    return use->builtins[parent->builtin];
  case BYTES:
    return use->bytes || use->builtins[ZX_BUILTIN_NUMERIC_ARRAY];
  case BIG:
    return use->builtins[ZX_BUILTIN_BIGINT];
  case SYMBOLS:
    return use->builtins[ZX_BUILTIN_SYMBOL] || use->builtins[ZX_BUILTIN_SYMBOL_FOR] ||
           use->builtins[ZX_BUILTIN_WELL_KNOWN_SYMBOL];
  case SHARED:
    return 0;
  default:
    return 1;
  }
}

/* Whether code whose operand has an unknown type reads KIND by a computed name. */
static int computed(const Frontend *f, unsigned kind) {
  unsigned kinds = f->dynamic_methods;
  return kinds == (1u << SOURCE_METHOD_KINDS) - 1 ||
         (kind == 8 && kinds >> SOURCE_NUMBER_METHOD & 1) ||
         (kind == 9 && kinds >> SOURCE_TEXT_METHOD & 1) ||
         (kind == 2 && kinds >> SOURCE_ARRAY_METHOD & 1) ||
         (kind >= 17 && kind < 64 && kinds >> SOURCE_VIEW_METHOD & 1);
}

static uint32_t parent_maker(const Frontend *f, const ValueParent *parent) {
  const SourceModule *library =
      strcmp(parent->maker, "promiseParent") ? f->value_parents : f->promise_library;
  int index = library ? c99_function_index(library->c99, parent->maker) : -1;
  return index < 0 ? UINT32_MAX : (uint32_t)index;
}

static unsigned parent_base(const Frontend *f, const ValueParent *parent) {
  return f->only_view_parents && parent->base == RECORDS ? 0 : parent->base;
}

static void ask_parent(Link *link, unsigned kind) {
  for (size_t i = 0; i < sizeof value_parents / sizeof *value_parents; i++) {
    const ValueParent *parent = &value_parents[i];
    uint32_t maker = parent_maker(link->frontend, parent);
    if (kind < parent->kind || kind > parent->last || link->parents[kind] ||
        maker == UINT32_MAX) {
      continue;
    }
    link->parents[kind] = 1;
    mark_function(link, maker);
    if (parent_base(link->frontend, parent)) {
      ask_parent(link, parent->base);
    }
    /* The functions that make generators and the generators' parent name each other. */
    if (kind == GENERATOR_FUNCTIONS || kind == ASYNC_GENERATOR_FUNCTIONS) {
      ask_parent(link, kind + GENERATORS);
    }
  }
}

/* Asks for the parents that the code found live so far can reach. */
static void demand_parents(Link *link) {
  Frontend *f = link->frontend;
  const ZxProgram *p = link->program;
  if (!f->value_parents) {
    return;
  }
  ParentUse *use = calloc(1, sizeof *use);
  unsigned char *names = calloc(p->string_count + 1, 1);
  if (!use || !names) {
    zx_error("out of memory");
  }
  use->names = names;
  use->name_count = p->string_count;
  for (uint32_t i = 0; i < p->function_count; i++) {
    /* The makers' own needs are the bases of their kinds. */
    if (link->live[i] && p->functions[i].module != (uint32_t)f->value_parents->index) {
      note_parent_use(link, i, use);
    }
  }
  int all = !f->only_view_parents &&
            (use->builtins[ZX_BUILTIN_CREATE_REALM] || use->asked[EVERY]);
  int tests = names_one(f, use, "prototype hasInstance @@hasInstance", 1);
  /* Bases come before what goes on at them. A search reaches a base only from a kind
   * that the image names. */
  unsigned char wanted[VALUE_KINDS] = {0};
  for (size_t i = 0; i < sizeof value_parents / sizeof *value_parents; i++) {
    const ValueParent *parent = &value_parents[i];
    for (unsigned kind = parent->kind; kind <= parent->last; kind++) {
      wanted[kind] =
          all ||
          (use->asked[kind] && (!f->only_view_parents || parent->source == BYTES)) ||
          (can_occur(f, use, parent) &&
           (wanted[parent->base] || use->reflects || computed(f, kind) ||
            (tests && (!parent->builtin || use->builtins[parent->builtin])) ||
            names_one(f, use, parent->names, 1 | 2) ||
            names_one(f, use, parent->symbols, 1) || names_method(link, use, kind)));
      if (wanted[kind]) {
        ask_parent(link, kind);
      }
    }
  }
  free(names);
  free(use);
}

/* The entries of the parents asked for, in the image's table. */
static void write_parents(Link *link) {
  Frontend *f = link->frontend;
  /* Instances of a class without another one below it go on at the parent of records.
   */
  for (uint32_t i = 0; i < link->program->parent_count; i++) {
    ZxImageParent *class = &link->program->parents[i];
    class->base = class->base ? class->base : link->parents[RECORDS];
  }
  for (size_t i = 0; i < sizeof value_parents / sizeof *value_parents; i++) {
    const ValueParent *parent = &value_parents[i];
    uint32_t names[40], count = 0;
    for (const char *at = parent->names; *at; at += *at == ' ') {
      at += *at == '*';
      size_t length = strcspn(at, " ");
      char name[32];
      snprintf(name, sizeof name, "%.*s", (int)length, at);
      names[count++] = frontend_name(f, name);
      at += length;
    }
    for (unsigned kind = parent->kind; kind <= parent->last; kind++) {
      if (link->parents[kind]) {
        parents_add(link->program, kind, parent_maker(f, parent),
                    parent_base(f, parent), names, count);
      }
    }
  }
}
