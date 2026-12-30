/* C for Linux: GNU's extensions, the conversions that ZX has no use for and
 * initializers as lists of values with their offsets. Part of parser.c. */
#ifndef ZIRAN_C99_LINUX_SYNTAX_H
#define ZIRAN_C99_LINUX_SYNTAX_H

static int name_is(C99 *c, const char *name) {
  return CURRENT_KIND(c) == C_TOK_NAME && !strcmp(c->at[0]->text, name);
}

/* Reads up to the bracket that closes the one just read. */
static void skip_brackets(C99 *c) {
  for (int depth = 1; depth;) {
    int k = CURRENT_KIND(c);
    if (k == C_TOK_END) {
      c99_error(c, c->line, c->file, "expected ')' before end of file");
    }
    depth += (k == '(') - (k == ')');
    consume(c);
  }
}

static char *joined_text(C99 *c, const char *what) {
  if (CURRENT_KIND(c) != C_TOK_STRING) {
    expect(c, C_TOK_STRING, what);
  }
  CExpr *text = primary_expression(c);
  return source_text(&c->frontend->arena, text->text, text->length);
}

/* One attribute, whose name was just read, for the declaration in c->attributes. */
static void linux_attribute(C99 *c, const CTok *token) {
  static const char *const ignored[] = {
      "unused",        "hot",         "format",         "format_arg",
      "nonnull",       "pure",        "const",          "malloc",
      "alloc_size",    "alloc_align", "deprecated",     "warn_unused_result",
      "nothrow",       "leaf",        "sentinel",       "access",
      "fallthrough",   "artificial",  "no_sanitize",    "returns_nonnull",
      "uninitialized", "noclone",     "assume_aligned", "no_sanitize_address",
      "optimize",      "nonstring",   "unavailable"};
  CAttributes *a = &c->attributes;
  const char *name = token->text;
  size_t length = strlen(name);
  if (length > 4 && !strncmp(name, "__", 2) && !strcmp(name + length - 2, "__")) {
    name = source_text(&c->frontend->arena, name + 2, length - 4);
  }
  if (!strcmp(name, "aligned")) {
    size_t align = 16;
    if (accept(c, '(')) {
      align = (size_t)const_int(c, constant_expression(c));
      expect(c, ')', "')'");
    }
    if (!align || (align & (align - 1))) {
      c99_error(c, token->line, token->file, "an alignment must be a power of two");
    }
    if (align > a->align) {
      a->align = align;
    }
  } else if (!strcmp(name, "packed")) {
    a->packed = 1;
  } else if (!strcmp(name, "weak")) {
    a->weak = 1;
  } else if (!strcmp(name, "may_alias")) {
    c->may_alias = 1;
  } else if (!strcmp(name, "used")) {
    a->used = 1;
  } else if (!strcmp(name, "noinline")) {
    a->never_inline = 1;
  } else if (!strcmp(name, "always_inline")) {
    a->always_inline = 1;
  } else if (!strcmp(name, "cold")) {
    a->cold = 1;
  } else if (!strcmp(name, "noreturn")) {
    a->never_returns = 1;
  } else if (!strcmp(name, "returns_twice")) {
    a->returns_twice = 1;
  } else if (!strcmp(name, "visibility")) {
    expect(c, '(', "'('");
    const char *how = joined_text(c, "a visibility");
    if (!strcmp(how, "hidden") || !strcmp(how, "internal")) {
      a->hidden = 1;
    } else if (strcmp(how, "default") && strcmp(how, "protected")) {
      c99_error(c, token->line, token->file, "unknown visibility %s", how);
    }
    expect(c, ')', "')'");
  } else if (!strcmp(name, "vector_size")) {
    expect(c, '(', "'('");
    long long bytes = const_int(c, constant_expression(c));
    expect(c, ')', "')'");
    if (bytes != 16) {
      c99_error(c, token->line, token->file, "only vectors of 16 bytes are supported");
    }
    a->vector_bytes = 16;
  } else {
    size_t k = 0;
    while (k < sizeof ignored / sizeof *ignored && strcmp(name, ignored[k])) {
      k++;
    }
    if (k == sizeof ignored / sizeof *ignored) {
      c99_error(c, token->line, token->file, "unsupported C attribute %s", token->text);
    }
    if (accept(c, '(')) {
      skip_brackets(c);
    }
  }
}

