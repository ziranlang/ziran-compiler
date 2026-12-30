/* The parser and tree pipeline are separate build choices. C and Lua can
 * omit both and still emit literal calls and load library records. */
#include "../../zx/opcodes.h"
#include "../../zx/ops01.h"
#include "../codegen/emit.h"
#include "../semantics/types/type_views.h"
#include "frontend.h"
#include "profile.h"

static _Noreturn void refuse(const char *path) {
  zx_error("%s: this compiler has no TypeScript support", path);
}

/* Text of TypeScript. */
Node *source_parse(Source *s, int website) {
  (void)website;
  refuse(s->path);
}

void source_reexports(Node *request, Node *exports, int website) {
  (void)exports, (void)website;
  refuse(request->source->path);
}

void lex_next(Lexer *l) {
  refuse(l->source->path);
}

int token_is(Lexer *l, const char *s) {
  (void)s;
  refuse(l->source->path);
}

int token_take(Lexer *l, const char *s) {
  return token_is(l, s);
}

Node *parse_class_factory(Node *value) {
  (void)value;
  return NULL;
}

int typescript_predefined_type(const char *name) {
  (void)name;
  return 0;
}

Symbol *frontend_jsx_runtime(Frontend *f) {
  (void)f;
  return NULL;
}

#ifndef ZIRAN_WITHOUT_TREE
/* Direct tree producers do not create JSX, TypeScript class factories or
 * ambient declarations. Text type requests still need the named parser. */
Node *compiler_parse_type(Source *s) {
  refuse(s->path);
}

void parse_pair_computed_accessors(Node *getter, Node *setter) {
  (void)setter;
  refuse(getter->source->path);
}

Node *parse_class_receiver(Node *factory) {
  (void)factory;
  return NULL;
}

Type *frontend_library_type(Frontend *f, Scope *scope, Node *usage) {
  (void)f, (void)scope, (void)usage;
  return NULL;
}

int frontend_jsx_components(Frontend *f) {
  (void)f;
  return 0;
}

Symbol *frontend_jsx_form_event(Frontend *f) {
  (void)f;
  return NULL;
}

Symbol *frontend_jsx_alias(Frontend *f, const char *name) {
  (void)f, (void)name;
  return NULL;
}

int frontend_jsx_text_control(const Node *element) {
  refuse(element->source->path);
}

void frontend_jsx_ignored(Frontend *f, const Node *element, const Node *attribute) {
  (void)f, (void)attribute;
  refuse(element->source->path);
}
#else
static _Noreturn void refuse_program(const Frontend *f) {
  refuse(f->entry ? f->entry->path : f->modules ? f->modules->path : "program");
}

/* Types that were written as text. */
Type *frontend_type(Frontend *f, Scope *scope, Node *n) {
  (void)scope;
  if (n) {
    refuse(n->source->path);
  }
  return frontend_primitive(f, TYPE_UNKNOWN);
}

Type *frontend_symbol_type(Frontend *f, Symbol *s) {
  s = frontend_resolve(s);
  if (s && !s->type) {
    refuse(s->module ? s->module->path : s->name);
  }
  return s ? s->type : frontend_primitive(f, TYPE_UNKNOWN);
}

Type *frontend_infer(Frontend *f, Scope *scope, Node *n) {
  (void)f, (void)scope;
  refuse(n->source->path);
}

Type *frontend_union(Frontend *f, Type *a, Type *b) {
  (void)a, (void)b;
  refuse_program(f);
}

Type *frontend_promise(Frontend *f, Type *element) {
  (void)element;
  refuse_program(f);
}

Type *frontend_expand_application(Frontend *f, Type *type) {
  Node *use = type && type->scope ? type->scope->owner : NULL;
  if (use && use->kind == N_TYPE_NAME) {
    refuse_program(f);
  }
  return type;
}

void frontend_declare_type_parameters(Frontend *f, Scope *scope, Node *n) {
  (void)f, (void)scope;
  refuse(n->source->path);
}

/* Declarations and checks of trees. */
void frontend_web_globals(Frontend *f, Scope *scope) {
  (void)f, (void)scope;
}

void frontend_declare_javascript(Frontend *f, SourceModule *m) {
  (void)f;
  refuse(m->path);
}

void frontend_declare_default(Frontend *f, SourceModule *m, Scope *scope, Node *n) {
  (void)f, (void)scope, (void)n;
  refuse(m->path);
}

void frontend_bind_queries(Frontend *f, SourceModule *m) {
  (void)f, (void)m;
}

void frontend_bind(Frontend *f, SourceModule *m) {
  (void)f, (void)m;
}

void frontend_check(Frontend *f, SourceModule *m) {
  (void)f, (void)m;
}

void frontend_find_accessors(Frontend *f) {
  (void)f;
}

void frontend_held_types(Frontend *f) {
  (void)f;
}

unsigned frontend_operand_rules(Frontend *f) {
  (void)f;
  return 0;
}

int frontend_console_text_only(SourceModule *m) {
  (void)m;
  return 1;
}

int frontend_console_json(SourceModule *m) {
  (void)m;
  return 0;
}

/* Code of trees. */
uint32_t frontend_regexp_installer(Frontend *f, SourceModule *m) {
  (void)f;
  if (m->javascript_regexp) {
    refuse(m->path);
  }
  return UINT32_MAX;
}

static uint32_t emit(CodeBuffer *code, ZxFunction *fn, uint32_t op,
                     const uint32_t *args, size_t count) {
  append_instruction(code, fn, op, args, count, 1, fn->registers);
  return fn->registers++;
}

void frontend_lower_eval(Frontend *f, SourceModule *m) {
  (void)f;
  refuse(m->path);
}

/* Emit each literal call in source order, scanning line breaks only once. */
void frontend_lower(Frontend *f, SourceModule *m) {
  if (!m->tree->literal_print) {
    refuse(m->path);
  }
  ZxProgram *p = &f->runtime->program;
  uint32_t index = p->function_count++;
  p->functions = realloc(p->functions, p->function_count * sizeof *p->functions);
  if (!p->functions) {
    zx_error("out of memory");
  }
  p->functions[index] =
      (ZxFunction){.name = frontend_name(f, "<init>"), .module = m->index};
  p->modules[m->index].init = index;
  ZxFunction *fn = &p->functions[index];
  CodeBuffer code = {.line = 1};
  size_t offset = 0;
  for (const Node *stmt = m->tree->items->next; stmt; stmt = stmt->next) {
    const Node *print = stmt->a, *text = print->items;
    while (offset < print->start) {
      code.line += print->source->text[offset++] == '\n';
    }
    uint32_t call[2];
    call[0] = emit(&code, fn, ZX_OP_BUILTIN, &(uint32_t){ZX_BUILTIN_PRINT}, 1);
    uint32_t string = frontend_string(f, text->text, text->text_length);
    call[1] = emit(&code, fn, ZX_OP_STRING, &string, 1);
    emit(&code, fn, ZX_OP_CALL, call, 2);
  }
  code.line = 0;
  uint32_t value = emit(&code, fn, ZX_OP_UNDEFINED, NULL, 0);
  append_instruction(&code, fn, ZX_OP_RETURN, &value, 1, 0, 0);
}
#endif
