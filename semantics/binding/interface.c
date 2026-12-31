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

/* Direct emitters and binary imports supply completed types. Resolve aliases
 * here so exporting those values does not require the tree checker. */
Type *frontend_symbol_type(Frontend *f, Symbol *s) {
  s = frontend_resolve(s);
  if (!s) {
    return frontend_primitive(f, TYPE_UNKNOWN);
  }
  if (s->builtin == FRONTEND_GLOBAL_CONSTANT) {
    return !strcmp(s->name, "undefined") ? frontend_undefined(f)
                                         : frontend_primitive(f, ZX_NUMBER);
  }
  if (s->type) {
    return s->type;
  }
#ifdef ZIRAN_WITHOUT_TREE
  zx_error("%s: this compiler has no TypeScript support",
           s->module ? s->module->path : s->name);
#else
  return frontend_infer_symbol(f, s);
#endif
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

Node *frontend_module_object(const Node *declaration) {
  Node *object = declaration && declaration->kind == N_BIND ? declaration->b : NULL;
  return object && object->kind == N_OBJECT && object->symbol &&
                 object->symbol->module_object
             ? object
             : NULL;
}

Node *frontend_module_member(const Node *member) {
  if (member->kind != N_GET || (member->flags & F_OPTIONAL) ||
      member->a->kind != N_NAME || !member->a->symbol) {
    return NULL;
  }
  Node *object =
      frontend_module_object(frontend_resolve(member->a->symbol)->declaration);
  for (Node *item = object ? object->items : NULL; item; item = item->next) {
    if (!strcmp(item->text, member->text)) {
      return item->a;
    }
  }
  return NULL;
}

void frontend_use_module(SourceModule *m, Node *object) {
  m->required_libraries[LIBRARY_PROXY] |= PROXY_MODULE_OBJECTS;
  object->symbol->module_object = MODULE_OBJECT_USED;
  object->symbol->namespace_module->namespace_used = 1;
}

/* A nested function counts too, although it has its own `this`. */
static int reads_receiver(const Node *tree) {
  for (const Node *n = tree; n; n = n->next) {
    if ((n->kind == N_NAME && (!strcmp(n->text, "this") || !strcmp(n->text, "eval"))) ||
        reads_receiver(n->a) || reads_receiver(n->b) || reads_receiver(n->c) ||
        reads_receiver(n->d) || reads_receiver(n->items)) {
      return 1;
    }
  }
  return 0;
}

int frontend_ignores_receiver(Symbol *symbol) {
  if (!symbol->receiver) {
    const Node *decl = symbol->declaration, *fn = decl;
    if (decl && decl->kind == N_BIND && (decl->flags & F_CONST)) {
      fn = decl->b;
    }
    int plain = fn && fn->kind == N_FUNCTION && !reads_receiver(fn->a) &&
                !reads_receiver(fn->items);
    symbol->receiver = plain ? 1 : 2;
  }
  return symbol->receiver == 1;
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
    Symbol *target = s->export_slot ? s->export_slot : frontend_resolve(s);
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
