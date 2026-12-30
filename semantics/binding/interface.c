#include "../../core/frontend.h"
#include <stdlib.h>
#include <string.h>

/* What every language needs of types and modules, also without the checker. */
Type *frontend_primitive(Frontend *f, int kind) {
  Type *t = source_alloc(&f->arena, sizeof *t);
  t->kind = kind;
  return t;
}

Type *frontend_undefined(Frontend *f) {
  Type *t = frontend_primitive(f, ZX_VOID);
  t->name = "undefined";
  return t;
}

int frontend_kind(Type *t) {
  if (!t) {
    return TYPE_UNKNOWN;
  }
  if (t->kind == TYPE_ELEMENT) {
    return ZX_OBJECT;
  }
  /* Iterable is a protocol. Its runtime value can be an array, a string
   * or an object providing an iterator, so it has no single ZX tag. */
  if (t->kind == ZX_OBJECT && t->name && !strcmp(t->name, "Iterable") && t->result) {
    return TYPE_UNKNOWN;
  }
  if (t->kind == TYPE_UNION) {
    int a = frontend_kind(t->element), b = frontend_kind(t->result);
    return a == b ? a : TYPE_UNKNOWN;
  }
  if (t->kind == TYPE_LITERAL) {
    return t->element->kind;
  }
  return t->kind > ZX_NULL ? TYPE_UNKNOWN : t->kind;
}

int frontend_javascript_source(const Source *source) {
  const char *extension = strrchr(source->path, '.');
  return extension && (!strcmp(extension, ".js") || !strcmp(extension, ".mjs") ||
                       !strcmp(extension, ".jsx") || !strcmp(extension, ".py"));
}

int frontend_javascript(SourceModule *module) {
  return frontend_javascript_source(&module->source);
}

int python_module(const SourceModule *module) {
  const char *extension = strrchr(module->source.path, '.');
  return extension && !strcmp(extension, ".py");
}

void frontend_ask_prototype(Frontend *f, uint32_t function, int prototype) {
  SourcePrototypeDemand *known = f->prototype_demands;
  if (known && known->function == function && known->prototype == prototype) {
    return;
  }
  SourcePrototypeDemand *demand = source_alloc(&f->arena, sizeof *demand);
  *demand = (SourcePrototypeDemand){function, prototype, known};
  f->prototype_demands = demand;
}

void frontend_exports(Frontend *f, SourceModule *m) {
  ZxModule *module = &f->runtime->program.modules[m->index];
  for (Symbol *s = m->scope->symbols; s; s = s->next) {
    if (s->is_type) {
      continue;
    }
    Node *n = s->declaration;
    int exported = n->flags & F_EXPORT;
    if (n->kind == N_EXPORT) {
      exported = 1;
    }
    if ((n->flags & F_DEFAULT) && strcmp(s->name, "default")) {
      exported = 0;
    }
    if (!exported) {
      continue;
    }
    Symbol *target = frontend_resolve(s);
    uint32_t slot = target->slot;
    if (target->module != m) {
      if (!m->script || !target->module || !target->module->script) {
        source_error(n->source, n->start,
                     "export aliases must refer to local bindings");
      }
      // The document linker exposes the imported live binding in this slot.
      s->module = m;
      s->slot = slot = module->slots++;
    }
    Type *type = frontend_symbol_type(f, target);
    int kind = frontend_kind(type);
    module->exports =
        realloc(module->exports, (module->export_count + 1) * sizeof *module->exports);
    if (!module->exports) {
      zx_error("out of memory");
    }
    module->exports[module->export_count++] =
        (ZxExport){frontend_name(f, s->name), slot, kind, UINT32_MAX};
  }
}
