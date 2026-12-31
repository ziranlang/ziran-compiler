#include "view_internal.h"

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
  view_check_type_name(text);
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
  if ((ascii(text) && view_identifier(text)) || type_views_bracket(text)) {
    fputs(text, out);
  } else {
    view_quoted_text(v, name, out);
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
  view_spend(v, 8);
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
    uint32_t properties = view_function_properties(p, body);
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
      fputs(view_find_record(v, name) ? ts_export_name(text) : "unknown", out);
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
      if (view_construct_member(v, p->descriptors[at2], member)) {
        ts_construct(v, member, out);
        continue;
      }
      ts_field(v, at2, out);
    }
    fputs(" }", out);
    return;
  }
  case ZX_TYPE_FUNCTION: {
    uint32_t properties = view_function_properties(p, at);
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
    int known = view_find_record(v, p->descriptors[at + 1]) || builtin;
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
    fputs(view_find_record(v, p->descriptors[at + 1]) ? ts_export_name(text)
                                                      : "unknown",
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
      view_quoted_text(v, p->descriptors[at + 2], out);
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
    view_quoted_text(v, name, out);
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
  view_collect_all(&v, descriptor, 1);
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
    view_check_type_name(v.records[i].name);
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
      if (view_construct_member(&v, p->descriptors[at2], member)) {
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
    if (!view_find_record(&v, v.refs[i])) {
      char *name = view_text(&v, v.refs[i]);
      view_check_type_name(name);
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
    int odd = !view_identifier(name), reserved = odd || reserved_word(name);
    char number[16];
    snprintf(number, sizeof number, "%u", i);
    const char *local = odd ? number : name;
    if ((p->descriptors[e->descriptor] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_FUNCTION &&
        view_function_properties(p, e->descriptor) == UINT32_MAX) {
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
