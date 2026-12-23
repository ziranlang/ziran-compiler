#ifndef ZIRAN_C99_ONLY_READS_H
#define ZIRAN_C99_ONLY_READS_H

/* Whether calling a C function leaves every object of the program and every variable
 * outside C as it was: it calls only functions of its unit for which that holds, and
 * those of the runtime that read or make a value, or fill one that it has just made.
 * The checker keeps what a program has found out about its values across such a call.
 */
static const char *const reading_functions[] = {
    "array",       "as_number",   "bind",        "boolean",     "bytes_from",
    "char",        "char_code",   "concat",      "decode_utf8", "digits",
    "element",     "ends_with",   "equal",       "error",       "find",
    "find_last",   "get",         "host_locale", "index",       "is_array",
    "is_bytes",    "is_closure",  "is_number",   "is_string",   "json_parse_safe",
    "keys",        "length",      "less_equal",  "list",        "literal_string",
    "local_time",  "now",         "null",        "number",      "object",
    "own_keys",    "random_id",   "range",       "range_error", "record",
    "same",        "starts_with", "text_hash",   "throw",       "to_string",
    "truth",       "type_error",  "typeof",      "undefined",   "units",
    "units_after", "units_from",  "value_type"};

static int function_only_reads(C99 *c, CFn *fn, const CFn *caller);

static int expr_only_reads(C99 *c, const CExpr *e, const CFn *in);

/* Whether E is a variable that begins with a new array or object. */
static int holds_new_object(const CExpr *e) {
  CVar *var = e && e->kind == CX_NAME ? (CVar *)e->cast : NULL;
  const CExpr *init = var && !var->is_global && !var->storage ? var->init : NULL;
  if (!init || init->kind != CX_CALL || init->a->kind != CX_NAME) {
    return 0;
  }
  const char *name = ((CVar *)init->a->cast)->name;
  return !strcmp(name, "__zxv_array") || !strcmp(name, "__zxv_object");
}

static int call_only_reads(C99 *c, const CExpr *e, const CFn *in) {
  CVar *var = e->a->kind == CX_NAME ? (CVar *)e->a->cast : NULL;
  if (!var || var->type->kind != C_FUNCTION) {
    return 0;
  }
  if (!strncmp(var->name, "__zxv_", 6)) {
    for (size_t i = 0; i < sizeof reading_functions / sizeof *reading_functions; i++) {
      if (!strcmp(var->name + 6, reading_functions[i])) {
        return 1;
      }
    }
    return (!strcmp(var->name, "__zxv_set") || !strcmp(var->name, "__zxv_append")) &&
           holds_new_object(e->args);
  }
  CFn *fn = named_function(c, var);
  if (fn && fn->defined) {
    return function_only_reads(c, fn, in);
  }
  /* The compiler itself does arithmetic and moves memory. */
  int special = builtin_special(var->name);
  return (special >= SPECIAL_FABS && special <= SPECIAL_FREE) ||
         (special == SPECIAL_NONE && math_builtin(var->name) >= 0);
}

static int stmt_only_reads(C99 *c, const CStmt *s, const CFn *in) {
  if (!s) {
    return 1;
  }
  for (const CStmt *n = s->kind != CS_FOR ? s->list : NULL; n; n = n->next) {
    /* A declaration lists its variables. */
    if (s->kind == CS_DECL ? n->expr && !expr_only_reads(c, ((CVar *)n->expr)->init, in)
                           : !stmt_only_reads(c, n, in)) {
      return 0;
    }
  }
  return (s->kind == CS_DECL || expr_only_reads(c, s->expr, in)) &&
         (s->kind != CS_FOR || stmt_only_reads(c, s->list, in)) &&
         stmt_only_reads(c, s->body, in) && stmt_only_reads(c, s->else_body, in);
}

static int expr_only_reads(C99 *c, const CExpr *e, const CFn *in) {
  if (!e) {
    return 1;
  }
  switch (e->kind) {
  case CX_NAME:
  case CX_STRING:
  case CX_INT:
  case CX_FLOAT:
  case CX_SIZEOF_TYPE:
  case CX_ALIGNOF_TYPE:
    return 1;
  case CX_COMPOUND:
    return expr_only_reads(c, e->b, in);
  case CX_DESIGNATED:
    return expr_only_reads(c, e->c, in);
  case CX_MEMBER:
    return expr_only_reads(c, e->a, in);
  default:
    break;
  }
  /* Such a variable has to keep its object. */
  if ((e->kind == CX_CALL && !call_only_reads(c, e, in)) ||
      ((e->kind == CX_ASSIGN || (e->kind == CX_UNARY && e->op == '&')) &&
       holds_new_object(e->a))) {
    return 0;
  }
  for (const CExpr *arg = e->args; arg; arg = arg->next) {
    if (!expr_only_reads(c, arg, in)) {
      return 0;
    }
  }
  return e->kind == CX_INITIALIZER ||
         (expr_only_reads(c, e->a, in) && expr_only_reads(c, e->b, in) &&
          expr_only_reads(c, e->c, in));
}

static int function_only_reads(C99 *c, CFn *fn, const CFn *caller) {
  if (!fn->only_reads) {
    fn->only_reads = READS_PENDING;
    fn->only_reads = stmt_only_reads(c, fn->body, fn) ? READS_ONLY : READS_NOT;
  }
  return fn->only_reads == READS_ONLY ||
         (fn == caller && fn->only_reads == READS_PENDING);
}

static int name_only_reads(C99 *c, const char *name, int passes) {
  for (CExport *binding = c->exports; binding; binding = binding->next) {
    const CExpr *value = binding->call->args->next;
    const char *maker = value->kind == CX_CALL && value->a->kind == CX_NAME
                            ? ((CVar *)value->a->cast)->name
                            : "";
    if (strcmp(binding->name, name)) {
      continue;
    }
    if (!strcmp(maker, "__zxv_import")) {
      const CExpr *other = value->args->next;
      C99 *from = passes && value->import ? value->import->c99 : NULL;
      return from &&
             name_only_reads(
                 from, source_text(&c->frontend->arena, other->text, other->length),
                 passes - 1);
    }
    const CExpr *function = !strcmp(maker, "__zxv_callback") ? value->args : NULL;
    CFn *fn = function && function->kind == CX_NAME
                  ? named_function(c, (CVar *)function->cast)
                  : NULL;
    return fn && fn->defined && function_only_reads(c, fn, NULL);
  }
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->defined && !strcmp(fn->name, name)) {
      return function_only_reads(c, fn, NULL);
    }
  }
  return 0;
}

/* The function that UNIT exports as NAME, maybe passing on one of another unit. */
int c99_only_reads(void *unit, const char *name) {
  return name_only_reads(unit, name, 4);
}

#endif
