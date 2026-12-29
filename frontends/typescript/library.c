#include "../../core/frontend.h"
#include "parser.h"
#include <string.h>

/* Declaration data only. A name in this table never creates a runtime value.
   Parse a referenced declaration once per compilation, in a scope isolated
   from user-defined names. Keep the syntax tree while resolving its members
   so recursive interfaces share the same Type. */
static const struct {
  const char *name;

  enum { LIBRARY_RECORD, LIBRARY_UNITS, LIBRARY_ALIAS } kind;

  const char *text;
} declarations[] = {

#include "library.inc"
    {NULL, 0, NULL},
#include "dom.inc"
};

static Type *plural_units(Frontend *f, Node *usage, Type *units) {
  if (units->kind == TYPE_UNION) {
    return frontend_union(f, plural_units(f, usage, units->element),
                          plural_units(f, usage, units->result));
  }
  static const char *const names[] = {
      "year",   "month",  "week",        "day",         "hour",
      "minute", "second", "millisecond", "microsecond", "nanosecond"};
  if (units->kind == TYPE_LITERAL && units->element->kind == ZX_STRING) {
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
      if (!strcmp(units->name, names[i])) {
        Type *plural = frontend_primitive(f, TYPE_LITERAL);
        plural->element = units->element;
        size_t size = strlen(names[i]) + 2;
        char *name = source_alloc(&f->arena, size);
        snprintf(name, size, "%ss", names[i]);
        plural->name = name;
        return plural;
      }
    }
  }
  source_error(usage->source, usage->start,
               "TS2344: expected a Temporal date or time unit");
}

static Type *library_declaration(Frontend *f, Scope *scope, Symbol *symbol,
                                 Node *usage) {
  Node *decl = symbol->declaration;
  if (decl->kind == N_TYPE && decl->type_parameters) {
    return frontend_instantiate_alias(f, scope, symbol, usage);
  }
  if (usage->items) {
    source_error(usage->source, usage->start, "TS2315: type %s is not generic",
                 usage->text);
  }
  return decl->kind == N_TYPE ? frontend_symbol_type(f, symbol)
                              : frontend_type(f, f->library, decl);
}

Type *frontend_library_type(Frontend *f, Scope *scope, Node *usage) {
  const char *name = usage->text;
  if (!f->library) {
    f->library = frontend_scope(f, NULL, NULL);
  }
  if (!strncmp(name, "__lib.", 6) && scope != f->library &&
      (!scope || scope->parent != f->library)) {
    return NULL;
  }
  /* The generated default context omits members dependent on This and
   * Value. Give explicitly specialized contexts their own type scope. */
  int method_context = usage->items && !strcmp(name, "ClassMethodDecoratorContext");
  Symbol *cached = method_context ? NULL : frontend_find(f->library, name, 1);
  if (cached) {
    return library_declaration(f, scope, cached, usage);
  }
  for (size_t i = 0; i < sizeof declarations / sizeof *declarations; i++) {
    /* The sentinel separates standard declarations from lib.dom. */
    if (!declarations[i].name) {
      if (f->exclude_dom) {
        break;
      }
      continue;
    }
    if (strcmp(name, declarations[i].name)) {
      continue;
    }
    Scope *environment = f->library;
    const char *text = declarations[i].text;
    if (method_context) {
      Node *value = usage->items->next;
      if (value && value->next) {
        source_error(usage->source, usage->start,
                     "TS2707: ClassMethodDecoratorContext requires between 0 and 2 "
                     "type arguments.");
      }
      environment = frontend_scope(f, f->library, NULL);
      frontend_declare(f, environment, "This", usage, 1)->type =
          frontend_type(f, scope, usage->items);
      frontend_declare(f, environment, "Value", usage, 1)->type =
          value ? frontend_type(f, scope, value) : frontend_primitive(f, TYPE_ANY);
      text = "{ readonly kind: \"method\"; readonly name: string | symbol; readonly "
             "static: boolean;"
             " readonly private: boolean; readonly access: { has: (object: This) => "
             "boolean; get: (object: This) => Value };"
             " addInitializer: (initializer: (this: This) => void) => void; readonly "
             "metadata: DecoratorMetadataObject; }";
    } else if (declarations[i].kind == LIBRARY_UNITS) {
      if (!usage->items || usage->items->next) {
        source_error(usage->source, usage->start,
                     "TS2314: %s requires one type argument", name);
      }
      Type *units = frontend_type(f, scope, usage->items);
      environment = frontend_scope(f, f->library, NULL);
      frontend_declare(f, environment, "Units", usage, 1)->type = units;
      frontend_declare(f, environment, "PluralUnits", usage, 1)->type =
          plural_units(f, usage, units);
    } else if (usage->items && declarations[i].kind != LIBRARY_ALIAS) {
      source_error(usage->source, usage->start, "TS2315: type %s is not generic", name);
    }
    Source *source = source_alloc(&f->arena, sizeof *source);
    source->arena = &f->arena;
    source->path = declarations[i].name;
    source->text = text;
    source->length = strlen(source->text);
    Parser parser = {.lex = {.source = source}};
    lex_next(&parser.lex);
    /* Cache the declaration, never one caller's instantiated result.
     * The ordinary alias checker handles defaults, arity and recursive edges. */
    Node *parameters =
        declarations[i].kind == LIBRARY_ALIAS ? parse_type_parameters(&parser) : NULL;
    Node *syntax = parse_type(&parser);
    if (parser.lex.token.kind != TOK_END) {
      source_error(source, parser.lex.token.start, "invalid library declaration");
    }
    if (declarations[i].kind == LIBRARY_ALIAS) {
      Node *alias = source_node(source, N_TYPE, 0);
      alias->text = name;
      alias->type_parameters = parameters;
      alias->annotation = syntax;
      Symbol *symbol = frontend_declare(f, environment, name, alias, 1);
      return library_declaration(f, scope, symbol, usage);
    }
    if (environment == f->library) {
      frontend_declare(f, environment, name, syntax, 1);
    }
    Type *type = frontend_type(f, environment, syntax);
    if (environment == f->library && type->kind == ZX_OBJECT &&
        strncmp(name, "__lib.", 6)) {
      type->library_name = declarations[i].name;
    }
    return type;
  }
  return NULL;
}