/* Attributes and __asm__("name"), wherever a declaration may have them. */
static void linux_attributes(C99 *c) {
  for (;;) {
    if (name_is(c, "__asm__")) {
      consume(c);
      expect(c, '(', "'('");
      c->attributes.link_name = joined_text(c, "a name");
      expect(c, ')', "')'");
      continue;
    }
    if (!attribute_start(c)) {
      return;
    }
    consume(c);
    expect(c, '(', "'('");
    expect(c, '(', "'('");
    while (!accept(c, ')')) {
      if (accept(c, ',')) {
        continue;
      }
      const CTok *token = c->at[0];
      if (token->kind != C_TOK_NAME && token->kind != C_KW_CONST) {
        c99_error(c, token->line, token->file, "attribute name expected");
      }
      consume(c);
      linux_attribute(c, token);
    }
    expect(c, ')', "')'");
  }
}

/* Whether the tokens from here on are attributes and then a semicolon. */
static int attribute_statement(C99 *c) {
  const CTok **at = c->at;
  while (at[0]->kind == C_TOK_NAME && !strcmp(at[0]->text, "__attribute__")) {
    at++;
    int depth = 0;
    do {
      if (at[0]->kind == C_TOK_END) {
        return 0;
      }
      depth += (at[0]->kind == '(') - (at[0]->kind == ')');
      at++;
    } while (depth);
  }
  return at != c->at && at[0]->kind == ';';
}

/* TYPE with what c->attributes says about it: its alignment and a vector's size. */
static CType *attributed_type(C99 *c, CType *type) {
  if (!c->attributes.align && !c->attributes.vector_bytes) {
    return type;
  }
  CType *made = node_memory(c, sizeof *made);
  *made = *type;
  if (c->attributes.vector_bytes) {
    CType *vector = c99_new_type(c, C_VECTOR);
    vector->base = type;
    vector->qualifiers = type->qualifiers;
    made = vector;
  }
  if (c->attributes.align) {
    made->align = c->attributes.align;
  }
  return made;
}

/* A type or expression in brackets, as typeof has it. */
static CType *type_or_expression(C99 *c) {
  expect(c, '(', "'('");
  CType *type = NULL;
  if (is_type_kind(c)) {
    CType *base = parse_type_name(c);
    const char *unused = NULL;
    declarator(c, base, &unused, &type);
  } else {
    type = expression(c)->type;
  }
  expect(c, ')', "')'");
  return type;
}

/* The specifiers that only C for Linux knows. Returns whether there was one, and sets
 * *TYPE if it names a type. */
static int linux_specifier(C99 *c, CType **type, unsigned *qualifiers) {
  if (CURRENT_KIND(c) != C_TOK_NAME) {
    return 0;
  }
  const char *name = c->at[0]->text;
  if (name[0] != '_' && name[0] != 't') {
    return 0;
  }
  if (attribute_start(c)) {
    linux_attributes(c);
    return 1;
  }
  if (!strcmp(name, "_Thread_local")) {
    c->attributes.thread_local_object = 1;
    consume(c);
    return 1;
  }
  if (!strcmp(name, "typeof")) {
    consume(c);
    *type = type_or_expression(c);
    return 1;
  }
  if (!strcmp(name, "_Atomic")) {
    consume(c);
    if (CURRENT_KIND(c) == '(') {
      *type = qualified_type(c, type_or_expression(c), C_QUAL_ATOMIC);
    } else {
      *qualifiers |= C_QUAL_ATOMIC;
    }
    return 1;
  }
  if (!strcmp(name, "_Alignas")) {
    consume(c);
    expect(c, '(', "'('");
    size_t align;
    if (is_type_kind(c)) {
      CType *base = parse_type_name(c), *of = NULL;
      const char *unused = NULL;
      declarator(c, base, &unused, &of);
      align = c99_align(of);
    } else {
      align = (size_t)const_int(c, constant_expression(c));
    }
    expect(c, ')', "')'");
    if (align > c->attributes.align) {
      c->attributes.align = align;
    }
    return 1;
  }
  return 0;
}

static int linux_type_start(const char *name) {
  return !strcmp(name, "typeof") || !strcmp(name, "_Atomic") ||
         !strcmp(name, "_Alignas") || !strcmp(name, "_Thread_local");
}

/* Joins what a further declaration of a name says to what is known about it. */
static void join_attributes(CAttributes *to, const CAttributes *from) {
  to->align = from->align > to->align ? from->align : to->align;
  to->link_name = from->link_name ? from->link_name : to->link_name;
  to->weak |= from->weak;
  to->hidden |= from->hidden;
  to->used |= from->used;
  to->thread_local_object |= from->thread_local_object;
  to->is_inline |= from->is_inline;
  to->always_inline |= from->always_inline;
  to->never_inline |= from->never_inline;
  to->cold |= from->cold;
  to->never_returns |= from->never_returns;
  to->returns_twice |= from->returns_twice;
}

/* Whether const_eval can calculate E, so that an array with E elements is an ordinary
 * one. */
