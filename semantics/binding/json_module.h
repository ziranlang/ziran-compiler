/* The host codec validates the whole document, including the nesting limit.
 * Walk its spelling in source order so duplicate keys, byte offsets and unary
 * minus survive exactly as written. No script lexer or expression grammar. */
#include "../../../../modules/json/lex.h"

typedef struct {
  Source *source;
  ZxRuntime *runtime;
  size_t at;
} JsonModule;

static char json_next(JsonModule *j) {
  Source *s = j->source;
  while (j->at < s->length && ziran_json_space(s->text[j->at])) {
    j->at++;
  }
  if (j->at >= s->length) {
    source_error(s, j->at, "unexpected end of JSON module");
  }
  return s->text[j->at];
}

static ZxValue json_scalar(JsonModule *j, size_t start) {
  ZxValue text = zx_utf8_bytes(j->runtime, j->source->text + start, j->at - start);
  return compiler_json_read(j->runtime, text, j->source->path);
}

static void json_string_node(JsonModule *j, Node *n) {
  Source *s = j->source;
  size_t start = j->at++;
  int escaped = 0;
  while (j->at < s->length && s->text[j->at] != '"') {
    if (s->text[j->at++] == '\\') {
      escaped = 1;
      j->at++;
    }
  }
  if (j->at >= s->length) {
    source_error(s, start, "unterminated JSON string");
  }
  j->at++;
  if (!escaped) {
    n->text_length = j->at - start - 2;
    n->text = source_text(s->arena, s->text + start + 1, n->text_length);
  } else {
    char *text = zx_to_utf8_bytes(j->runtime, json_scalar(j, start), &n->text_length);
    n->text = source_text(s->arena, text, n->text_length);
    free(text);
  }
}

static Node *json_literal(JsonModule *j) {
  Source *s = j->source;
  char c = json_next(j);
  Node *n = source_node(s, N_NULL, j->at);
  if (c == '{' || c == '[') {
    n->kind = c == '{' ? N_OBJECT : N_ARRAY;
    char close = c == '{' ? '}' : ']';
    j->at++;
    Node **tail = &n->items;
    while (json_next(j) != close) {
      if (c == '{') {
        Node *prop = *tail = source_node(s, N_PROPERTY, j->at);
        prop->name_start = j->at;
        json_string_node(j, prop);
        if (memchr(prop->text, 0, prop->text_length)) {
          prop->b = source_node(s, N_STRING, prop->start);
          prop->b->text = prop->text;
          prop->b->text_length = prop->text_length;
        }
        json_next(j);
        j->at++; /* colon */
        prop->a = json_literal(j);
      } else {
        *tail = json_literal(j);
      }
      tail = &(*tail)->next;
      if (json_next(j) == ',') {
        j->at++;
      }
    }
    j->at++;
  } else if (c == '"') {
    n->kind = N_STRING;
    json_string_node(j, n);
  } else if (c == 'n') {
    j->at += 4;
  } else if (c == 't' || c == 'f') {
    n->kind = N_BOOL;
    n->number = c == 't';
    j->at += c == 't' ? 4 : 5;
  } else if (c == '-') {
    n->kind = N_UNARY;
    n->text = "-";
    n->name_start = ++j->at;
    n->a = json_literal(j);
  } else {
    n->kind = N_NUMBER;
    while (j->at < s->length && strchr("0123456789.eE+-", s->text[j->at])) {
      j->at++;
    }
    n->number = json_scalar(j, n->start).number;
  }
  return n;
}

static Node *json_module(ZxRuntime *runtime, Source *s) {
  JsonModule j = {s, runtime, 0};
  Node *root = source_node(s, N_BLOCK, 0);
  Node *literal = json_literal(&j);
  root->items = source_node(s, N_EXPORT, literal->start);
  root->items->flags = F_DEFAULT | F_EXPORT;
  root->items->a = literal;
  return root;
}
