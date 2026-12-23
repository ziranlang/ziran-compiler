/* A closed set of scalar calls can use the same checked numeric operations
 * as literal expressions. No user code runs in the compiler. An unknown
 * binding, observable initializer, conversion or error keeps normal dispatch. */
typedef struct ScalarFunction {
  const char *name;
  Tree *definition;
  struct ScalarFunction *globals, *next;
} ScalarFunction;

typedef struct ScalarValue {
  const char *string; /* Generated expression made only of quoted strings. */
  double number;
  int floating;
} ScalarValue;

typedef struct ScalarArgument {
  const char *name;
  ScalarValue value;
  struct ScalarArgument *next;
} ScalarArgument;

typedef struct {
  Python *parser;
  unsigned steps;
  size_t bytes;
} ScalarFold;

static ScalarFunction *scalar_find(ScalarFunction *functions, const char *name) {
  for (; functions; functions = functions->next) {
    if (!strcmp(functions->name, name)) {
      return functions;
    }
  }
  return NULL;
}

static const char *scalar_text(Python *p, ScalarValue value) {
  if (value.string) {
    return value.string;
  }
  double x = value.number;
  /* In fixed notation both languages use the same shortest digits. Python
   * retains the decimal point on whole floats and the sign of negative zero. */
  if (value.floating && ((x && fabs(x) < 1e-4) || fabs(x) >= 1e16)) {
    return NULL;
  }
  char number[48];
  zx_format_number(x, number, sizeof number);
  char *result = source_alloc(p->arena, strlen(number) + 6);
  sprintf(result, "'%s%s%s'", value.floating && !x && signbit(x) ? "-" : "", number,
          value.floating && trunc(x) == x ? ".0" : "");
  return result;
}

static int scalar_binary(ScalarFold *fold, Tree *op, ScalarValue a, ScalarValue b,
                         ScalarValue *out) {
  Python *p = fold->parser;
  *out = (ScalarValue){0};
  if (a.string || b.string) {
    if (!is(op, "Add") || !a.string || !b.string) {
      return 0;
    }
    size_t size = strlen(a.string) + strlen(b.string) + 4;
    if (size > fold->bytes) {
      return 0;
    }
    fold->bytes -= size;
    char *expr = source_alloc(p->arena, size);
    sprintf(expr, "(%s+%s)", a.string, b.string);
    out->string = expr;
    return 1;
  }
  if (!a.floating && !b.floating && !is(op, "Div")) {
    return fold_integer_op(p, op, a.number, b.number, &out->number);
  }
  const char *symbol = operator_name(p, op);
  int code = python_operator_guard(symbol, strlen(symbol), 0);
  if (code < ZX_GUARD_ADD || code > ZX_GUARD_DIV) {
    return 0;
  }
  out->floating = 1;
  return zx_guard_number(code, a.number, b.number, &out->number) &&
         isfinite(out->number);
}

static int scalar_expr(ScalarFold *fold, ScalarFunction *functions,
                       ScalarArgument *args, Tree *node, unsigned depth,
                       ScalarValue *out) {
  if (!depth || !fold->steps) {
    return 0;
  }
  fold->steps--;
  Python *p = fold->parser;
  *out = (ScalarValue){0};
  if (is(node, "Name")) {
    for (; args; args = args->next) {
      if (!strcmp(args->name, text(node, "id"))) {
        *out = args->value;
        return 1;
      }
    }
    return 0;
  }
  if (is(node, "Constant")) {
    Tree *literal = field(node, "value");
    if (is(literal, "str")) {
      out->string = literal->text;
      return 1;
    }
    if (is(literal, "float")) {
      out->floating = 1;
      out->number = strtod(literal->text, NULL);
      return isfinite(out->number);
    }
    return constant_integer(p, node, depth, &out->number);
  }
  if (is(node, "UnaryOp")) {
    Tree *op = field(node, "op");
    if ((!is(op, "USub") && !is(op, "UAdd")) ||
        !scalar_expr(fold, functions, args, field(node, "operand"), depth - 1, out) ||
        out->string) {
      return 0;
    }
    if (is(op, "USub") && (out->number || out->floating)) {
      out->number = -out->number;
    }
    return 1;
  }
  if (is(node, "BinOp")) {
    ScalarValue a, b;
    Tree *op = field(node, "op");
    if (!scalar_expr(fold, functions, args, field(node, "left"), depth - 1, &a) ||
        !scalar_expr(fold, functions, args, field(node, "right"), depth - 1, &b)) {
      return 0;
    }
    return scalar_binary(fold, op, a, b, out);
  }
  Tree *fn = field(node, "func"), *actual = field(node, "args");
  if (!is(node, "Call") || !is(fn, "Name") || field(node, "keywords")) {
    return 0;
  }
  const char *name = text(fn, "id");
  for (ScalarArgument *a = args; a; a = a->next) {
    if (!strcmp(a->name, name)) {
      return 0;
    }
  }
  ScalarFunction *function = scalar_find(functions, name);
  if (!function) {
    ScalarValue value;
    if (!actual || more(actual)) {
      return 0;
    }
    int length = !strcmp(name, "len");
    if ((length || !strcmp(name, "sum")) &&
        (is(actual, "List") || is(actual, "Tuple"))) {
      for (Tree *item = field(actual, "elts"); item; item = more(item)) {
        if (!scalar_expr(fold, functions, args, item, depth - 1, &value) ||
            (!length && (value.string || value.floating)) ||
            !zx_guard_number(ZX_GUARD_ADD, out->number, length ? 1 : value.number,
                             &out->number)) {
          return 0;
        }
      }
      return 1;
    }
    if (!scalar_expr(fold, functions, args, actual, depth - 1, &value)) {
      return 0;
    }
    if (!strcmp(name, "str")) {
      out->string = scalar_text(p, value);
      return out->string != NULL;
    }
    if (!strcmp(name, "int") && !value.string &&
        fabs(value.number) <= 9007199254740991.0) {
      out->number = trunc(value.number);
      if (!out->number) {
        out->number = 0;
      }
      return 1;
    }
    return 0;
  }
  Tree *definition = function->definition;
  Tree *formal = field(field(definition, "args"), "args");
  ScalarArgument *locals = NULL;
  for (; formal && actual; formal = more(formal), actual = more(actual)) {
    ScalarArgument *arg = source_alloc(p->arena, sizeof *arg);
    arg->name = text(formal, "arg");
    if (!scalar_expr(fold, functions, args, actual, depth - 1, &arg->value)) {
      return 0;
    }
    arg->next = locals;
    locals = arg;
  }
  return !formal && !actual &&
         scalar_expr(fold, function->globals, locals,
                     field(field(definition, "body"), "value"), depth - 1, out);
}