static int known_number(C99 *c, CExpr *e) {
  switch (e->kind) {
  case CX_INT:
  case CX_FLOAT:
    return 1;
  case CX_CAST:
  case CX_BSWAP:
  case CX_POPCOUNT:
  case CX_CTZ:
    return known_number(c, e->a);
  case CX_UNARY:
    return e->op != '*' && e->op != '&' && e->op != C_TOK_INCREMENT &&
           e->op != C_TOK_DECREMENT && known_number(c, e->a);
  case CX_BINARY:
  case CX_LOGICAL:
    return known_number(c, e->a) && known_number(c, e->b);
  case CX_CONDITIONAL:
    return known_number(c, e->a) && known_number(c, e->b) && known_number(c, e->c);
  default:
    return 0;
  }
}

/* What exists before the first line of a file. */
static void linux_names(C99 *c) {
  static const char *const names[] = {"gp_offset", "fp_offset", "overflow_arg_area",
                                      "reg_save_area"};
  CRecord *record = node_memory(c, sizeof *record);
  *record = (CRecord){.tag = "__va_list_tag", .unit = c};
  CMember **tail = &record->members;
  for (int k = 0; k < 4; k++) {
    CMember *m = node_memory(c, sizeof *m);
    *m = (CMember){.name = names[k],
                   .type = k < 2 ? c99_int_type(C_UINT)
                                 : pointer_to(c, c99_int_type(C_VOID))};
    *tail = m;
    tail = &m->next;
  }
  c99_complete_record(c, record);
  record->fields = record->members;
  CType *type = c99_new_type(c, C_RECORD);
  type->record = record;
  declare(c, "__builtin_va_list", array_of(c, type, 1), 3);
}

/* ---------- conversions ---------- */

/* E as TYPE wants it in an assignment, a call, a return or an initializer. */
static CExpr *linux_convert(C99 *c, CExpr *e, CType *type) {
  CType *from = decay(c, e);
  if (type->kind == C_VOID) {
    return e;
  }
  if (type->kind == C_RECORD || from->kind == C_RECORD) {
    if (type->kind != C_RECORD || from->kind != C_RECORD ||
        type->record != from->record) {
      c99_error(c, e->line, e->file, "a struct or union of another type");
    }
    return e;
  }
  if (type->kind == C_VECTOR || from->kind == C_VECTOR) {
    if (type->kind != from->kind) {
      c99_error(c, e->line, e->file, "a vector has no conversion");
    }
    return e;
  }
  if (!c99_is_scalar(type) || !c99_is_scalar(from) ||
      (type->kind == C_POINTER && c99_is_arithmetic(from) && !c99_is_integer(from)) ||
      (from->kind == C_POINTER && c99_is_arithmetic(type) && !c99_is_integer(type))) {
    c99_error(c, e->line, e->file, "types that do not convert (%d to %d)", from->kind,
              type->kind);
  }
  return cast_expr(c, e, type);
}

/* What C99 asks for the arguments without a parameter type. */
static CExpr *promoted_argument(C99 *c, CExpr *e) {
  CType *type = decay(c, e);
  if (type->kind == C_FLOAT) {
    return cast_expr(c, e, c99_int_type(C_DOUBLE));
  }
  return c99_is_integer(type) ? cast_expr(c, e, c99_promote(c, type)) : e;
}

/* The arguments of CALL, whose opening bracket was read. */
static void linux_arguments(C99 *c, CExpr *call, CType *fn) {
  CExpr **tail = &call->args;
  size_t position = 0;
  if (!accept(c, ')')) {
    do {
      CExpr *argument = assignment_expression(c);
      if (position < fn->param_count) {
        argument = linux_convert(c, argument, fn->params[position]);
      } else if (fn->variadic || fn->unspecified) {
        argument = promoted_argument(c, argument);
      } else {
        c99_error(c, argument->line, argument->file, "too many arguments");
      }
      position++;
      *tail = argument;
      tail = &argument->next;
    } while (accept(c, ','));
    expect(c, ')', "')' or ','");
  }
  if (position < fn->param_count) {
    c99_error(c, call->line, call->file, "too few arguments to function");
  }
}

/* The members of E that a designator like a.b[2] names, for __builtin_offsetof. */
static CExpr *offset_of(C99 *c) {
  expect(c, '(', "'('");
  CType *base = parse_type_name(c), *type = NULL;
  const char *unused = NULL;
  if (!base) {
    c99_error(c, c->line, c->file, "type name expected");
  }
  declarator(c, base, &unused, &type);
  expect(c, ',', "','");
  size_t offset = 0;
  int first = 1;
  do {
    if (!first && accept(c, '[')) {
      if (type->kind != C_ARRAY) {
        c99_error(c, c->line, c->file, "offsetof into something that is no array");
      }
      type = type->base;
      offset += (size_t)const_int(c, constant_expression(c)) * c99_sizeof(c, type);
      expect(c, ']', "']'");
      continue;
    }
    if (!first) {
      expect(c, '.', "'.'");
    }
    first = 0;
    const char *name = c->at[0]->text;
    expect(c, C_TOK_NAME, "a member name");
    CMember *m = type->kind == C_RECORD ? type->record->fields : NULL;
    while (m && (!m->name || strcmp(m->name, name))) {
      m = m->next;
    }
    if (!m || m->bit_field) {
      c99_error(c, c->line, c->file, "no member named %s with an address", name);
    }
    offset += m->offset;
    type = m->type;
  } while (CURRENT_KIND(c) != ')');
  consume(c);
  CExpr *e = new_expr(c, CX_INT);
  e->integer = offset;
  e->type = c99_size_type(c);
  return e;
}

