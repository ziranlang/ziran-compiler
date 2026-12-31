#ifndef ZIRAN_TREE_H
#define ZIRAN_TREE_H
#include "source.h"
#include <string.h>

/* Parser operations used by tree consumers without exposing parser state. */
int typescript_predefined_type(const char *);
Node *parse_class_factory(Node *);
Node *parse_class_receiver(Node *);
void parse_pair_computed_accessors(Node *getter, Node *setter);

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
