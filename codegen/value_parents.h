/* The parents that ziran/javascript/parents makes for the kinds of values below the
 * classes. An image names the kinds that its live code can ask for. */

enum {
  EVERY, /* As a new realm does. */
  VALUE_KINDS = 128,
  RECORDS = 1,
  MAP_ITERATOR = 22,
  SET_ITERATOR = 23,
  MAP_PARENT = 32,
  SET_PARENT = 33,
  GENERATOR_FUNCTIONS = 5,
  ASYNC_GENERATOR_FUNCTIONS = 6,
  GENERATORS = 10 /* What they make has a kind this much higher. */
};

/* Which code can have a value of the kind. */
enum {
  ANY_CODE,
  LATER,
  NAMED,
  BYTES,
  BIG,
  SYMBOLS,
  SHARED,
  ITEMS,
  ERRORS,
  SYNTAX,
  LINKS
};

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
    {"generatorParent", "constructor *next *return *throw", "toStringTag", 15, 15, 13,
     SHARED, 0},
    {"asyncGeneratorParent", "constructor *next *return *throw", "toStringTag", 16, 16,
     14, SHARED, 0},
    {"viewParent", "constructor buffer byteLength byteOffset length",
     "iterator toStringTag", 17, 17, 1, BYTES, 0},
    {"itemsParent", "next", "iterator toStringTag", 20, 23, 13, ITEMS, 0},
    {"mapParent", "constructor", "iterator toStringTag", 32, 32, 1, NAMED,
     ZX_BUILTIN_MAP},
    {"setParent", "constructor keys", "iterator toStringTag", 33, 33, 1, NAMED,
     ZX_BUILTIN_SET},
    {"weakMapParent", "constructor", "toStringTag", 34, 34, 1, NAMED,
     ZX_BUILTIN_WEAK_MAP},
    {"weakSetParent", "constructor", "toStringTag", 35, 35, 1, NAMED,
     ZX_BUILTIN_WEAK_SET},
    {"weakRefParent", "constructor", "toStringTag", 36, 36, 1, NAMED,
     ZX_BUILTIN_WEAK_REF},
    {"registryParent", "constructor", "toStringTag", 37, 37, 1, NAMED,
     ZX_BUILTIN_FINALIZATION_REGISTRY},
    {"numericParent",
     "constructor byteLength maxByteLength resizable detached slice resize transfer "
     "transferToFixedLength transferToImmutable immutable",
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
    {"errorParent", "constructor name message toString stack captureStackTrace isError",
     "", 64, 64, 1, ERRORS, ZX_BUILTIN_ERROR},
    {"evalErrorParent", "constructor name message", "", 65, 65, 64, NAMED,
     ZX_BUILTIN_EVAL_ERROR},
    {"rangeErrorParent", "constructor name message", "", 66, 66, 64, ERRORS,
     ZX_BUILTIN_RANGE_ERROR},
    {"referenceErrorParent", "constructor name message", "", 67, 67, 64, NAMED,
     ZX_BUILTIN_REFERENCE_ERROR},
    {"syntaxErrorParent", "constructor name message", "", 68, 68, 64, SYNTAX,
     ZX_BUILTIN_SYNTAX_ERROR},
    {"typeErrorParent", "constructor name message", "", 69, 69, 64, ERRORS,
     ZX_BUILTIN_TYPE_ERROR},
    {"uriErrorParent", "constructor name message", "", 70, 70, 64, LINKS,
     ZX_BUILTIN_URI_ERROR},
    {"aggregateErrorParent", "constructor name message", "", 71, 71, 64, NAMED,
     ZX_BUILTIN_AGGREGATE_ERROR},
    {"suppressedErrorParent", "constructor name message", "", 72, 72, 64, NAMED,
     ZX_BUILTIN_SUPPRESSED_ERROR}};

/* Functions of the maker that add what only some programs can ask for: a call of one
 * stays when live code names a key that it adds. No code asks for the exports, as the
 * engine calls the makers by their number. */
