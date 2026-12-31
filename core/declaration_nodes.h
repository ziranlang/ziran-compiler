#ifndef ZIRAN_DECLARATION_NODES_H
#define ZIRAN_DECLARATION_NODES_H
/* Compiler-private declaration trees, before binding. Only structural edges
 * and literal values survive. Scopes, types and symbols belong to the reader.
 * Lists are iterative so a large interface need not nest the C stack. */
#include "source.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
  unsigned char *data;
  size_t length, capacity;
} DeclarationBytes;

static inline void declaration_byte(DeclarationBytes *out, unsigned value) {
  if (out->length == out->capacity) {
    if (out->capacity >= UINT32_MAX / 2) {
      zx_error("declaration record too large");
    }
    out->capacity = out->capacity ? out->capacity * 2 : 256;
    out->data = realloc(out->data, out->capacity);
    if (!out->data) {
      zx_error("out of memory");
    }
  }
  out->data[out->length++] = (unsigned char)value;
}

static inline void declaration_word(DeclarationBytes *out, uint32_t value) {
  while (value >= 128) {
    declaration_byte(out, value | 128);
    value >>= 7;
  }
  declaration_byte(out, value);
}

static inline void declaration_write(DeclarationBytes *out, const Node *n,
                                     unsigned depth) {
  if (depth > 256) {
    zx_error("declaration record nested too deeply");
  }
  for (; n; n = n->next) {
    const Node *children[] = {
        n->a, n->b, n->c, n->d, n->items, n->annotation, n->type_parameters};
    unsigned mask = n->next ? 128 : 0;
    for (unsigned i = 0; i < 7; i++) {
      if (children[i]) {
        mask |= 1u << i;
      }
    }
    declaration_byte(out, mask);
    declaration_word(out, (unsigned)n->kind * 4 + !!n->flags + 2 * !!n->text);
    if (n->flags) {
      declaration_word(out, (uint32_t)n->flags);
    }
    if (n->text) {
      size_t len = n->text_length ? n->text_length : strlen(n->text);
      if (len > UINT32_MAX / 2) {
        zx_error("declaration name too long");
      }
      declaration_word(out, (uint32_t)len * 2 + !!n->text_length);
      for (size_t i = 0; i < len; i++) {
        declaration_byte(out, (unsigned char)n->text[i]);
      }
    }
    if (n->kind == N_NUMBER || (n->kind == N_TYPE_LITERAL && n->flags == TOK_NUMBER)) {
      const unsigned char *number = (const unsigned char *)&n->number;
      for (size_t i = 0; i < sizeof n->number; i++) {
        declaration_byte(out, number[i]);
      }
    }
    for (unsigned i = 0; i < 7; i++) {
      if (children[i]) {
        declaration_write(out, children[i], depth + 1);
      }
    }
  }
}

typedef struct {
  const unsigned char *at, *end;
  Source *source;
} DeclarationReader;

static inline uint32_t declaration_read_word(DeclarationReader *r) {
  uint32_t word = 0;
  for (unsigned shift = 0; shift <= 28 && r->at < r->end; shift += 7) {
    unsigned byte = *r->at++;
    if (shift == 28 && byte >= 16) {
      break;
    }
    word |= (byte & 127u) << shift;
    if (byte < 128) {
      return word;
    }
  }
  zx_error("invalid declaration word");
}

static inline Node *declaration_read(DeclarationReader *r, unsigned depth) {
  Node *head = NULL, **tail = &head;
  unsigned mask;
  do {
    if (depth > 256 || r->at == r->end) {
      zx_error("invalid declaration record");
    }
    mask = *r->at++;
    uint32_t tag = declaration_read_word(r);
    if ((tag >> 2) > N_TYPE_KEYOF) {
      zx_error("invalid declaration node");
    }
    Node *n = *tail = source_node(r->source, tag >> 2, 0);
    if (tag & 1) {
      n->flags = (int)declaration_read_word(r);
    }
    if (tag & 2) {
      uint32_t size = declaration_read_word(r), length = size >> 1;
      if (length > (size_t)(r->end - r->at)) {
        zx_error("short declaration name");
      }
      n->text = source_text(r->source->arena, (const char *)r->at, length);
      n->text_length = size & 1 ? length : 0;
      r->at += length;
    }
    if (n->kind == N_NUMBER || (n->kind == N_TYPE_LITERAL && n->flags == TOK_NUMBER)) {
      if ((size_t)(r->end - r->at) < sizeof n->number) {
        zx_error("short declaration number");
      }
      memcpy(&n->number, r->at, sizeof n->number);
      r->at += sizeof n->number;
    }
    Node **children[] = {
        &n->a, &n->b, &n->c, &n->d, &n->items, &n->annotation, &n->type_parameters};
    for (unsigned i = 0; i < 7; i++) {
      if (mask & (1u << i)) {
        *children[i] = declaration_read(r, depth + 1);
      }
    }
    tail = &n->next;
  } while (mask & 128);
  return head;
}
#endif