/* ---------- builtins ---------- */

static CExpr *builtin(C99 *c, int op, CType *type) {
  CExpr *e = new_expr(c, CX_BUILTIN);
  e->op = op;
  e->type = type;
  return e;
}

/* The arguments of a builtin after its name, each as the type in TYPES, NULL for any.
 */
static CExpr *builtin_arguments(C99 *c, CExpr *e, size_t count, CType *const *types) {
  expect(c, '(', "'('");
  CExpr **tail = &e->args;
  for (size_t k = 0; k < count; k++) {
    if (k) {
      expect(c, ',', "','");
    }
    CExpr *argument = assignment_expression(c);
    decay(c, argument);
    if (types && types[k]) {
      argument = linux_convert(c, argument, types[k]);
    }
    *tail = argument;
    tail = &argument->next;
  }
  expect(c, ')', "')'");
  return e;
}

static CExpr *float_constant(C99 *c, double value, int kind) {
  CExpr *e = new_expr(c, CX_FLOAT);
  e->number = value;
  e->type = c99_int_type(kind);
  return e;
}

static CExpr *int_constant(C99 *c, unsigned long long value, CType *type) {
  CExpr *e = new_expr(c, CX_INT);
  e->integer = value;
  e->type = type;
  return e;
}

static int constant_condition(CExpr *e);

/* _mm_NAME of Ziran's vector headers: operation, whether the result is a vector, then
 * the arguments. */
static CExpr *vector_builtin(C99 *c) {
  expect(c, '(', "'('");
  CExpr *e = builtin(c, CB_VECTOR, parse_type_name(c));
  expect(c, ',', "','");
  e->integer = (unsigned long long)const_int(c, constant_expression(c));
  expect(c, ',', "','");
  /* The constant of a shift or shuffle, 0 for the others. */
  e->number = (double)const_int(c, constant_expression(c));
  CExpr **tail = &e->args;
  while (accept(c, ',')) {
    CExpr *argument = assignment_expression(c);
    decay(c, argument);
    *tail = argument;
    tail = &argument->next;
    e->length++;
  }
  expect(c, ')', "')'");
  return e;
}

/* _Generic(value, type: result, default: result). */
static CExpr *generic_selection(C99 *c) {
  expect(c, '(', "'('");
  CExpr *given = assignment_expression(c);
  CType wanted = *decay(c, given);
  wanted.qualifiers = 0;
  CExpr *found = NULL, *other = NULL;
  while (accept(c, ',')) {
    CType *type = NULL;
    if (!accept(c, C_KW_DEFAULT)) {
      CType *base = parse_type_name(c);
      const char *unused = NULL;
      if (!base) {
        c99_error(c, c->line, c->file, "type name expected in _Generic");
      }
      declarator(c, base, &unused, &type);
    }
    expect(c, ':', "':'");
    CExpr *result = assignment_expression(c);
    if (!type) {
      other = result;
    } else if (!found && c99_compatible_type(type, &wanted, 1)) {
      found = result;
    }
  }
  expect(c, ')', "')' or ','");
  if (!found && !other) {
    c99_error(c, given->line, given->file, "_Generic has no result for this type");
  }
  return found ? found : other;
}

/* FIRST, which can be NULL, and then SECOND */
static CExpr *in_sequence(C99 *c, CExpr *first, CExpr *second) {
  if (!first) {
    return second;
  }
  CExpr *both = new_expr(c, CX_COMMA);
  both->a = first;
  both->b = second;
  both->type = second->type;
  return both;
}

/* A builtin or another word that only means something in C for Linux, or NULL. NAME was
 * read. */