static const char *local_source_path(Python *p, Tree *import, const char *suffix) {
  const char *module = text(import, "module");
  if (!is(import, "ImportFrom") || atoi(text(import, "level")) || !*module ||
      strchr(module, '.') || stdlib_module(module) || library_exports(module) ||
      tk_module(module) || !strcmp(module, "math") || !strcmp(module, "builtins") ||
      !strcmp(module, "asyncio") || !strcmp(module, "__future__") ||
      strcmp(local_module_suffix(p, module), suffix)) {
    return NULL;
  }
  const char *slash = strrchr(p->source->path, '/');
  if (!slash) {
    return NULL;
  }
  size_t prefix = slash + 1 - p->source->path;
  char *path = source_alloc(p->arena, prefix + strlen(module) + strlen(suffix) + 1);
  memcpy(path, p->source->path, prefix);
  sprintf(path + prefix, "%s%s", module, suffix);
  HostFileInfo info;
  return !host_stat(path, 0, &info) && info.kind == HOST_FILE ? path : NULL;
}

static int scalar_definitions(Python *p, Tree *def, Tree *end, ScalarFunction **scope) {
  ScalarFunction *globals = *scope;
  for (; def != end; def = more(def)) {
    Tree *params = field(def, "args"), *result = field(def, "body");
    if (!is(def, "FunctionDef") || field(def, "decorator_list") ||
        field(def, "returns") || field(def, "type_params") || !is(result, "Return") ||
        more(result) || scalar_find(globals, text(def, "name"))) {
      return 0;
    }
    for (Tree *a = params->child; a; a = a->next) {
      if (strcmp(a->field, "args") || field(a, "annotation")) {
        return 0;
      }
    }
    ScalarFunction *fn = source_alloc(p->arena, sizeof *fn);
    *fn = (ScalarFunction){text(def, "name"), def, NULL, globals};
    globals = fn;
  }
  for (ScalarFunction *fn = globals; fn != *scope; fn = fn->next) {
    fn->globals = globals;
  }
  *scope = globals;
  return 1;
}