static const struct {
  const char *function, *names;
  int kind, prototype; /* Kept where code asks for that part, if a kind is given. */
  const char *adds;    /* Names that the parent then has. */
} value_parts[] = {
    {"add_parent_access", "__proto__", 0, 0, ""},
    {"add_iterator_tag", "toStringTag", 0, 0, ""},
    {"add_items_tag", "toStringTag", 0, 0, ""},
    /* What takes the text of any record takes that of an error too. */
    {"add_error_text", "toString", 64, PROTOTYPE_OBJECT, ""},
    {"add_error_stack", "stack", 0, 0, ""},
    {"add_error_capture", "captureStackTrace", 0, 0, ""},
    {"add_error_test", "isError", 0, 0, ""},
    {"zx_module_init", "", 0, 0, ""},
    {"add_record_methods", "", 1, PROTOTYPE_OBJECT,
     "hasOwnProperty isPrototypeOf propertyIsEnumerable toLocaleString toString "
     "valueOf"},
    {"add_function_methods", "", 3, PROTOTYPE_FUNCTION, "call apply bind toString"},
    {"add_truth_methods", "", 7, PROTOTYPE_WRAPPER, "toString valueOf"},
    {"add_big_methods", "", 10, PROTOTYPE_WRAPPER, "toString valueOf"},
    {"add_symbol_methods", "", 11, PROTOTYPE_WRAPPER, "description toString valueOf"},
    {"add_big_function", "constructor", 10, PROTOTYPE_BIG, ""},
    {"add_symbol_function", "constructor", 11, PROTOTYPE_SYMBOL, ""},
    {"add_symbol_statics", "", 11, PROTOTYPE_SYMBOL, ""},
    {"add_big_statics", "", 10, PROTOTYPE_BIG, ""}};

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

/* How live code has a text: as a value, as the name of a called method, as a value in
 * the language's own code, or as a key to read by: of any value, in C code of the SDK,
 * or of a record that declares it and no function there. Keys made at run time are
 * noted while the code is checked. */
enum {
  AS_VALUE = 1,
  AS_METHOD = 2,
  IN_LIBRARY = 4,
  AS_KEY = 8,
  AS_FIELD = 16,
  AS_OWN = 32
};