static CExpr *linux_primary(C99 *c, const char *name, const CTok *location) {
  if (!strcmp(name, "_Generic")) {
    return generic_selection(c);
  }
  CType *const int_type = c99_int_type(C_INT);
  CType *const pointer = pointer_to(c, c99_int_type(C_VOID));
  if (!strcmp(name, "__FUNCTION__") || !strcmp(name, "__PRETTY_FUNCTION__")) {
    CExpr *e = new_expr(c, CX_STRING);
    e->text = c->function_name ? c->function_name : "";
    e->length = strlen(e->text);
    e->type = array_of(c, c99_int_type(C_CHAR), e->length + 1);
    return e;
  }
  if (!strcmp(name, "__atomic_thread_fence") ||
      !strcmp(name, "__atomic_signal_fence")) {
    CExpr *e = builtin(c, CB_FENCE, c99_int_type(C_VOID));
    e->integer = name[9] == 's';
    return builtin_arguments(c, e, 1, NULL);
  }
  if (strncmp(name, "__builtin_", 10)) {
    return NULL;
  }
  const char *op = name + 10;
  if (!strcmp(op, "offsetof")) {
    return offset_of(c);
  }
  if (!strcmp(op, "va_arg")) {
    expect(c, '(', "'('");
    CExpr *e = new_expr(c, CX_VA_ARG);
    e->a = assignment_expression(c);
    decay(c, e->a);
    expect(c, ',', "','");
    CType *base = parse_type_name(c);
    const char *unused = NULL;
    if (!base) {
      c99_error(c, c->line, c->file, "type name expected");
    }
    declarator(c, base, &unused, &e->type);
    expect(c, ')', "')'");
    return e;
  }
  if (!strcmp(op, "expect")) {
    /* The value is that of the first argument, as a long. */
    CType *types[] = {c99_int_type(C_LONG), NULL};
    CExpr *value = builtin_arguments(c, builtin(c, 0, NULL), 2, types)->args;
    CExpr *expected = value->next;
    value->next = NULL;
    return constant_condition(expected) ? value : in_sequence(c, expected, value);
  }
  if (!strcmp(op, "constant_p")) {
    CExpr *e = builtin_arguments(c, builtin(c, 0, NULL), 1, NULL);
    CExpr *a = e->args;
    return int_constant(c, a->kind == CX_FLOAT || constant_condition(a), int_type);
  }
  if (!strcmp(op, "choose_expr")) {
    CExpr *a = builtin_arguments(c, builtin(c, 0, NULL), 3, NULL)->args;
    CExpr *chosen = const_int(c, a) ? a->next : a->next->next;
    CExpr *copy = new_expr(c, chosen->kind);
    *copy = *chosen;
    copy->next = NULL;
    return copy;
  }
  if (!strcmp(op, "huge_val") || !strcmp(op, "inf")) {
    builtin_arguments(c, builtin(c, 0, NULL), 0, NULL);
    return float_constant(c, HUGE_VAL, C_DOUBLE);
  }
  if (!strcmp(op, "huge_valf") || !strcmp(op, "inff")) {
    builtin_arguments(c, builtin(c, 0, NULL), 0, NULL);
    return float_constant(c, HUGE_VAL, C_FLOAT);
  }
  if (!strcmp(op, "nan") || !strcmp(op, "nanf")) {
    builtin_arguments(c, builtin(c, 0, NULL), 1, NULL);
    return float_constant(c, NAN, op[3] ? C_FLOAT : C_DOUBLE);
  }
  if (!strcmp(op, "cpu_supports")) {
    builtin_arguments(c, builtin(c, 0, NULL), 1, NULL);
    return int_constant(c, 0, int_type);
  }
  if (!strcmp(op, "cpu_init")) {
    builtin_arguments(c, builtin(c, 0, NULL), 0, NULL);
    return int_constant(c, 0, int_type);
  }
  if (!strcmp(op, "ziran_vector")) {
    return vector_builtin(c);
  }

  static const struct {
    const char *name;
    unsigned char op, count, result;
    const char *types; /* p pointer, d double, u/l/L unsigned, * any */
  } simple[] = {
      {"va_start", CB_VA_START, 2, C_VOID, "**"},
      {"va_end", CB_VA_END, 1, C_VOID, "*"},
      {"va_copy", CB_VA_COPY, 2, C_VOID, "**"},
      {"unreachable", CB_UNREACHABLE, 0, C_VOID, ""},
      {"trap", CB_TRAP, 0, C_VOID, ""},
      {"ia32_pause", CB_PAUSE, 0, C_VOID, ""},
      {"switch_stack", CB_SWITCH_STACK, 2, C_VOID, "pp"},
      {"saved_registers", CB_SAVED_REGISTERS, 1, C_VOID, "p"},
      {"clz", CB_CLZ, 1, C_INT, "u"},
      {"clzl", CB_CLZ, 1, C_INT, "l"},
      {"clzll", CB_CLZ, 1, C_INT, "L"},
      {"sqrt", CB_SQRT, 1, C_DOUBLE, "d"},
      {"fabs", CB_ABS, 1, C_DOUBLE, "d"},
      {"fabsf", CB_ABS, 1, C_FLOAT, "f"},
      {"copysign", CB_COPYSIGN, 2, C_DOUBLE, "dd"},
      {"isnan", CB_IS_NAN, 1, C_INT, "*"},
      {"isinf", CB_IS_INFINITE, 1, C_INT, "*"},
      {"isfinite", CB_IS_FINITE, 1, C_INT, "*"},
      {"signbit", CB_SIGN_BIT, 1, C_INT, "*"},
  };

  for (size_t k = 0; k < sizeof simple / sizeof *simple; k++) {
    if (strcmp(op, simple[k].name)) {
      continue;
    }
    CType *types[2] = {NULL, NULL};
    for (size_t n = 0; simple[k].types[n]; n++) {
      switch (simple[k].types[n]) {
      case 'p':
        types[n] = pointer;
        break;
      case 'd':
        types[n] = c99_int_type(C_DOUBLE);
        break;
      case 'f':
        types[n] = c99_int_type(C_FLOAT);
        break;
      case 'u':
        types[n] = c99_int_type(C_UINT);
        break;
      case 'l':
        types[n] = c99_int_type(C_ULONG);
        break;
      case 'L':
        types[n] = c99_int_type(C_ULLONG);
        break;
      }
    }
    return builtin_arguments(c,
                             builtin(c, simple[k].op, c99_int_type(simple[k].result)),
                             simple[k].count, types);
  }
  if (!strcmp(op, "add_overflow") || !strcmp(op, "sub_overflow") ||
      !strcmp(op, "mul_overflow")) {
    CExpr *e = builtin(c, CB_OVERFLOW, c99_int_type(C_BOOL));
    e->integer = op[0] == 'a' ? '+' : op[0] == 's' ? '-' : '*';
    builtin_arguments(c, e, 3, NULL);
    CType *to = e->args->next->next->type;
    if (to->kind != C_POINTER || !c99_is_integer(to->base) || c99_width(to->base) < 4 ||
        !c99_is_integer(e->args->type) || !c99_is_integer(e->args->next->type) ||
        c99_promote(c, e->args->type)->is_unsigned != to->base->is_unsigned ||
        c99_promote(c, e->args->next->type)->is_unsigned != to->base->is_unsigned ||
        c99_width(e->args->type) > c99_width(to->base) ||
        c99_width(e->args->next->type) > c99_width(to->base)) {
      c99_error(
          c, location->line, location->file,
          "%s needs an int or wider for the result, and numbers of its signedness",
          name);
    }
    e->cast = to->base;
    return e;
  }
  return NULL;
}

