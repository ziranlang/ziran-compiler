#include <math.h>
#include <stdlib.h>

static int matches_template(Node *, const char *, size_t);

/* Bigint placeholders use integer literal syntax, including radix prefixes.
 * Number placeholders also accept binary and octal strings, which strtod
 * cannot consume. A radix prefix must be followed by at least one digit. */
static int integer_text(const char *text, size_t length, int bigint) {
  if (bigint && length && *text == '-') {
    text++;
    length--;
  }
  unsigned radix = 10;
  if (length > 1 && *text == '0') {
    switch (text[1]) {
    case 'x':
    case 'X':
      radix = 16;
      break;
    case 'b':
    case 'B':
      radix = 2;
      break;
    case 'o':
    case 'O':
      radix = 8;
      break;
    default:
      return 0;
    }
    text += 2;
    length -= 2;
  }
  if (!length) {
    return 0;
  }
  double number = 0;
  for (size_t i = 0; i < length; i++) {
    unsigned c = (unsigned char)text[i];
    unsigned digit = c >= '0' && c <= '9'   ? c - '0'
                     : c >= 'a' && c <= 'f' ? c - 'a' + 10
                     : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                            : 16;
    if (digit >= radix) {
      return 0;
    }
    if (!bigint) {
      number = number * radix + digit;
    }
  }
  return isfinite(number);
}

static int matches_placeholder(Type *type, const char *text, size_t length) {
  if (type->syntax && type->syntax->kind == N_TYPE_TEMPLATE) {
    return matches_template(type->syntax->items, text, length);
  }
  if (type->kind == ZX_STRING && type->syntax &&
      type->syntax->kind == N_TYPE_INTERSECTION && type->element && type->result) {
    return matches_placeholder(type->element, text, length) &&
           matches_placeholder(type->result, text, length);
  }
  switch (type->kind) {
  case TYPE_ANY:
  case ZX_STRING:
    return 1;
  case TYPE_LITERAL:
    return strlen(type->name) == length && !memcmp(type->name, text, length);
  case TYPE_UNION:
    return matches_placeholder(type->element, text, length) ||
           matches_placeholder(type->result, text, length);
  case ZX_BOOLEAN:
    return (length == 4 && !memcmp(text, "true", 4)) ||
           (length == 5 && !memcmp(text, "false", 5));
  case ZX_NULL:
    return length == 4 && !memcmp(text, "null", 4);
  case ZX_VOID:
    return length == 9 && !memcmp(text, "undefined", 9);
  case TYPE_BIGINT:
    return integer_text(text, length, 1);
  case ZX_NUMBER: {
    if (length >= 2 && *text == '0' && strchr("xXoObB", text[1])) {
      return integer_text(text, length, 0);
    }
    if (!length) {
      return 0;
    }
    char *part = malloc(length + 1);
    if (!part) {
      zx_error("out of memory");
    }
    memcpy(part, text, length);
    part[length] = 0;
    char *end;
    double value = strtod(part, &end);
    int matches = isfinite(value) && end == part + length;
    free(part);
    return matches;
  }
  default:
    return 0;
  }
}

/* Match literal separators in order. Adjacent placeholders consume one
 * character each until the final placeholder or a non-empty separator. */
static int match_spans(Node *span, const char *text, size_t size, int infer,
                       const char *parameter, const char **capture, size_t *captured) {
  const char *limit = text + size;
  while (span) {
    size_t length = strlen(span->text);
    if (length > (size_t)(limit - text) || memcmp(text, span->text, length)) {
      return 0;
    }
    text += length;
    if (!span->next) {
      return text == limit;
    }
    const char *end;
    if (!span->next->next) {
      size_t suffix = strlen(span->next->text);
      if (suffix > (size_t)(limit - text)) {
        return 0;
      }
      end = limit - suffix;
    } else if (*span->next->text) {
      end = strstr(text, span->next->text);
    } else {
      if (text == limit) {
        return 0;
      }
      end = text + 1;
      while (end < limit && ((unsigned char)*end & 0xc0) == 0x80) {
        end++;
      }
    }
    if (!end || end > limit ||
        (!infer && !matches_placeholder(span->type, text, end - text))) {
      return 0;
    }
    Node *slot = span->a;
    if (parameter && slot && slot->kind == N_TYPE_NAME && !slot->items &&
        !strcmp(slot->text, parameter)) {
      *capture = text;
      *captured = end - text;
    }
    text = end;
    span = span->next;
  }
  return text == limit;
}

static int matches_template(Node *span, const char *text, size_t size) {
  return match_spans(span, text, size, 0, NULL, NULL, NULL);
}

/* Generic overloads have no concrete slot types yet. Match the separators
 * and optionally infer a named slot from the same boundaries. */
int check_template_shape(Node *pattern, const char *text, const char *parameter,
                         const char **capture, size_t *length) {
  return match_spans(pattern->items, text, strlen(text), 1, parameter, capture, length);
}

/* With the same fixed text, each source placeholder must fit the
 * corresponding target placeholder after stringification. */
static int compatible_templates(Node *from, Node *to, unsigned depth) {
  for (; from && to; from = from->next, to = to->next) {
    if (strcmp(from->text, to->text) || !!from->type != !!to->type) {
      return 0;
    }
    if (from->type && to->type->kind != ZX_STRING &&
        !check_assignable(from->type, to->type, depth + 1)) {
      return 0;
    }
  }
  return !from && !to;
}

/* Compare the whole finite bound as a source. Keep the original template
 * symbolic in target position, where a particular T may be narrower. */
static int template_bound_fits(Node *span, Type *bound, const char *mapping,
                               Type *target, unsigned depth) {
  if (!bound || depth > 64) {
    return 0;
  }
  if (bound->kind == TYPE_UNION) {
    return template_bound_fits(span, bound->element, mapping, target, depth + 1) &&
           template_bound_fits(span, bound->result, mapping, target, depth + 1);
  }
  if (bound->kind != TYPE_LITERAL || bound->element->kind != ZX_STRING) {
    return 0;
  }
  char *mapped = mapping ? frontend_map_string(mapping, bound->name) : NULL;
  const char *value = mapped ? mapped : bound->name;
  size_t length = strlen(value);
  char *text = malloc(span->text_length + length + span->next->text_length + 1);
  if (!text) {
    zx_error("out of memory");
  }
  memcpy(text, span->text, span->text_length);
  memcpy(text + span->text_length, value, length);
  memcpy(text + span->text_length + length, span->next->text,
         span->next->text_length + 1);
  Type literal = {.kind = TYPE_LITERAL, .name = text, .element = bound->element};
  int fits = check_assignable(&literal, target, depth + 1);
  free(text);
  free(mapped);
  return fits;
}
