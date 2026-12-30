#ifndef ZIRAN_PARSER_H
#define ZIRAN_PARSER_H
#include "../../core/source.h"
#include <string.h>

/* The same ZX operation identifies numeric constants and emitted expressions. */
static inline int binary_id(const char *op) {
  static const char *const ops[] = {
      "+",  "-", "*", "/", "%",  "**", "===", "!==", "<",  "<=", ">",
      ">=", "&", "|", "^", "<<", ">>", ">>>", "in",  "==", "!="};
  for (size_t i = 0; i < sizeof ops / sizeof *ops; i++) {
    if (!strcmp(op, ops[i])) {
      return i;
    }
  }
  return -1;
}

typedef struct {
  Lexer lex;
  struct CoverInitializer *cover_initializers;
  unsigned depth, for_head_depth, unit;
  size_t missing_expression;
  int ambient, class_depth, derived, computed_name, namespace_body, namespace_receiver,
      enum_initializer, async_body, class_field;

  enum { PARAM_NORMAL, PARAM_ASYNC, PARAM_ASYNC_ARROW } async_parameters;

  enum { THIS_TYPE_NORMAL, THIS_TYPE_INTERFACE, THIS_TYPE_INVALID } this_type_context;

  unsigned function_depth;
  int website, script_literal, syntax_error, in_with;
  Node *labels, *generator;

  enum { YIELD_BODY, YIELD_PARAMETER, YIELD_FIELD } yield_scope;

  Node *local_classes, *constructor, *home;
  size_t branch_start; /* Where the first branch of the last conditional starts. */
  int unconstructed;   /* Nothing constructs this body: new.target is undefined. */
  Node *script_paths;  /* Requests for the scripts that texts name. */
  Node *text_imports;  /* What texts import when a program evaluates them. */
  int computed_import;
  Node *import_meta; /* The first use of import.meta. */
  Node *module_body, *synthetic_imports, *json_members, *import_attributes;
  int json_typed; /* The last module request names its type: "json". */
  Node *strict_identifiers, *global_augmentations, *top_level_await_using,
      *top_level_await;
  struct PrivateSlot *private_slots;
  /* Early-error context: module strictness, the statement stack for
   * top-level-only declarations, single-statement bodies and static
   * blocks with their own reserved words. */
  int strict, strict_directive, octal_directive, private_operand, function_block,
      module, pending_single, single_statement, static_block, nested_statement;
  unsigned statement_depth, loop_depth, switch_depth, jump_depth;
} Parser;

int typescript_predefined_type(const char *);
Node *parse_class_factory(Node *);
Node *parse_class_receiver(Node *);
void parse_infer_class_name(Node *left, Node *rhs);
int parse_assignment_operator(const char *);
int parse_precedence(const char *);
void parse_resolution_mode(Parser *, const char *);
Node *parse_expression(Parser *, int);
Node *parse_statement(Parser *);
int parse_directive(Parser *, Node *);
Node *parse_script_literal(Parser *);
Node *parse_function_literal(Source *, Node *parameters, unsigned flags);
Node *parse_type(Parser *);

typedef enum { BIND_VARIABLE, BIND_PARAMETER, BIND_FIELD } BindingContext;

static inline void check_js_annotation(Lexer *l) {
  if (l->js_mode) {
    source_syntax_diagnostic(
        l->source, l->token.start,
        "TS8010: Type annotations can only be used in TypeScript files.");
  }
}

Node *parse_binding_type(Parser *, BindingContext);
Node *parse_heritage_type(Parser *);
Node *parse_assertion_type(Parser *);
Node *parse_declaration_parameters(Parser *);
Node *parse_type_parameters(Parser *);
Node *parse_parameters(Parser *, int allow_rest);
Node *parse_constructor_parameters(Parser *);
Node *parse_pattern(Parser *);
Node *parse_jsx(Parser *);
const char *parse_name(Parser *);
int parse_keyword(Lexer *);
void parse_binding_name(Parser *);
void parse_strict_identifier(Parser *);
void parse_reserved(Parser *, const char *name, size_t at);
const char *parse_property_name(Parser *);
void parse_check_literal(Parser *);
void parse_semicolon(Parser *);
void parse_expected(Parser *, const char *);
void parse_pair_computed_accessors(Node *getter, Node *setter);
void parse_member_name(Parser *, Node *, int type_member);
int parse_pattern_signature(Lexer);
void signature_parameters(Node *, int function_type);
void parse_check_accessor(Node *fn, size_t name_start, int setter);
void parse_append(Node **, Node **, Node *);
#endif