/* ({ ... }): the opening bracket was read, and the brace comes next. */
static CExpr *statement_expression(C99 *c) {
  if (!c->function_name) {
    c99_error(c, c->line, c->file, "statements in an expression outside a function");
  }
  CExpr *e = new_expr(c, CX_STATEMENTS);
  e->body = compound_statement(c);
  expect(c, ')', "')'");
  e->type = c99_int_type(C_VOID);
  CStmt *last = e->body->list;
  while (last && last->next) {
    last = last->next;
  }
  if (last && last->kind == CS_EXPR) {
    e->type = decay(c, last->expr);
  }
  return e;
}

/* FIRST and then what finding the place of E changes, as in *next() */
static CExpr *place_found(C99 *c, CExpr *first, CExpr *e) {
  if (e->kind == CX_NAME || (e->kind == CX_MEMBER && ((CMember *)e->b)->bit_field)) {
    return first;
  }
  CExpr *address = new_expr(c, CX_UNARY);
  address->op = '&';
  address->a = e;
  address->type = pointer_to(c, e->type);
  return in_sequence(c, first, address);
}

/* The results and arguments of assembler without instructions. An argument whose
 * constraint names a result ("0" or "[name]") stands in the same place, so the result
 * has its value afterwards. Of the others only what they change matters. Returns all
 * that has to be calculated, or NULL. */
