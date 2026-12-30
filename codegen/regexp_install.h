#ifndef ZIRAN_REGEXP_INSTALL_H
#define ZIRAN_REGEXP_INSTALL_H
#include "emit.h"
#include "../core/frontend.h"
#include "../core/regexp.h"
#include "../../zx/opcodes.h"

/* Whether MODULE starts before every other one with patterns, or by itself. */
static inline int installs_regexp(Frontend *frontend, SourceModule *module) {
  if (module->linked_target || module->script_entry || module->dynamic_target) {
    return 1;
  }
  for (SourceModule *other = frontend->modules; other; other = other->next) {
    if (other->javascript_regexp && other->index < module->index) {
      return 0;
    }
  }
  return 1;
}

/* Both a standalone C initializer and an inline tree initializer emit the
 * same calls. The linker can discard each unused part independently. */
static inline void emit_regexp_installers(Frontend *f, SourceModule *m,
                                          CodeBuffer *code, uint32_t index,
                                          uint32_t *registers) {
  SourceModule *library = m->javascript_regexp;
  ZxFunction *fn = &f->runtime->program.functions[index];
  for (size_t i = 0; i <= REGEXP_INSTALLERS; i++) {
    const char *name = i ? regexp_installers[i - 1].name : "installRegExp";
    Symbol *symbol = frontend_find(library->scope, name, 0);
    if (!symbol) {
      source_error(&m->source, 0, "no linked ECMAScript adapter has '%s'", name);
    }
    uint32_t first = fn->length;
    uint32_t args[] = {library->index, symbol->slot};
    uint32_t callee = (*registers)++;
    append_instruction(code, fn, ZX_OP_GLOBAL_GET, args, 2, 1, callee);
    append_instruction(code, fn, ZX_OP_CALL, &callee, 1, 1, (*registers)++);
    SourceInitializer *span = source_alloc(&f->arena, sizeof *span);
    *span = (SourceInitializer){.function = index,
                                .first = first,
                                .end = fn->length,
                                .slot = UINT32_MAX,
                                .demanded_function = UINT32_MAX,
                                .regexp_parts =
                                    i ? regexp_installers[i - 1].parts : REGEXP_BASE,
                                .next = m->initializers};
    m->initializers = span;
  }
}
#endif
