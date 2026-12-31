#ifndef ZIRAN_TREE_BUILTINS_H
#define ZIRAN_TREE_BUILTINS_H
#include "../../core/frontend.h"
#include "../../core/language.h"

/* Type-checking identities only. The methods lower through live members of
 * their compatibility module values, the others through their module's value. */
enum {
  FRONTEND_FROM_ENTRIES = ZX_BUILTIN_COUNT + 3,
  FRONTEND_IS,
  FRONTEND_HAS_OWN,
  FRONTEND_OBJECT_GROUP_BY,
  FRONTEND_OBJECT_DESCRIPTORS,
  FRONTEND_OBJECT_DEFINE_MANY,
  FRONTEND_OBJECT_SEAL,
  FRONTEND_OBJECT_FROZEN,
  FRONTEND_OBJECT_SEALED,
  FRONTEND_OBJECT_NAMES,
  FRONTEND_OBJECT_SYMBOLS,
  FRONTEND_REVOCABLE,
  FRONTEND_PROXY,
  FRONTEND_PROMISE,
  FRONTEND_PROMISE_RESOLVE,
  FRONTEND_PROMISE_REJECT,
  FRONTEND_PROMISE_WITH_RESOLVERS,
  FRONTEND_PROMISE_ALL,
  FRONTEND_PROMISE_ALL_SETTLED,
  FRONTEND_PROMISE_ANY,
  FRONTEND_PROMISE_RACE,
  FRONTEND_PROMISE_TRY,
  FRONTEND_ARRAY_FROM_ASYNC,
  FRONTEND_DISPOSABLE_STACK,
  FRONTEND_ASYNC_DISPOSABLE_STACK,
  FRONTEND_ITERATOR_FROM,
  FRONTEND_MAP_GROUP_BY,
  FRONTEND_DATE,
  FRONTEND_DATE_PARSE,
  FRONTEND_DATE_UTC,
  FRONTEND_REGEXP,
  FRONTEND_REGEXP_ESCAPE,
  FRONTEND_RUN_SCRIPT, /* runScript, which runs a text as a script of its own. */
  FRONTEND_SYMBOL_KEY_FOR
};

static inline int frontend_object_method(int id) {
  return id >= FRONTEND_FROM_ENTRIES && id <= FRONTEND_REVOCABLE;
}

void frontend_web_globals(Frontend *, Scope *);

/* Web globals are properties of the active document's Window. They share the
 * existing document ABI and have ordinary lexical shadowing. */
enum { FRONTEND_WINDOW_MEMBER = -4, FRONTEND_WINDOW_CONSTRUCTOR = -5 };

/* The Console type, binder and installer share one declaration. */
enum {
  CONSOLE_LOG,
  CONSOLE_INFO,
  CONSOLE_DEBUG,
  CONSOLE_WARN,
  CONSOLE_ERROR,
  CONSOLE_ASSERT,
  CONSOLE_CLEAR,
  CONSOLE_COUNT,
  CONSOLE_COUNT_RESET,
  CONSOLE_DIR,
  CONSOLE_DIRXML,
  CONSOLE_GROUP,
  CONSOLE_GROUP_COLLAPSED,
  CONSOLE_GROUP_END,
  CONSOLE_TABLE,
  CONSOLE_TIME,
  CONSOLE_TIME_END,
  CONSOLE_TIME_LOG,
  CONSOLE_TIME_STAMP,
  CONSOLE_TRACE,
  CONSOLE_METHODS
};

extern const char *const frontend_console_names[CONSOLE_METHODS];
int frontend_console_call(Node *);
int frontend_console_direct(SourceModule *, Node *);
int frontend_console_text_only(SourceModule *);
int frontend_console_json(SourceModule *);

/* Follows the check of every module: see checking/held_types.h. */
void frontend_held_types(Frontend *);
void frontend_find_accessors(Frontend *);
unsigned frontend_operand_rules(Frontend *);

/* A frontend that guarantees a real argument array can call with a receiver
 * directly, so this use alone needs no Reflect namespace. */
static inline int python_receiver_call(SourceModule *m, Node *member, Node *call) {
  if (!m->language || !m->language->apply_array || !member || member->kind != N_GET ||
      strcmp(member->text, "apply") || !call || call->kind != N_CALL ||
      call->a != member || (call->flags & F_CONSTRUCT) ||
      ((call->flags | member->flags) & F_OPTIONAL)) {
    return 0;
  }
  int count = 0;
  for (Node *arg = call->items; arg; arg = arg->next) {
    if (arg->flags & F_SPREAD) {
      return 0;
    }
    count++;
  }
  return count == 3;
}

/* Erased assertions preserve the underlying JavaScript reference, including
 * its receiver for method calls and deletion. */
static inline Node *frontend_reference(Node *n) {
  while (n && (n->kind == N_NON_NULL || n->kind == N_CAST)) {
    n = n->a;
  }
  return n;
}

Symbol *frontend_jsx_runtime(Frontend *);
Symbol *frontend_jsx_interface(Frontend *, Node *, const char *);
Type *frontend_jsx_element_type(Frontend *, Node *);
int frontend_jsx_components(Frontend *);
Symbol *frontend_jsx_alias(Frontend *, const char *);
Symbol *frontend_jsx_form_event(Frontend *);
int frontend_jsx_text_control(const Node *element);
int frontend_jsx_event(const Node *attribute);
/* Warns once when the component's module says that it ignores the property. */
void frontend_jsx_ignored(Frontend *, const Node *element, const Node *attribute);

#endif
