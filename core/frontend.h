#ifndef ZIRAN_FRONTEND_H
#define ZIRAN_FRONTEND_H
#include "source.h"
#include "scope_lookup.h"
#include "../../zx/numeric_views.h"
#include "string_api.h"

/* Frontend-only builtin numbers for host bindings lowered to instructions. */
#define ZX_BUILTIN_NATIVE_BINDING (ZX_BUILTIN_COUNT + 1)
#define ZX_BUILTIN_VALUE_SERVICE_BINDING (ZX_BUILTIN_COUNT + 2)

/* Immutable global value properties have no writable storage slot. */
enum { FRONTEND_GLOBAL_CONSTANT = -3 };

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

void frontend_web_globals(Frontend *, Scope *);
Node *frontend_html(Source *);
struct HtmlNode;
int frontend_html_document(const char *path);
Symbol *frontend_jsx_runtime(Frontend *);
int frontend_jsx_components(Frontend *);
Symbol *frontend_jsx_alias(Frontend *, const char *);
Symbol *frontend_jsx_form_event(Frontend *);
int frontend_jsx_text_control(const Node *element);
int frontend_jsx_event(const Node *attribute);
/* Warns once when the component's module says that it ignores the property. */
void frontend_jsx_ignored(Frontend *, const Node *element, const Node *attribute);
const char *frontend_html_head_url(const struct HtmlNode *, const char *tag,
                                   const char *rel);
char *frontend_html_path(Arena *, const char *url, const char *base);
void frontend_website(Frontend *);
void frontend_pack_website(Frontend *);
ZxProgram frontend_website_scripts(Arena *, ZxRuntime *);
ZxProgram frontend_script_image(Arena *, const ZxProgram *,
                                const unsigned char *selected);
SourceModule *frontend_import(Frontend *, SourceModule *from, const char *name);
const char *frontend_asset_path(Frontend *, Node *, const char *name);
int frontend_asset_require(Frontend *, Scope *, Node *);
SourceModule *frontend_script(Frontend *, const char *path, const char *source,
                              int classic);
const char *frontend_script_path(Frontend *, SourceModule *, Node *);
void frontend_script_call(Frontend *, SourceModule *, Node *);

SourceModule **frontend_package_imports(Frontend *, ZxRuntime *input);
void frontend_bind_package(Frontend *, uint32_t module, SourceModule *target);
const char *frontend_image_of(Frontend *, uint32_t module);
int frontend_shared_file(const Frontend *, uint32_t module);
void frontend_link_strings(ZxInstruction, uint32_t *map, uint32_t count, int relocate);
/* Returns 0 before it changes the program when that needs the library at parents_path.
 */
int frontend_link(Frontend *, int external_packages);
uint32_t graph_string(ZxRuntime *, struct FrontendStringPool *, const char *, size_t);
uint32_t frontend_string(Frontend *, const char *, size_t);
uint32_t frontend_units(Frontend *, const uint16_t *, size_t);
uint32_t frontend_name(Frontend *, const char *);
Scope *frontend_scope(Frontend *, Scope *, Node *);
Scope *frontend_field_scope(Frontend *, Scope *, Node *);
Symbol *frontend_declare(Frontend *, Scope *, const char *, Node *, int);
Symbol *frontend_resolve(Symbol *);
void frontend_declare_javascript(Frontend *, SourceModule *);
void frontend_declare_default(Frontend *, SourceModule *, Scope *, Node *);
void frontend_bind(Frontend *, SourceModule *);
void frontend_bind_queries(Frontend *, SourceModule *);
int frontend_javascript_source(const Source *);
int frontend_relative_script(const char *);
int frontend_javascript(SourceModule *);

/* The objects of modules need no Proxy constructor. */
enum { PROXY_MODULE_OBJECTS = 1, PROXY_ALL };

/* How a program uses the object of a module. The others are ordinary objects. */
enum {
  MODULE_OBJECT_UNUSED = 1,
  MODULE_OBJECT_USED,
  MODULE_OBJECT_AWAITED /* import() first lets the module run. */
};

/* The object of `import * as name` in ECMAScript code that DECLARATION names, whose
 * members are the live variables of the module. */
Node *frontend_module_object(const Node *declaration);
/* The alias of the export that MEMBER reads from such an object. */
Node *frontend_module_member(const Node *member);
/* Notes that module M needs the OBJECT itself. */
void frontend_use_module(SourceModule *m, Node *object);
/* Whether a call can leave out the object that it reads SYMBOL from. */
int frontend_ignores_receiver(Symbol *symbol);
int frontend_page_name(const Symbol *);
void frontend_check(Frontend *, SourceModule *);
/* Follows the check of every module: see checking/held_types.h. */
void frontend_held_types(Frontend *);
void frontend_find_accessors(Frontend *);
unsigned frontend_operand_rules(Frontend *);
void frontend_lower(Frontend *, SourceModule *);
void frontend_lower_eval(Frontend *, SourceModule *);
extern const char frontend_realm_names[];

