#include "../../semantics/types/view_internal.h"

static int py_identifier(const char *text) {
  static const char *const words[] = {
      "False",  "None",   "True",    "and",      "as",       "assert", "async",
      "await",  "break",  "class",   "continue", "def",      "del",    "elif",
      "else",   "except", "finally", "for",      "from",     "global", "if",
      "import", "in",     "is",      "lambda",   "nonlocal", "not",    "or",
      "pass",   "raise",  "return",  "try",      "while",    "with",   "yield"};
  int valid = view_identifier(text) && !strchr(text, '$');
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
    text = view_grow(text, sizeof "_default", 1);
    memcpy(text, "_default", sizeof "_default");
    return text;
  }
  if (!py_identifier(text)) {
    size_t length = strlen(text);
    text = view_grow(text, length + 2, 1);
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
  view_spend(v, 8);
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
      fputs(view_find_record(v, name) ? text : "Any", out);
      free(text);
      return;
    }
    fputs("dict[str, Any]", out);
    return;
  }
  case ZX_TYPE_FUNCTION: {
    if (view_function_properties(p, at) != UINT32_MAX) {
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
    fputs(view_find_record(v, p->descriptors[at + 1]) ? text : "Any", out);
    free(text);
    return;
  }
  case ZX_TYPE_ALIAS: {
    char *text = py_name(v, p->descriptors[at + 1]);
    fputs(view_find_record(v, p->descriptors[at + 1]) ? text : "Any", out);
    free(text);
    return;
  }
  case ZX_TYPE_LITERAL: {
    char *text = view_text(v, p->descriptors[at + 2]);
    fputs("Literal[", out);
    if (p->descriptors[at + 1] == 3) {
      view_quoted_text(v, p->descriptors[at + 2], out);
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
      if (view_construct_member(v, p->descriptors[at + 3 + 3 * k], member) &&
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

static void py_imports(const Views *v, FILE *out) {
  ZxProgram *p = v->p;
  int callable = 0, any = 0, literal = 0, protocol = 0, awaitable = 0, overload = 0;
  for (uint32_t at = 0; at < p->descriptor_words; at++) {
    if (!v->seen[at]) {
      continue;
    }
    switch (p->descriptors[at] & TYPE_RECORD_TAG_MASK) {
    case ZX_TYPE_OVERLOAD:
      protocol = overload = 1;
      break;
    case ZX_TYPE_SCALAR: {
      uint32_t kind = p->descriptors[at + 1];
      any |= kind > 3 && kind != 7 && kind != 12;
      awaitable |= kind == 11;
      break;
    }
    case ZX_TYPE_NOTE:
      any |= p->descriptors[at + 2] != ZX_TYPE_NOTE_READONLY;
      break;
    case ZX_TYPE_PROMISE:
      awaitable = 1;
      break;
    case ZX_TYPE_LITERAL:
      literal = 1;
      break;
    case ZX_TYPE_FUNCTION:
      callable |= v->seen[at] == VIEW_NESTED;
      protocol |= view_function_properties(p, at) != UINT32_MAX;
      break;
    case ZX_TYPE_PARAMETER:
    case ZX_TYPE_GENERIC:
    case ZX_TYPE_TUPLE:
    case ZX_TYPE_ARRAY:
    case ZX_TYPE_ALIAS:
    case ZX_TYPE_VARIABLE:
    case ZX_TYPE_UNION:
      break;
    default:
      any = 1;
    }
  }
  if (v->count || callable || any || literal || protocol || awaitable ||
      v->parameter_count) {
    fputs("from typing import ", out);
    int first = 1;
    if (callable) {
      fputs("Callable", out);
      first = 0;
    }
    if (any) {
      fprintf(out, "%sAny", first ? "" : ", ");
      first = 0;
    }
    if (literal) {
      fprintf(out, "%sLiteral", first ? "" : ", ");
      first = 0;
    }
    if (v->count) {
      fprintf(out, "%sTypedDict", first ? "" : ", ");
      first = 0;
    }
    if (protocol) {
      fprintf(out, "%sProtocol", first ? "" : ", ");
      first = 0;
    }
    if (awaitable) {
      fprintf(out, "%sAwaitable", first ? "" : ", ");
      first = 0;
    }
    if (v->parameter_count) {
      fprintf(out, "%sTypeVar", first ? "" : ", ");
      first = 0;
    }
    if (overload) {
      fprintf(out, "%soverload", first ? "" : ", ");
    }
    fputc('\n', out);
  }
}

void type_views_python(ZxRuntime *runtime, FILE *out) {
  Views v;
  if (!view_start(&v, runtime, NULL, 0)) {
    return;
  }
  ZxProgram *p = v.p;
  ZxModule *m = &p->modules[p->root];
  fputs("# Generated from the ZX01 image descriptor table.\n", out);
  py_imports(&v, out);
  for (uint32_t i = 0; i < v.parameter_count; i++) {
    uint32_t name = p->descriptors[v.parameters[i] + 1];
    char *text = py_name(&v, name);
    fprintf(out, "%s = TypeVar(", text);
    view_quoted_text(&v, name, out);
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
    uint32_t properties = view_function_properties(p, at);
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
    if (!view_find_record(&v, v.refs[i])) {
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
        view_function_properties(p, at) == UINT32_MAX) {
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
