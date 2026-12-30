/* Stands in for the C frontend in a compiler made without C (tools/bootstrap.py). A
 * program that needs a library written in C needs C too, until libraries are compiled
 * in advance. */
#include "../frontends/c99/c99.h"

static _Noreturn void refuse(const C99 *c) {
  zx_error("%s: this compiler has no C support", c->module->path);
}

void c99_frontend(C99 *c) {
  refuse(c);
}

void c99_lex(C99 *c, const char *path, const char *text, size_t length) {
  (void)path, (void)text, (void)length;
  refuse(c);
}

size_t c99_lex_one(C99 *c, const char *path, const char *text, size_t length, size_t at,
                   CTok *token) {
  (void)path, (void)text, (void)length, (void)at, (void)token;
  refuse(c);
}

int (*c99_text_reader)(C99 *, const char *, const char *, size_t);

void c99_preprocess(C99 *c) {
  refuse(c);
}

void c99_parse(C99 *c) {
  refuse(c);
}

Node *c99_print_program(C99 *c) {
  refuse(c);
}

int c99_reach_local(C99 *c) {
  refuse(c);
}

void c99_prepare(C99 *c, int reached) {
  (void)reached;
  refuse(c);
}

void c99_lower(C99 *c) {
  refuse(c);
}

int c99_function_index(void *c, const char *name) {
  (void)name;
  refuse(c);
}

int c99_only_reads(void *c, const char *name) {
  (void)name;
  refuse(c);
}

Type *c99_host_type(Frontend *f, CType *t) {
  (void)f, (void)t;
  zx_error("this compiler has no C support");
}

void c99_free_headers(Frontend *f) {
  (void)f;
}
