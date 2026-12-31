#ifndef ZIRAN_TREE_H
#define ZIRAN_TREE_H
#include "source.h"
#include <string.h>

/* Predefined type identifiers are legal value names. Only the reserved
 * keywords in this list cause a parse error at a type declaration. */
static inline int typescript_predefined_type(const char *name) {
  static const char *const reserved[] = {
      "any",       "number", "string",  "boolean", "symbol", "bigint", "object",
      "undefined", "never",  "unknown", "void",    "null",   NULL};
  for (size_t i = 0; reserved[i]; i++) {
    if (!strcmp(name, reserved[i])) {
      return 1;
    }
  }
  return 0;
}

/* Keep the class shape available to derived classes and the binder even
 * when the constructor lives inside its own lexical environment. */
static inline Node *parse_class_factory(Node *value) {
  if (!value || (value->flags & F_CLASS)) {
    return value;
  }
  if (value->kind != N_CALL || value->a->kind != N_FUNCTION ||
      value->a->a->kind != N_BLOCK || !(value->a->a->flags & F_CLASS)) {
    return NULL;
  }
  Node *first = value->a->a->items;
  if (!(first->items->b->flags & F_CLASS)) {
    first = first->next;
  }
  return first->items->b;
}

static inline Node *class_node(Node *at, int kind, const char *text) {
  Node *n = source_node(at->source, kind, at->start);
  n->text = text;
  return n;
}

/* A paired setter parameter and a static getter property both use the
 * inferred result type of the getter. */
static inline Node *getter_type(Node *method) {
  if (method->annotation) {
    return method->annotation;
  }
  Node *index = class_node(method, N_TYPE_INDEX, NULL);
  index->a = class_node(method, N_TYPE_OBJECT, NULL);
  Node *prop = index->a->items = class_node(method, N_PROPERTY, "value");
  prop->b = method;
  prop->c = class_node(method, N_OBJECT, NULL);
  index->b = class_node(method, N_TYPE_LITERAL, prop->text);
  index->b->flags = TOK_STRING;
  return index;
}

Node *parse_class_receiver(Node *);

/* Append a node or chain, preserving source order and the final tail. */
static inline void parse_append(Node **head, Node **tail, Node *node) {
  if (!node) {
    return;
  }
  if (*tail) {
    (*tail)->next = node;
  } else {
    *head = node;
  }
  while (node->next) {
    node = node->next;
  }
  *tail = node;
}

/* The same ZX operation identifies numeric constants and emitted expressions. */
static inline int binary_id(const char *op) {
  static const char *const ops[] = {
      "+",  "-", "*", "/", "%",  "**", "===", "!==", "<",  "<=", ">",
      ">=", "&", "|", "^", "<<", ">>", ">>>", "in",  "==", "!="};
  for (size_t i = 0; i < sizeof ops / sizeof *ops; i++) {
    if (!strcmp(op, ops[i])) {
      return i;
    }
  }
  return -1;
}

/* Only operators that accept an assignment suffix reach this helper. */
static inline int operator_suffix(const char *suffix, int precedence) {
  if (!*suffix) {
    return precedence;
  }
  return suffix[0] == '=' && !suffix[1] ? 2 : 0;
}

static inline int parse_precedence(const char *op) {
  switch (op[0]) {
  case ',':
    return !op[1] ? 1 : 0;
  case '=':
    if (!op[1]) {
      return 2;
    }
    /* fall through */
  case '!':
    return op[1] == '=' && (!op[2] || (op[2] == '=' && !op[3])) ? 9 : 0;
  case '?':
    return op[1] == '?' ? operator_suffix(op + 2, 4) : (!op[1] ? 3 : 0);
  case '|':
    return op[1] == '|' ? operator_suffix(op + 2, 4) : operator_suffix(op + 1, 6);
  case '^':
    return operator_suffix(op + 1, 7);
  case '&':
    return op[1] == '&' ? operator_suffix(op + 2, 5) : operator_suffix(op + 1, 8);
  case 'i':
    return !strcmp(op, "in") || !strcmp(op, "instanceof") ? 10 : 0;
  case '<':
  case '>':
    if (op[1] != op[0]) {
      return !op[1] || (op[1] == '=' && !op[2]) ? 10 : 0;
    }
    return operator_suffix(op + (op[0] == '>' && op[2] == '>' ? 3 : 2), 11);
  case '+':
  case '-':
    return operator_suffix(op + 1, 12);
  case '*':
    if (op[1] == '*') {
      return operator_suffix(op + 2, 14);
    }
    /* fall through */
  case '/':
  case '%':
    return operator_suffix(op + 1, 13);
  default:
    return 0;
  }
}

static inline int parse_assignment_operator(const char *op) {
  return parse_precedence(op) == 2;
}

#endif