/* What live code does that can lead to a parent. */
typedef struct {
  unsigned char *names; /* By text, in the ways below. */
  unsigned char asked[VALUE_KINDS];
  unsigned char builtins[UINT16_MAX + 1];
  uint32_t name_count;
  int reflects, searches, waits, bytes, catches, document, script;
  unsigned prototypes; /* The parts asked for. */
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
    use->reflects = use->asked[EVERY] = 1;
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

static int compare_own_reads(const void *left, const void *right) {
  const struct OwnRead *a = left, *b = right;
  return a->function != b->function ? (a->function < b->function ? -1 : 1)
                                    : (a->result > b->result) - (a->result < b->result);
}

static int is_own_read(const Frontend *f, uint32_t function, const ZxInstruction *op) {
  struct OwnRead read = {function, op->args[0]};
  return f->own_read_count && bsearch(&read, f->own_reads, f->own_read_count,
                                      sizeof read, compare_own_reads);
}

static void note_key(ParentUse *use, const ZxInstruction *key, int way) {
  if (key && key->op == ZX_OP_STRING) {
    use->names[key->args[1]] |= way;
  }
}

static void note_image_part(Frontend *f, ParentUse *use, uint32_t name) {
  static const char *const names[] = {[PROTOTYPE_OBJECT] = "Object",
                                      [PROTOTYPE_FUNCTION] = "Function",
                                      [PROTOTYPE_WRAPPER] = "Boolean",
                                      [PROTOTYPE_SYMBOL] = "Symbol",
                                      [PROTOTYPE_BIG] = "BigInt"};
  for (int i = 0; i < PROTOTYPE_COUNT; i++) {
    use->prototypes |= (unsigned)(name == frontend_name(f, names[i])) << i;
  }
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
  int way = link->modules[fn->module].library ? AS_FIELD : AS_KEY;
  use->waits |= fn->result == ZX_RESULT_ASYNC;
  for (uint32_t pc = 0; pc < fn->length; pc++) {
    const ZxInstruction *op = &fn->code[pc];
    if (omitted && omitted[pc]) {
      continue;
    }
    switch (op->op) {
    case ZX_OP_STRING:
      use->names[op->args[1]] |= adapter ? IN_LIBRARY : AS_VALUE;
      break;
    case ZX_OP_METHOD:
    case ZX_OP_METHOD_SPREAD:
      use->names[op->args[2]] |= AS_METHOD;
      break;
    case ZX_OP_BUILTIN:
      use->builtins[op->args[1] & UINT16_MAX] = 1;
      if (one_builtin(op->args[1], reflecting,
                      sizeof reflecting / sizeof *reflecting)) {
        use->reflects = 1;
        use->searches |= !adapter && !link->modules[fn->module].library;
      }
      break;
    case ZX_OP_NATIVE:
      if (zx_page_question(p, op, fn->length - pc)) {
        break;
      }
      use->document |= zx_html_binding(p->strings[op->args[1]].heap);
      /* fall through */
    case ZX_OP_SERVICE:
    case ZX_OP_VALUE_SERVICE:
      use->bytes = use->waits = 1;
      break;
    case ZX_OP_TRY:
      use->catches = 1;
      break;
    case ZX_OP_GET:
      note_key(use, op->args[2] < registers ? def[op->args[2]] : NULL,
               is_own_read(link->frontend, function, op) ? AS_OWN : way);
      break;
    case ZX_OP_CALL: {
      const ZxInstruction *callee = op->args[1] < registers ? def[op->args[1]] : NULL;
      if (callee && callee->op == ZX_OP_BUILTIN &&
          callee->args[1] == ZX_BUILTIN_PROTOTYPE && op->count > 2) {
        const ZxInstruction *what = op->args[2] < registers ? def[op->args[2]] : NULL;
        note_asked(p, use, what);
        /* So a library's image says what it needs. */
        if (what && what->op == ZX_OP_STRING && link->modules[fn->module].image) {
          note_image_part(link->frontend, use, what->args[1]);
        }
      }
      /* A function that gets PROTOTYPE itself can ask for any kind. */
      for (uint32_t i = 2; i < op->count; i++) {
        const ZxInstruction *value = op->args[i] < registers ? def[op->args[i]] : NULL;
        note_key(use, value, way);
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
  int ways = kind < 17 ? AS_KEY : AS_KEY | AS_FIELD | AS_OWN;
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    if (kinds[source_methods[i].core / SOURCE_METHOD_KIND] == kind &&
        names_one(link->frontend, use, source_methods[i].name, ways)) {
      return 1;
    }
  }
  for (size_t i = 0; kind >= 32 && kind < 38 && i < SOURCE_TABLE_METHODS; i++) {
    if (names_one(link->frontend, use, source_table_methods[i].name, ways)) {
      return 1;
    }
  }
  return 0;
}

static int can_occur(Frontend *f, const ParentUse *use, const ValueParent *parent) {
  /* A script of a page takes constructors from the window by their names. */
  for (unsigned kind = parent->kind; use->script && kind <= parent->last; kind++) {
    const char *name = kind < sizeof value_parent_names / sizeof *value_parent_names
                           ? value_parent_names[kind]
                           : NULL;
    if (name && names_one(f, use, name, AS_VALUE | AS_METHOD | AS_KEY | AS_FIELD)) {
      return 1;
    }
  }
  switch (parent->source) {
  case LATER:
    return use->waits || use->builtins[ZX_BUILTIN_ASYNC_RUN];
  case NAMED:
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
  case ITEMS:
    return use->builtins[ZX_BUILTIN_WELL_KNOWN_SYMBOL] ||
           use->builtins[ZX_BUILTIN_ITERATOR_OPEN] ||
           names_one(f, use, "values keys entries matchAll iterator",
                     AS_VALUE | AS_METHOD | IN_LIBRARY);
  case SYNTAX:
    return use->builtins[ZX_BUILTIN_SYNTAX_ERROR] || use->builtins[ZX_BUILTIN_BIGINT] ||
           use->bytes || use->builtins[ZX_BUILTIN_NUMERIC_ARRAY];
  case LINKS:
    return use->builtins[ZX_BUILTIN_URI_ERROR] ||
           use->builtins[ZX_BUILTIN_ENCODE_URI] ||
           use->builtins[ZX_BUILTIN_ENCODE_COMPONENT] ||
           use->builtins[ZX_BUILTIN_DECODE_URI] ||
           use->builtins[ZX_BUILTIN_DECODE_COMPONENT];
  case ERRORS: {
    /* Code sees an error that it makes or catches. */
    int seen = use->waits || use->catches || use->builtins[ZX_BUILTIN_PROTECT] ||
               use->builtins[ZX_BUILTIN_HANDLE_CALL] ||
               use->builtins[ZX_BUILTIN_FIBER_RESUME];
    for (int id = ZX_BUILTIN_ERROR; id <= ZX_BUILTIN_SUPPRESSED_ERROR; id++) {
      seen |= use->builtins[id];
    }
    return seen;
  }
  default:
    return 1;
  }
}

/* Whether a page's code names what can bring scripts into its document. */
static int runs_scripts(Frontend *f, const ParentUse *use) {
  return names_one(f, use,
                   "script SCRIPT iframe IFRAME srcdoc innerHTML outerHTML "
                   "insertAdjacentHTML setHTMLUnsafe createContextualFragment write "
                   "writeln eval Function",
                   AS_VALUE | AS_METHOD | AS_KEY | AS_FIELD | AS_OWN);
}

/* Whether code asks for methods that the parent of KIND has. */
static int asked_part(const ParentUse *use, unsigned kind, int occurs) {
  for (size_t i = 0; occurs && i < sizeof value_parts / sizeof *value_parts; i++) {
    if (value_parts[i].kind == (int)kind &&
        use->prototypes >> value_parts[i].prototype & 1) {
      return 1;
    }
  }
  return 0;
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

/* Without code of the language only an image that has the parent of records for another
 * reason goes on at it. */
static unsigned parent_base(const Link *link, const ValueParent *parent) {
  int without = link->frontend->only_asked_parents && !link->parents[RECORDS];
  return without && parent->base == RECORDS ? 0 : parent->base;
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
    if (parent_base(link, parent)) {
      ask_parent(link, parent->base);
    }
    /* The functions that make generators and the generators' parent name each other. */
    if (kind == GENERATOR_FUNCTIONS || kind == ASYNC_GENERATOR_FUNCTIONS) {
      ask_parent(link, kind + GENERATORS);
    }
  }
}

/* Leaves out the calls of the maker's parts at first. */
/* Whether PATH is a script of a document. */
static int page_script(const char *path) {
  size_t n = strlen(path);
  return (n > 7 && !strcmp(path + n - 7, ".web.js")) ||
         (n > 8 && !strcmp(path + n - 8, ".web.mjs"));
}

/* Whether FN, whose module still has its first number, adds one of those parts. */
static int parent_part(Frontend *f, const ZxFunction *fn) {
  if (!f->value_parents || fn->module != (uint32_t)f->value_parents->index) {
    return 0;
  }
  for (size_t part = 0; part < sizeof value_parts / sizeof *value_parts; part++) {
    if (value_parts[part].kind &&
        fn->name == frontend_name(f, value_parts[part].function)) {
      return 1;
    }
  }
  return 0;
}

static void omit_parts(Link *link) {
  Frontend *f = link->frontend;
  ZxProgram *p = link->program;
  if (!f->value_parents) {
    return;
  }
  link->part_calls = source_alloc(&f->arena, p->function_count * sizeof(void *));
  for (uint32_t i = 0; i < p->function_count; i++) {
    ZxFunction *fn = &p->functions[i];
    if (fn->module != (uint32_t)f->value_parents->index) {
      continue;
    }
    for (size_t part = 0; part < sizeof value_parts / sizeof *value_parts; part++) {
      int index = c99_function_index(f->value_parents->c99, value_parts[part].function);
      for (uint32_t pc = 0; index >= 0 && pc < fn->length; pc++) {
        const ZxInstruction *op = &fn->code[pc];
        if (op->op != ZX_OP_DIRECT || op->args[1] != (uint32_t)index) {
          continue;
        }
        if (!link->part_calls[i]) {
          link->part_calls[i] = source_alloc(&f->arena, fn->length);
        }
        if (!link->omitted[i]) {
          link->omitted[i] = source_alloc(&f->arena, fn->length);
        }
        link->part_calls[i][pc] = part + 1;
        link->omitted[i][pc] = 2;
      }
    }
  }
}

static void restore_part(Link *link, size_t part) {
  link->parts |= 1u << part;
  ZxProgram *p = link->program;
  for (uint32_t i = 0; i < p->function_count; i++) {
    for (uint32_t pc = 0; link->part_calls[i] && pc < p->functions[i].length; pc++) {
      if (link->part_calls[i][pc] == part + 1 && link->omitted[i][pc]) {
        link->omitted[i][pc] = 0;
        if (link->live[i]) {
          trace_op(link, p->functions[i].module, p->functions[i].code[pc]);
        }
      }
    }
  }
}

static void demand_parents(Link *link) {
  Frontend *f = link->frontend;
  const ZxProgram *p = link->program;
  if ((!f->value_parents && !f->parents_path) || link->needs_parents) {
    return;
  }
  ParentUse *use = calloc(1, sizeof *use);
  unsigned char *names = calloc(p->string_count + 1, 1);
  if (!use || !names) {
    zx_error("out of memory");
  }
  use->names = names;
  use->name_count = p->string_count;
  for (SourcePrototypeDemand *demand = f->prototype_demands; demand;
       demand = demand->next) {
    if (demand->function == UINT32_MAX || link->live[demand->function]) {
      use->prototypes |= 1u << demand->prototype;
    }
  }
  if (f->own_read_count) {
    qsort(f->own_reads, f->own_read_count, sizeof *f->own_reads, compare_own_reads);
  }
  for (uint32_t i = 0; i < p->function_count; i++) {
    /* The makers' own needs are the bases of their kinds. */
    if (link->live[i] && (!f->value_parents || p->functions[i].module !=
                                                   (uint32_t)f->value_parents->index)) {
      note_parent_use(link, i, use);
    }
  }
  /* C99 libraries can return maps and sets to any frontend. Their accessors
   * and iterator next methods live on the parents even without a script. */
  if (f->only_asked_parents) {
    if (use->builtins[ZX_BUILTIN_MAP]) {
      use->asked[MAP_PARENT] = use->asked[MAP_ITERATOR] = 1;
    }
    if (use->builtins[ZX_BUILTIN_SET]) {
      use->asked[SET_PARENT] = use->asked[SET_ITERATOR] = 1;
    }
  }
  int all = use->builtins[ZX_BUILTIN_CREATE_REALM] ||
            (use->asked[EVERY] && !f->only_asked_parents);
  /* The page or an earlier script can have made a parent. Then a script finds only the
   * parts that it has, so what such a page or a script makes is whole. */
  int script = page_script(f->entry->path);
  int whole_kinds = script || (use->document && runs_scripts(f, use));
  use->script = script;
  /* A page's own scripts come later. */
  if (all || script || f->website ||
      (!f->only_asked_parents &&
       f->dynamic_methods == (1u << SOURCE_METHOD_KINDS) - 1)) {
    use->prototypes = UINT32_MAX;
  }
  int tests = names_one(f, use, "prototype hasInstance @@hasInstance", AS_VALUE);
  int library_tests =
      f->only_asked_parents && names_one(f, use, "prototype", AS_VALUE | IN_LIBRARY);
  /* Bases come before what goes on at them. A search reaches a base only from a kind
   * that the image names. */
  unsigned char wanted[VALUE_KINDS] = {0};
  for (size_t i = 0; i < sizeof value_parents / sizeof *value_parents; i++) {
    const ValueParent *parent = &value_parents[i];
    for (unsigned kind = parent->kind; kind <= parent->last; kind++) {
      wanted[kind] =
          all || use->asked[kind] ||
          (library_tests && parent->builtin && use->builtins[parent->builtin]) ||
          asked_part(use, kind, can_occur(f, use, parent)) ||
          ((!f->only_asked_parents || parent->source == BYTES) &&
           can_occur(f, use, parent) &&
           (wanted[parent->base] || use->reflects || computed(f, kind) ||
            (tests && (!parent->builtin || use->builtins[parent->builtin])) ||
            names_one(f, use, parent->names,
                      parent->source == ITEMS ? AS_METHOD | AS_KEY | AS_FIELD
                                              : AS_VALUE | AS_METHOD) ||
            names_one(f, use, parent->symbols, AS_VALUE | IN_LIBRARY) ||
            names_method(link, use, kind)));
      if (wanted[kind]) {
        link->needs_parents |= f->parents_path != NULL;
        ask_parent(link, kind);
      }
    }
  }
  if (!f->value_parents) {
    free(names);
    free(use);
    return;
  }
  for (const SourceModule *m = f->modules; m; m = m->next) {
    use->searches |= m->javascript_reflect != NULL;
  }
  int whole = all || whole_kinds ||
              (!f->only_asked_parents &&
               (tests || use->reflects ||
                f->dynamic_methods == (1u << SOURCE_METHOD_KINDS) - 1));
  for (size_t i = 0; i < sizeof value_parts / sizeof *value_parts; i++) {
    /* The language's own code asks for texts too. It names constructors when it makes
     * others, and no library searches for these two. */
    int constructor = !strcmp(value_parts[i].names, "constructor");
    int ways = AS_VALUE | AS_METHOD | (constructor ? AS_KEY : IN_LIBRARY);
    if ((whole && *value_parts[i].names &&
         (!constructor || all || whole_kinds || tests || use->searches)) ||
        (value_parts[i].kind &&
         (use->prototypes >> value_parts[i].prototype & 1 ||
          (whole_kinds && link->parents[value_parts[i].kind]))) ||
        names_one(f, use, value_parts[i].names, ways)) {
      restore_part(link, i);
    }
  }
  free(names);
  free(use);
}

static uint32_t add_names(Frontend *f, const char *list, uint32_t *names,
                          uint32_t count) {
  for (const char *at = list; *at; at += *at == ' ') {
    at += *at == '*';
    size_t length = strcspn(at, " ");
    char name[32];
    snprintf(name, sizeof name, "%.*s", (int)length, at);
    names[count++] = frontend_name(f, name);
    at += length;
  }
  return count;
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
    uint32_t names[40], count = add_names(f, parent->names, names, 0);
    for (size_t part = 0; part < sizeof value_parts / sizeof *value_parts; part++) {
      if (value_parts[part].kind == parent->kind && link->parts >> part & 1) {
        count = add_names(f, value_parts[part].adds, names, count);
      }
    }
    for (unsigned kind = parent->kind; kind <= parent->last; kind++) {
      if (link->parents[kind]) {
        parents_add(link->program, kind, parent_maker(f, parent),
                    parent_base(link, parent), names, count);
      }
    }
  }
}
