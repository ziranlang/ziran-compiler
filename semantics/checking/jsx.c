#include "check.h"
#include "../../driver/packages/packages.h"
#include <stdio.h>
#include <string.h>

/* A classic JSX pragma selects the namespace on the leftmost identifier
 * of the factory. Only leading block comments can contain this directive. */
static const char *jsx_factory(Source *source) {
  if (!source->jsx_factory) {
    const char *p = source->text;
    source->jsx_factory = "";
    while (p && *p) {
      p += strspn(p, " \t\r\n");
      if (!strncmp(p, "//", 2)) {
        p += strcspn(p, "\r\n");
        continue;
      }
      if (strncmp(p, "/*", 2)) {
        break;
      }
      const char *end = strstr(p + 2, "*/");
      if (!end) {
        break;
      }
      for (p += 2; p < end; p++) {
        if (strncmp(p, "@jsx", 4) || !strchr(" \t", p[4])) {
          continue;
        }
        p += 4;
        p += strspn(p, " \t");
        size_t len = strcspn(p, ". \t\r\n*");
        if (len) {
          source->jsx_factory = source_text(source->arena, p, len);
        }
        break;
      }
      p = end + 2;
    }
  }
  return source->jsx_factory;
}

/* A renderer can augment the global JSX namespace from an imported module.
 * The binder keeps those declarations in the module's parent scope, separate
 * from private JSX interfaces that must not leak into other files. */
Symbol *frontend_jsx_interface(Frontend *f, Node *n, const char *name) {
  const char *factory = f->arena.jsx_preserve ? jsx_factory(n->source) : "";
  if (*factory) {
    size_t size = strlen(factory) + strlen(name) + 2;
    char *qualified = source_alloc(&f->arena, size);
    snprintf(qualified, size, "%s.%s", factory, name);
    Symbol *symbol = frontend_find(n->scope, qualified, 1);
    if (symbol) {
      return frontend_resolve(symbol);
    }
  }
  Symbol *local = frontend_find(n->scope, name, 1);
  if (local) {
    return local;
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    Scope *globals = m->scope ? m->scope->parent : NULL;
    if (globals && globals != f->builtins && globals->owner == m->tree) {
      Symbol *symbol = frontend_find(globals, name, 1);
      if (symbol && symbol->scope == globals) {
        return symbol;
      }
    }
  }
  return NULL;
}

Type *frontend_jsx_element_type(Frontend *f, Node *n) {
  if (f->arena.jsx_preserve) {
    Symbol *element = frontend_jsx_interface(f, n, "JSX.Element");
    if (element) {
      return frontend_symbol_type(f, element);
    }
  }
  return frontend_primitive(f, TYPE_ELEMENT);
}

static Symbol *jsx_export(SourceModule *module, const char *name) {
  Symbol *symbol = module->scope ? frontend_find(module->scope, name, 1) : NULL;
  return symbol && symbol->scope == module->scope && symbol->declaration &&
                 (symbol->declaration->flags & F_EXPORT)
             ? symbol
             : NULL;
}

static const char *jsx_marker(Symbol *symbol) {
  Node *type = symbol ? symbol->declaration->annotation : NULL;
  return type && type->kind == N_TYPE_LITERAL && type->flags == TOK_STRING ? type->text
                                                                           : NULL;
}

static Symbol *preserved_jsx(SourceModule *module) {
  Symbol *symbol = jsx_export(module, "JSXRuntime");
  const char *mode = jsx_marker(symbol);
  return mode && !strcmp(mode, "preserve") ? symbol : NULL;
}

/* Resolve the same event types and element semantics when a component is
 * checked on its own. The project declaration never initializes a renderer. */