/* The name of the variable for the object that has the variables of scripts. */
extern const char frontend_script_holder[], frontend_realm_holder[];
uint32_t frontend_regexp_installer(Frontend *, SourceModule *);
/* FUNCTION, or any code when it is UINT32_MAX, may reach a part PROTOTYPE_ of a parent.
 */
void frontend_ask_prototype(Frontend *, uint32_t function, int prototype);
/* Whether MODULE is Python, whose own runtime reflects on Python values only. */
int python_module(const SourceModule *module);

/* Python emits Reflect.apply with a real argument array. The engine can call
 * with a receiver directly, so this use alone needs no Reflect namespace. */
static inline int python_receiver_call(SourceModule *m, Node *member, Node *call) {
  if (!python_module(m) || !member || member->kind != N_GET ||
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

void frontend_declare_type_parameters(Frontend *, Scope *, Node *);
Type *frontend_type(Frontend *, Scope *, Node *);
Node *frontend_copy_type_syntax(Arena *, Node *);
Type *frontend_expand_application(Frontend *, Type *);
int frontend_same_application(Type *, Type *);

/* Erased assertions preserve the underlying JavaScript reference, including
 * its receiver for method calls and deletion. */
static inline Node *frontend_reference(Node *n) {
  while (n && (n->kind == N_NON_NULL || n->kind == N_CAST)) {
    n = n->a;
  }
  return n;
}

Type *frontend_call_receiver(Frontend *, Scope *, Node *);
Type *frontend_call_signatures(Frontend *, Node *, Type *);
Type *frontend_explicit_candidate(Frontend *, Scope *, Node *, Type *);
Type *frontend_instantiate_call(Frontend *, Scope *, Node *, Type *, Type *);
Type *frontend_literal(Frontend *, Node *, int);
/* The same for a literal in an expression, which a changeable place widens. */
Type *frontend_written_literal(Frontend *, Node *, int);
/* What a place that can change holds after a value of this type: `let a = "x"` is any
 * string. A literal type from an annotation or `as const` stays as it is. */
Type *frontend_widen(Frontend *, Type *);
Type *frontend_literal_candidates(Frontend *, Scope *, Node *);
/* MEMBER of OBJECT as an expression reads it: a member of an enum is a literal too. */
Type *frontend_member_value(Frontend *, Type *object, Type *member);
/* The type without the marks that let its literals widen. */
Type *frontend_kept(Frontend *, Type *);
char *frontend_map_string(const char *mapping, const char *text);
int frontend_declared_method(Frontend *, Scope *, Type *, const char *);
int frontend_has_instance_method(Type *);
int frontend_property_key(Type *);
int frontend_numeric_member_name(const char *);
int frontend_readonly_index(Type *, Node *);
const char *frontend_symbol_key(Frontend *, Node *);
Type *frontend_symbol_member(Frontend *, Type *, const char *);
Type *frontend_library_type(Frontend *, Scope *, Node *);
Type *frontend_instantiate_alias(Frontend *, Scope *, Symbol *, Node *);
Type *frontend_infer(Frontend *, Scope *, Node *);
Type *frontend_primitive(Frontend *, int);
Type *frontend_undefined(Frontend *);
Type *frontend_inferred_generator(Frontend *, Type *item, Type *end);
Type *frontend_promise(Frontend *, Type *element);
/* TYPE_PROMISE has a name only for the narrower PromiseLike interface. */
Type *frontend_promise_type(Frontend *, Type *element, int like);
Type *frontend_awaited(Frontend *, Type *value);
Type *frontend_collection(Frontend *, const char *, Type *, Type *);
/* What a collection made from an argument reads: PART gets each written pair or other
 * source with the types of its keys and values, which are NULL if it has none. */
typedef void EntryPart(void *, Node *at, Type *key, Type *value);
void frontend_entries(Frontend *, Scope *, Node *argument, int map, EntryPart *,
                      void *);
Type *frontend_promise_executor(Frontend *, Type *);
Type *frontend_resolvers(Frontend *, Type *);
Type *frontend_symbol_type(Frontend *, Symbol *);
#ifndef ZIRAN_WITHOUT_TREE
Type *frontend_infer_symbol(Frontend *, Symbol *);
#endif
Type *frontend_builtin_function(Frontend *, Node *);
Type *frontend_proxy_handler(Frontend *, Type *);
Type *frontend_object_member(Frontend *, Type *, const char *);
Type *frontend_primitive_member(Frontend *, Scope *, Type *, const char *);
const char *frontend_suggest_type(Scope *, const char *);
const char *frontend_suggest_binding(Scope *, const char *);
const char *frontend_suggest_namespace(Scope *, const char *);
const char *frontend_suggest_member(Frontend *, Type *, const char *);
Type *frontend_untyped_function(Frontend *);
Type *frontend_function_member(Frontend *, Type *, const char *);
Type *frontend_bound_function(Frontend *, Type *, size_t);
Type *frontend_arguments(Frontend *);
Type *frontend_disposal_method(Frontend *, int async);
Type *frontend_disposable(Frontend *, int async, int stack);
int frontend_disposal_key(Node *);
int frontend_stack_type(Type *);
int frontend_kind(Type *);
int frontend_empty_structure(Type *);
Type *frontend_element(Frontend *, Type *);
Type *frontend_dom_element(Frontend *, const char *);
Type *frontend_window_handler(Frontend *, const char *);
Type *frontend_webidl_member(Frontend *, Type *, const char *);
Type *frontend_from_element(Frontend *, Type *);
Type *frontend_iteration_element(Frontend *, Type *);
Type *frontend_iteration_element_at(Frontend *, Type *, Node *);
Type *frontend_async_iteration_element(Frontend *, Type *);
Type *frontend_iterator(Frontend *, Type *);
Type *frontend_error_options(Frontend *);
int frontend_readonly_array(Type *);
Type *frontend_template_strings(Frontend *);
Type *frontend_atomic_overload(Frontend *, Scope *, Node *, Type *);
Type *frontend_regexp(Frontend *);
Type *frontend_buffer_options(Frontend *);
int frontend_view_call(Node *, int *);
Type *frontend_bigint(Frontend *);
Type *frontend_locales_argument(Frontend *);
Type *frontend_view_type(Frontend *, int);
Type *frontend_backed_view(Frontend *, int, Type *);
Type *frontend_byte_codec(Frontend *, Node *, const char *);

enum ArrayArguments {
  ARRAY_INDICES,
  ARRAY_SEARCH,
  ARRAY_VISITOR,
  ARRAY_REDUCER,
  ARRAY_COMPARATOR,
  ARRAY_REPLACE,
  ARRAY_ITEMS,
  ARRAY_CONCAT,
  ARRAY_SPLICE
};

enum ArrayResult {
  ARRAY_COPY = 100,
  ARRAY_SELF,
  ARRAY_OPTIONAL,
  ARRAY_MAPPED,
  ARRAY_ACCUMULATOR,
  ARRAY_FLAT_MAPPED,
  ARRAY_FLAT,
  ARRAY_ITERATOR
};

typedef struct {
  const char *name;
  size_t min, max;
  enum ArrayArguments arguments;
  int result, mutates;
} ArrayMethod;

const ZxStringMethod *frontend_string_method(const char *);
Type *frontend_string_result(Frontend *, const ZxStringMethod *);
const ArrayMethod *frontend_array_method(const char *name);
Type *frontend_array_result(Frontend *, const ArrayMethod *, Type *, Type *, Type *,
                            Node *);
Type *frontend_union(Frontend *, Type *, Type *);
Type *frontend_logical_left(Frontend *, Type *, const char *);
int frontend_filters_keys(Node *, const char *);
int frontend_key_subset(Type *, Type *);
Type *frontend_intersection(Frontend *, Type *, Type *);
Type *frontend_write_index(Frontend *, Type *, Type *);
Type *frontend_mapped_value(Frontend *, Scope *, Node *, Type *);
Type *frontend_indexed(Frontend *, Type *, Type *);
Type *frontend_logical(Frontend *, Type *, Type *, Node *);
int frontend_builtin(Node *);
/* Whether CALL calls the global structuredClone. */
int frontend_clone_call(const Node *call);
int frontend_math_constant(Node *, double *value);
/* The operation of core/numeric.h that a call Math.name(...) stands for while the
 * program replaces no function of Math, or 0. */
int frontend_math_operation(const Node *call);
Type *frontend_index_type(Frontend *, Type *, size_t index);
Type *frontend_spread_member(Frontend *, Type *owner, Symbol *);
Type *frontend_rest_type(Frontend *, Type *, Node *pattern, size_t index);
void frontend_implicit_bindings(Node *pattern);
/* Whether a function whose end cannot be reached returns `never` and not `void`. */
int frontend_never_returns(const Node *function);
Type *frontend_tuple_member(Frontend *, Type *, Node *index);
void frontend_exports(Frontend *, SourceModule *);
#endif
