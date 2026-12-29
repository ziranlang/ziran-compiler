#include "ps_bindings.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  Source *source;
  size_t at;
} Reader;

static char peek(Reader *r) {
  return r->source->text[r->at];
}

static void spaces(Reader *r) {
  while (peek(r) == ' ' || peek(r) == '\t' || peek(r) == '\r') {
    r->at++;
  }
}

static int take(Reader *r, char c) {
  spaces(r);
  if (peek(r) != c) {
    return 0;
  }
  r->at++;
  return 1;
}

static void need(Reader *r, char c) {
  if (!take(r, c)) {
    source_error(r->source, r->at, "expected '%c' in Pascal Script binding", c);
  }
}

static int letter(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static int digit(char c) {
  return c >= '0' && c <= '9';
}

static char *slice(Reader *r, size_t start, int fold) {
  char *s = source_text(r->source->arena, r->source->text + start, r->at - start);
  if (fold) {
    for (char *p = s; *p; p++) {
      if (*p >= 'A' && *p <= 'Z') {
        *p += 'a' - 'A';
      }
    }
  }
  return s;
}

static const char *identifier(Reader *r, int fold) {
  spaces(r);
  size_t start = r->at;
  if (!letter(peek(r))) {
    source_error(r->source, start, "expected binding identifier");
  }
  while (letter(peek(r)) || digit(peek(r))) {
    r->at++;
  }
  return slice(r, start, fold);
}

static void signature(Reader *r, PsBinding *b) {
  need(r, '(');
  PsParam **tail = &b->params;
  if (!take(r, ')')) {
    do {
      PsParam *p = source_alloc(r->source->arena, sizeof *p);
      p->type = identifier(r, 1);
      if (!strcmp(p->type, "var")) {
        p->reference = 1;
        p->type = identifier(r, 1);
      }
      *tail = p;
      tail = &p->next;
    } while (take(r, ','));
    need(r, ')');
  }
  if (take(r, ':')) {
    b->result = identifier(r, 1);
  }
}

static void provider(Reader *r, PsBinding *b) {
  need(r, '=');
  spaces(r);
  size_t start = r->at;
  /* Only a module specifier and an identifier may enter generated imports. */
  while (peek(r) && (letter(peek(r)) || digit(peek(r)) || strchr("./@-+", peek(r)))) {
    r->at++;
  }
  if (start == r->at) {
    source_error(r->source, start, "expected provider module");
  }
  b->module = slice(r, start, 0);
  need(r, '#');
  b->symbol = identifier(r, 0);
}

static PsBinding *parse(Source *s) {
  Reader reader = {s, 0}, *r = &reader;
  PsBinding *head = NULL, **tail = &head;
  while (r->at < s->length) {
    if (take(r, '#')) {
      while (peek(r) && peek(r) != '\n') {
        r->at++;
      }
    }
    if (take(r, '\n') || r->at == s->length) {
      continue;
    }
    size_t line = r->at;
    const char *direction = identifier(r, 1);
    int importing = !strcmp(direction, "import");
    int defining = !strcmp(direction, "type");
    if (!defining && !importing && strcmp(direction, "export")) {
      source_error(s, line, "expected import, export or type");
    }
    PsBinding *b = source_alloc(s->arena, sizeof *b);
    spaces(r);
    size_t start = r->at;
    b->symbol = identifier(r, 0);
    if (importing) {
      while (peek(r) == '.') {
        r->at++;
        if (!letter(peek(r))) {
          source_error(s, r->at, "expected qualified binding name");
        }
        identifier(r, 0);
      }
    }
    b->name = slice(r, start, 1);
    for (PsBinding *other = head; other; other = other->next) {
      if (!strcmp(other->name, b->name)) {
        source_error(s, start, "duplicate binding '%s'", b->name);
      }
    }
    if (defining) {
      need(r, '=');
      spaces(r);
      size_t from = r->at;
      /* Reuse the Pascal type parser without enabling lexer directives here. */
      while (peek(r) && peek(r) != '\n') {
        char c = peek(r);
        if (!letter(c) && !digit(c) && !strchr(" \t\r,;:[]().+-", c)) {
          source_error(s, r->at, "unexpected character in binding type");
        }
        r->at++;
      }
      if (from == r->at) {
        source_error(s, from, "expected binding type");
      }
      b->definition = source_alloc(s->arena, sizeof *b->definition);
      *b->definition = (Source){s->path, slice(r, from, 0), r->at - from, s->arena};
    } else {
      signature(r, b);
      if (importing) {
        provider(r, b);
      }
    }
    take(r, ';');
    if (!take(r, '\n') && r->at < s->length) {
      source_error(s, r->at, "unexpected text after binding");
    }
    *tail = b;
    tail = &b->next;
  }
  return head;
}

PsBinding *ps_bindings_load(Source *source) {
  const char *path = getenv("ZIRAN_PS_BINDINGS");
  int optional = !path || !*path;
  if (optional) {
    size_t n = strlen(source->path);
    char *local = source_alloc(source->arena, n + sizeof ".bindings");
    memcpy(local, source->path, n);
    memcpy(local + n, ".bindings", sizeof ".bindings");
    path = local;
  } else {
    path = source_text(source->arena, path, strlen(path));
  }
  FILE *file = fopen(path, "rb");
  if (!file) {
    if (optional && errno == ENOENT) {
      return NULL;
    }
    source_error(source, 0, "cannot open bindings '%s': %s", path, strerror(errno));
  }
  long length;
  if (fseek(file, 0, SEEK_END) || (length = ftell(file)) < 0 ||
      fseek(file, 0, SEEK_SET)) {
    fclose(file);
    source_error(source, 0, "cannot size bindings '%s'", path);
  }
  char *text = source_alloc(source->arena, (size_t)length + 1);
  size_t bytes = fread(text, 1, (size_t)length, file);
  if (fclose(file) || bytes != (size_t)length) {
    source_error(source, 0, "cannot read bindings '%s'", path);
  }
  Source *s = source_alloc(source->arena, sizeof *s);
  *s = (Source){path, text, bytes, source->arena};
  return parse(s);
}