static CExpr *assembler_operands(C99 *c) {
  enum { MOST = 30 };

  struct {
    const char *name;
    CExpr *place;
    int assigned;
  } results[MOST];

  size_t count = 0;
  int assigned = 0;
  CExpr *all = NULL;
  for (int part = 0; part < 2 && accept(c, ':'); part++) {
    while (CURRENT_KIND(c) == '[' || CURRENT_KIND(c) == C_TOK_STRING) {
      const char *name = NULL;
      if (accept(c, '[')) {
        name = c->at[0]->text;
        consume(c);
        expect(c, ']', "']'");
      }
      const char *constraint = joined_text(c, "a constraint");
      expect(c, '(', "'('");
      CExpr *e = expression(c);
      expect(c, ')', "')'");
      if (!part) {
        if (count == MOST) {
          c99_error(c, e->line, e->file, "assembler has too many results");
        }
        results[count].name = name;
        results[count].assigned = 0;
        results[count++].place = e;
      } else {
        size_t which = count;
        if (*constraint == '[') {
          size_t length = strcspn(constraint + 1, "]");
          for (which = 0; which < count; which++) {
            const char *other = results[which].name;
            if (other && strlen(other) == length &&
                !memcmp(other, constraint + 1, length)) {
              break;
            }
          }
        } else if (*constraint >= '0' && *constraint <= '9') {
          which = (size_t)strtoul(constraint, NULL, 10);
        }
        if (which < count) {
          results[which].assigned = 1;
          if (assigned++) {
            c99_error(c, e->line, e->file,
                      "assembler with several arguments in places of results is not "
                      "supported");
          }
          all = in_sequence(c, all, assign(c, results[which].place, e));
        } else if (*constraint == 'm') {
          all = place_found(c, all, e);
        } else {
          decay(c, e);
          all = in_sequence(c, all, e);
        }
      }
      if (!accept(c, ',')) {
        break;
      }
    }
  }
  for (size_t k = 0; k < count; k++) {
    if (!results[k].assigned) {
      all = place_found(c, all, results[k].place);
    }
  }
  return all;
}

/* An assembler statement. Only one without instructions has a meaning here. */
static CStmt *assembler_statement(C99 *c) {
  const CTok *start = c->at[0];
  consume(c);
  while (CURRENT_KIND(c) == C_KW_VOLATILE || CURRENT_KIND(c) == C_KW_INLINE) {
    consume(c);
  }
  expect(c, '(', "'('");
  const char *text = joined_text(c, "assembler text");
  if (*text) {
    c99_error(c, start->line, start->file, "assembler is not supported");
  }
  CExpr *operands = assembler_operands(c);
  skip_brackets(c);
  expect(c, ';', "';'");
  CStmt *s = new_stmt(c, CS_EXPR);
  CExpr *fence = builtin(c, CB_FENCE, c99_int_type(C_VOID));
  fence->integer = 1;
  s->expr = in_sequence(c, operands, fence);
  return s;
}

/* ---------- initializers ---------- */

/* Adds one value of an initializer: `integer` is its offset in the whole object, `cast`
 * the type there, `b` the member of a bit-field and `c` the value. */
static void add_value(C99 *c, CExpr *list, size_t offset, CType *type, CMember *member,
                      CExpr *value) {
  CExpr *item = new_expr(c, CX_DESIGNATED);
  item->integer = offset;
  item->cast = type;
  item->b = (CExpr *)(member && member->bit_field ? member : NULL);
  item->c = value;
  if (list->a) {
    list->a->next = item;
  } else {
    list->args = item;
  }
  list->a = item; /* the last one */
}

static void fill_list(C99 *c, CExpr *list, CType *type, size_t offset, int braced,
                      CExpr *pending);

static int is_character_array(CType *type) {
  return type->kind == C_ARRAY &&
         (type->base->kind == C_CHAR || type->base->kind == C_SCHAR ||
          type->base->kind == C_UCHAR || type->base->kind == C_INT);
}

/* The initializer of one object at OFFSET. PENDING is its first value if that was read
 * already. */
static void fill_value(C99 *c, CExpr *list, CType *type, size_t offset, CMember *member,
                       CExpr *pending) {
  if (!pending && CURRENT_KIND(c) == '{') {
    if (type->kind == C_RECORD || type->kind == C_ARRAY) {
      if (is_character_array(type) && c->at[1]->kind == C_TOK_STRING) {
        const CTok **start = c->at;
        consume(c);
        CExpr *text = c99_string_initializer(type, primary_expression(c));
        (void)accept(c, ',');
        if (text && accept(c, '}')) {
          if (!type->count) {
            type->count = text->type->count;
          }
          add_value(c, list, offset, type, NULL, text);
          return;
        }
        c->at = start;
      }
      consume(c);
      if (accept(c, '}')) {
        return;
      }
      fill_list(c, list, type, offset, 1, NULL);
      return;
    }
    consume(c);
    if (accept(c, '}')) {
      return;
    }
    fill_value(c, list, type, offset, member, NULL);
    (void)accept(c, ',');
    expect(c, '}', "'}'");
    return;
  }
  CExpr *e = pending ? pending : assignment_expression(c);
  if (type->kind == C_ARRAY) {
    CExpr *text = c99_string_initializer(type, e);
    if (text) {
      if (!type->count && !type->unspecified) {
        type->count = text->type->count;
      }
      add_value(c, list, offset, type, NULL, text);
      return;
    }
    fill_list(c, list, type, offset, 0, e);
    return;
  }
  if (type->kind == C_RECORD &&
      (e->type->kind != C_RECORD || e->type->record != type->record)) {
    fill_list(c, list, type, offset, 0, e);
    return;
  }
  add_value(c, list, offset, type, member, linux_convert(c, e, type));
}