static Symbol *project_renderer(Frontend *f) {
  const char *root = package_import_root(f);
  /* A package checkout may have only its package manifest, which names no renderer. */
  if (!root || !package_exists(package_path(&f->arena, root, PACKAGE_MANIFEST))) {
    return NULL;
  }
  ZxValue jsx = package_map(f->runtime, &f->arena, root, "jsx");
  ZxValue renderer = package_field(f->runtime, jsx, "renderer");
  if (renderer.type == ZX_VOID) {
    return NULL;
  }
  const char *name = package_string(f->runtime, &f->arena, renderer, "jsx.renderer");
  const char *path = package_resolve(f, name, PACKAGE_TYPES);
  SourceModule *module = frontend_load_path(f, path, 0);
  Symbol *symbol = preserved_jsx(module);
  if (!symbol) {
    zx_error("[jsx] renderer %s must export type JSXRuntime = \"preserve\"", name);
  }
  return symbol;
}

/* Without project configuration only value imports can select a renderer.
 * Resolve once for both the checker and lowering, even for a native ZX view. */
Symbol *frontend_jsx_runtime(Frontend *f) {
  if (f->jsx_resolved) {
    return f->jsx_renderer;
  }
  Symbol *configured = project_renderer(f);
  Symbol *renderer = configured;
  for (SourceModule *m = f->modules; m; m = m->next) {
    Symbol *symbol = m->index >= 0 ? preserved_jsx(m) : NULL;
    if (symbol) {
      if (configured && symbol != configured) {
        source_error(&m->source, 0,
                     "renderer conflicts with [jsx] renderer in ziran.toml");
      }
      renderer = symbol;
      if (!configured) {
        break;
      }
    }
  }
  f->jsx_renderer = renderer;
  f->jsx_resolved = 1;
  return renderer;
}

/* The export of a native renderer that mounts an app. A source declares its name
 * as a literal type, and an image carries the same type without its syntax. */
static const char *jsx_root(SourceModule *module) {
  Symbol *symbol = jsx_export(module, "JSXRoot");
  if (!symbol && module->type_exports) {
    symbol = frontend_find(module->type_exports, "JSXRoot", 1);
  }
  if (!symbol) {
    return NULL;
  }
  const char *name = jsx_marker(symbol);
  return name                                                 ? name
         : symbol->type && symbol->type->kind == TYPE_LITERAL ? symbol->type->name
                                                              : NULL;
}

static int imports_name(SourceModule *m, const char *path, const char *name) {
  for (Node *n = m->tree ? m->tree->items : NULL; n; n = n->next) {
    if (n->kind != N_IMPORT || !n->a || !n->a->text || strcmp(n->a->text, path) ||
        (n->flags & F_TYPE_ONLY)) {
      continue;
    }
    for (Node *b = n->items; b; b = b->next) {
      if (!(b->flags & F_TYPE_ONLY) && b->text && !strcmp(b->text, name)) {
        return 1;
      }
    }
  }
  return 0;
}

/* A program that mounts through such a root renders every component inside it.
 * There a component tag makes an element, as in React: the renderer gives each
 * component its own state and calls it where it is placed. Intrinsic elements
 * keep their native ZX meaning. */
int frontend_jsx_components(Frontend *f) {
  if (!f->jsx_components) {
    int found = frontend_jsx_runtime(f) != NULL;
    for (SourceModule *m = f->modules; m && !found; m = m->next) {
      const char *root = m->index >= 0 ? jsx_root(m) : NULL;
      for (SourceModule *user = root ? f->modules : NULL; user && !found;
           user = user->next) {
        found = user->index >= 0 && imports_name(user, m->path, root);
      }
    }
    f->jsx_components = found ? 1 : -1;
  }
  return f->jsx_components > 0;
}

typedef struct JsxIgnored {
  struct JsxIgnored *next;
  const SourceModule *module;
  const char *component, *property;
} JsxIgnored;

static int names_text(Frontend *f, Type *type, const char *text) {
  type = type ? frontend_expand_application(f, type) : NULL;
  return type &&
         (type->kind == TYPE_UNION
              ? names_text(f, type->element, text) || names_text(f, type->result, text)
              : type->kind == TYPE_LITERAL && type->name && !strcmp(type->name, text));
}