static int scalar_entry(Frontend *f, Python *p, Tree *body) {
  Tree *stmt = body;
  while (is(stmt, "ImportFrom")) {
    stmt = more(stmt);
  }
  Tree *definitions = stmt;
  while (is(stmt, "FunctionDef")) {
    stmt = more(stmt);
  }
  if (!stmt) {
    return 0;
  }
  int printed = 0;
  for (Tree *n = stmt; n; n = more(n)) {
    if (is(n, "Assign") || is(n, "AugAssign")) {
      /* Local functions could observe assignments through their globals. */
      if (definitions != stmt) {
        return 0;
      }
      continue;
    }
    printed = 1;
    Tree *call = field(n, "value"), *fn = field(call, "func");
    if (!is(n, "Expr") || !is(call, "Call") || !is(fn, "Name") ||
        strcmp(text(fn, "id"), "print") || field(call, "keywords")) {
      return 0;
    }
  }
  if (!printed) {
    return 0;
  }
  ScalarFunction *functions = NULL;
  SourceOverlay *inputs = NULL;
  for (Tree *n = body; n != definitions; n = more(n)) {
    const char *path = local_source_path(p, n, ".py");
    if (!path) {
      return 0;
    }
    Source *source = source_alloc(p->arena, sizeof *source);
    *source = (Source){.path = path, .arena = p->arena};
    char *bytes = frontend_read_source(f, path, &source->length);
    source->text = bytes;
    SourceOverlay *input = source_alloc(p->arena, sizeof *input);
    *input = (SourceOverlay){path, bytes, source->length, inputs};
    inputs = input;
    Python module = {.arena = p->arena, .source = source};
    ScalarFunction *globals = NULL;
    if (!scalar_definitions(p, field(parse_tree(&module), "body"), NULL, &globals)) {
      return 0;
    }
    for (Tree *a = field(n, "names"); a; a = more(a)) {
      ScalarFunction *fn = scalar_find(globals, text(a, "name"));
      const char *name = text(a, field(a, "asname") ? "asname" : "name");
      if (!fn || !strcmp(name, "print") || scalar_find(functions, name)) {
        return 0;
      }
      ScalarFunction *alias = source_alloc(p->arena, sizeof *alias);
      *alias = (ScalarFunction){name, fn->definition, globals, functions};
      functions = alias;
    }
  }
  if (!scalar_definitions(p, definitions, stmt, &functions) ||
      scalar_find(functions, "print")) {
    return 0;
  }
  ScalarFold fold = {p, 4096, 1024 * 1024};
  p->generated->length = 0;
  emit(p, "import {print} from 'ziran';");
  ScalarArgument *locals = NULL;
  for (; stmt; stmt = more(stmt)) {
    if (is(stmt, "Assign") || is(stmt, "AugAssign")) {
      int augmented = is(stmt, "AugAssign");
      Tree *target = field(stmt, augmented ? "target" : "targets");
      const char *name = text(target, "id");
      if (!is(target, "Name") || more(target) || !strcmp(name, "print")) {
        return 0;
      }
      ScalarValue value;
      if (!scalar_expr(&fold, functions, locals, field(stmt, "value"), 48, &value)) {
        return 0;
      }
      ScalarArgument *slot = locals;
      while (slot && strcmp(slot->name, name)) {
        slot = slot->next;
      }
      if (augmented && (!slot || !scalar_binary(&fold, field(stmt, "op"), slot->value,
                                                value, &value))) {
        return 0;
      }
      if (!slot) {
        slot = source_alloc(p->arena, sizeof *slot);
        *slot = (ScalarArgument){.name = name, .next = locals};
        locals = slot;
      }
      slot->value = value;
      continue;
    }
    Tree *args = field(field(stmt, "value"), "args");
    mark(p, stmt);
    emit(p, "print(");
    if (!args) {
      emit(p, "''");
    }
    for (Tree *a = args; a; a = more(a)) {
      ScalarValue value;
      if (!scalar_expr(&fold, functions, locals, a, 48, &value)) {
        return 0;
      }
      const char *expr = scalar_text(p, value);
      if (!expr || strlen(expr) > fold.bytes) {
        return 0;
      }
      fold.bytes -= strlen(expr);
      emit(p, "%s%s", a == args ? "" : "+' '+", expr);
    }
    emit(p, ");");
  }
  /* Folded sources are still inputs to the saved-script cache. */
  if (f->include_inputs) {
    while (inputs) {
      SourceOverlay *next = inputs->next;
      inputs->next = *f->include_inputs;
      *f->include_inputs = inputs;
      inputs = next;
    }
  }
  return 1;
}

static const char *binding_attribute(Tree *node, const char *name) {
  Tree *base = field(node, "value");
  return is(node, "Attribute") && is(base, "Name") && !strcmp(text(base, "id"), name)
             ? text(node, "attr")
             : NULL;
}

/* At a direct foreign call with no Python objects, the member values are
 * already ZX callbacks. No Python receiver, argument boxing or result
 * conversion is observable. */
static int binding_entry(Frontend *f, Python *p, Tree *body) {
  Tree *stmt = more(body), *alias = field(body, "names");
  if (!is(stmt, "Expr") || more(stmt) || !alias || more(alias)) {
    return 0;
  }
  Tree *call = field(stmt, "value");
  const char *name = text(alias, field(alias, "asname") ? "asname" : "name");
  const char *method = binding_attribute(field(call, "func"), name);
  if (!is(call, "Call") || !method || field(call, "keywords")) {
    return 0;
  }
  const char *path = local_source_path(p, body, ".c");
  if (!path) {
    return 0;
  }
  const char *object = text(alias, "name");
  SourceModule *module = frontend_load_path(f, path, 1);
  if (!frontend_forwarded_member(module, object, method)) {
    return 0;
  }
  p->generated->length = 0;
  emit(p, "import {%s as $api} from './%s.c'; export function main(){", object,
       text(body, "module"));
  mark(p, stmt);
  emit(p, "$api.%s(", method);
  Tree *args = field(call, "args");
  for (Tree *arg = args; arg; arg = more(arg)) {
    if (arg != args) {
      emit(p, ",");
    }
    const char *member = binding_attribute(arg, name);
    if (member && frontend_forwarded_member(module, object, member)) {
      emit(p, "$api.%s", member);
    } else if (is(arg, "Constant") && is(field(arg, "value"), "str")) {
      emit(p, "%s", field(arg, "value")->text);
    } else {
      return 0;
    }
  }
  emit(p, ");}");
  return 1;
}