static CMember *named_member(CMember *m) {
  while (m && !m->name && m->bit_field) {
    m = m->next;
  }
  return m;
}

/* The values for the parts of an array, struct or union. With `braced`, up to the
 * closing brace. Otherwise as many as fit, and the comma behind them stays. */
static void fill_list(C99 *c, CExpr *list, CType *type, size_t offset, int braced,
                      CExpr *pending) {
  if (type->kind == C_RECORD && !type->record->complete) {
    c99_error(c, c->line, c->file, "initializer for an incomplete type");
  }
  size_t element = type->kind == C_ARRAY ? c99_sizeof(c, type->base) : 0;
  size_t position = 0, most = 0;
  CMember *cursor = type->kind == C_RECORD ? named_member(type->record->members) : NULL;
  for (;;) {
    size_t at, repeat = 1;
    CType *child;
    CMember *member = NULL;
    int designated = 0;
    if (!pending && type->kind == C_RECORD && accept(c, '.')) {
      const char *name = c->at[0]->text;
      expect(c, C_TOK_NAME, "a member name");
      member = type->record->fields;
      while (member && (!member->name || strcmp(member->name, name))) {
        member = member->next;
      }
      if (!member) {
        c99_error(c, c->line, c->file, "no member named %s", name);
      }
      /* The next value without a name goes behind the member that holds this one. */
      cursor = type->record->members;
      while (cursor != member && cursor->name != member->name) {
        CMember *inner = !cursor->name && cursor->type->kind == C_RECORD
                             ? cursor->type->record->fields
                             : NULL;
        while (inner && (!inner->name || strcmp(inner->name, name))) {
          inner = inner->next;
        }
        if (inner) {
          break;
        }
        cursor = cursor->next;
      }
      designated = 1;
    } else if (!pending && type->kind == C_ARRAY && accept(c, '[')) {
      long long first = const_int(c, constant_expression(c)), last = first;
      if (accept(c, C_TOK_ELLIPSIS)) {
        last = const_int(c, constant_expression(c));
      }
      expect(c, ']', "']'");
      if (first < 0 || last < first || (type->count && (size_t)last >= type->count)) {
        c99_error(c, c->line, c->file, "a designator outside the array");
      }
      position = (size_t)first;
      repeat = (size_t)(last - first) + 1;
      designated = 1;
    }
    if (type->kind == C_ARRAY) {
      if (type->count ? position >= type->count : type->unspecified) {
        c99_error(c, c->line, c->file, "too many initializers");
      }
      child = type->base;
      at = offset + position * element;
      position += repeat;
      most = position > most ? position : most;
    } else {
      if (!cursor) {
        c99_error(c, c->line, c->file, "too many initializers");
      }
      if (!member) {
        member = cursor;
      }
      child = member->type;
      at = offset + member->offset;
      cursor = type->record->is_union ? NULL : named_member(cursor->next);
    }
    if (designated && (CURRENT_KIND(c) == '.' || CURRENT_KIND(c) == '[')) {
      fill_list(c, list, child, at, 0, NULL);
    } else {
      if (designated) {
        (void)accept(c, '=');
      }
      const CTok **start = c->at;
      fill_value(c, list, child, at, member, pending);
      for (size_t k = 1; k < repeat; k++) {
        const CTok **end = c->at;
        c->at = start;
        fill_value(c, list, child, at + k * element, member, NULL);
        c->at = end;
      }
    }
    pending = NULL;
    if (braced) {
      if (!accept(c, ',')) {
        expect(c, '}', "'}' or ','");
        break;
      }
      if (accept(c, '}')) {
        break;
      }
    } else {
      int next = c->at[0]->kind == ',' ? c->at[1]->kind : '}';
      if (next == '}' || next == '.' || next == '[' ||
          (type->kind == C_ARRAY ? position >= type->count : !cursor)) {
        break;
      }
      consume(c);
    }
  }
  if (type->kind == C_ARRAY && !type->count && braced) {
    type->count = most;
  }
}

/* A scalar's initializer is its value. That of an array, struct or union is a list, or
 * an expression of the same struct. */
static CExpr *linux_initializer(C99 *c, CType *type) {
  CExpr *list = new_expr(c, CX_INITIALIZER);
  list->type = type;
  if (type->kind != C_ARRAY && type->kind != C_RECORD) {
    fill_value(c, list, type, 0, NULL, NULL);
    return list->args ? list->args->c : int_constant(c, 0, c99_int_type(C_INT));
  }
  fill_value(c, list, type, 0, NULL, NULL);
  if (type->kind == C_RECORD && list->args && !list->args->next &&
      !list->args->integer && list->args->cast == type) {
    return list->args->c;
  }
  return list;
}

#endif