/* A component library lists what its components accept without effect in the exported
 * type JSXIgnored: the names of the properties, by component. A component can also be a
 * member of the library or of one of its values, such as <Animated.View>. */
void frontend_jsx_ignored(Frontend *f, const Node *element, const Node *attribute) {
  const Node *member = element->b && element->b->kind == N_GET ? element->b : NULL;
  if (element->b && (!member || member->a->kind != N_NAME)) {
    return;
  }
  Symbol *symbol = frontend_resolve(
      frontend_find(element->scope, member ? member->a->text : element->text, 0));
  /* A star import is also an object whose fields name the exports. */
  Node *star = member && symbol && symbol->declaration ? symbol->declaration->b : NULL;
  for (Node *p = star && star->kind == N_OBJECT ? star->items : NULL; p; p = p->next) {
    if (p->text && !strcmp(p->text, member->text) && p->a && p->a->kind == N_NAME) {
      symbol = frontend_resolve(frontend_find(symbol->scope, p->a->text, 0));
      break;
    }
  }
  SourceModule *m = symbol ? f->modules : NULL;
  while (m && m->scope != symbol->scope) {
    m = m->next;
  }
  if (!m) {
    return;
  }
  const char *component = member ? member->text : symbol->name;
  Symbol *list = jsx_export(m, "JSXIgnored");
  if (!list && m->type_exports) {
    list = frontend_find(m->type_exports, "JSXIgnored", 1);
  }
  if (!list ||
      !names_text(f, check_property(f, frontend_symbol_type(f, list), component),
                  attribute->text)) {
    return;
  }
  for (JsxIgnored *known = f->jsx_ignored; known; known = known->next) {
    if (known->module == m && !strcmp(known->component, component) &&
        !strcmp(known->property, attribute->text)) {
      return;
    }
  }
  JsxIgnored *known = source_alloc(&f->arena, sizeof *known);
  *known = (JsxIgnored){f->jsx_ignored, m, component, attribute->text};
  f->jsx_ignored = known;
  char message[256];
  snprintf(message, sizeof message, "%s has no effect on %s yet", attribute->text,
           component);
  source_warning(attribute->source, attribute->start, message);
}

/* A view library that adapts intrinsic form events exports JSXFormEvent. Its
 * adapter delivers that object to onSubmit and to text onChange handlers. */
Symbol *frontend_jsx_form_event(Frontend *f) {
  for (SourceModule *m = f->modules; m; m = m->next) {
    Symbol *symbol = m->index >= 0 ? jsx_export(m, "JSXFormEvent") : NULL;
    if (symbol) {
      return symbol;
    }
  }
  return NULL;
}

/* A text input or textarea, as opposed to a choice or range control. */
int frontend_jsx_text_control(const Node *element) {
  if (!strcmp(element->text, "textarea")) {
    return 1;
  }
  if (strcmp(element->text, "input")) {
    return 0;
  }
  for (const Node *a = element->items; a; a = a->next) {
    if (!(a->flags & F_SPREAD) && !strcmp(a->text, "type") && a->a->kind == N_STRING &&
        (!strcmp(a->a->text, "checkbox") || !strcmp(a->a->text, "radio") ||
         !strcmp(a->a->text, "range"))) {
      return 0;
    }
  }
  return 1;
}

/* A JSX library may expose qualified public types alongside its named imports. */
Symbol *frontend_jsx_alias(Frontend *f, const char *name) {
  const char *dot = strchr(name, '.');
  for (SourceModule *m = f->modules; dot && m; m = m->next) {
    const char *prefix = jsx_marker(jsx_export(m, "JSXNamespace"));
    if (prefix && strlen(prefix) == (size_t)(dot - name) &&
        !strncmp(name, prefix, dot - name)) {
      return jsx_export(m, dot + 1);
    }
  }
  return NULL;
}

/* HTML handlers have already been identified by the document parser. The
 * remaining attributes are data, even when their names start with "on". */
int frontend_jsx_event(const Node *attribute) {
  return !strncmp(attribute->text, "on", 2) &&
         !frontend_html_document(attribute->source->path);
}
