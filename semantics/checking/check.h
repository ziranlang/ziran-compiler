#ifndef ZIRAN_CHECK_H
#define ZIRAN_CHECK_H
#include "../binding/tree_builtins.h"
typedef struct Narrow Narrow;
typedef struct CheckLabel CheckLabel;
typedef struct LoopVariable LoopVariable; /* See loop_types.h. */

typedef struct {
  Type *item, *end;
} GeneratorTypes;

struct Narrow {
  Node *expression;
  Type *type;
  Narrow *next;
  int assigned, written;
  uint32_t since; /* The flow clock when the value had this type. */
  uint32_t span;  /* Facts since the last lookup table, including this one. */
  Scope *execution;
  const void *start; /* What the expression starts with: see place_start. */
};

struct CheckLabel {
  const char *name;
  int loopish, exits;
  struct BreakTarget *breaks, *repeats;
  LoopVariable *variables;
  CheckLabel *next;
};

typedef struct BreakTarget {
  int reached, collect;
  Narrow *entry, *flow;
} BreakTarget;

typedef struct {
  Node *function;
  Type *context;
  BreakTarget exits;
} Invocation;

/* A loop that writes a variable declared before it without a type. */
typedef struct LoopWrite {
  Node *loop;
  Symbol *symbol;
  struct LoopWrite *next;
} LoopWrite;

typedef struct FunctionMember {
  Node *function, *target, *value;
  struct FunctionMember *next;
} FunctionMember;

/* The flow around an optional chain whose links narrowed their receivers. */
typedef struct {
  int entered;
  Narrow *before, *flow;
} OptionalChain;

typedef struct Check Check;

/* A block whose function declarations wait until its other statements are checked. */
typedef struct DeferredBlock {
  struct DeferredBlock *outer;
  Check *declarations;
  Scope *scope;
} DeferredBlock;

struct Check {
  Frontend *frontend;
  Scope *scope;
  DeferredBlock *deferred;
  Narrow *flow;
  OptionalChain *chain;
  Scope *execution; /* Outermost scope of this synchronous execution. */
  Invocation *invocation;
  struct FlowWrite *writes;
  size_t repeated; /* Where the innermost loop or try around a write starts. */
  int alias_depth; /* Conditional aliases are followed up to five levels. */
  int leaves;      /* The value of an expression only leaves the function. */
  LoopWrite *loop_writes;
  LoopVariable *loop_breaks, *loop_repeats; /* Of the loop that such a jump leaves. */
  FunctionMember *function_members;
  Node *write_target;            /* Simple assignment target. */
  Scope *skip_constructor_reads; /* Unevaluated query or separately checked field
                                    initializer. */
  Node *array_target;            /* Receiver of a write or length access. */
  Node *receiver;                /* The receiver of a call, whose type is known. */
  Type *receiver_type;
  Node *tuple_parameters;
  Type *tuple_context;
  Type *result, *expected_result, *yield_context, *context_only;
  GeneratorTypes *generator; /* Shared with the lowered resume function. */
  int in_loop, in_async, const_context, unreachable;
  int may_wait; /* In async code, and in the steps of an async generator. */
  int in_member_name, external_module, implicit_this;
  BreakTarget *break_target, *continue_target, *returns;
  CheckLabel *labels;
};

Node *check_private_access(Node *);
Type *check_expression(Check *, Node *, Type *);
Type *check_await_operand(Check *, Node *, Type *);
void check_pattern(Check *, Node *, Type *, int);
Type *check_binding_default(Frontend *, Scope *, Node *, Node *, Type *);
void check_statement_condition(Check *, Node *, Node *);
void check_callable_condition(Node *, Type *);
int check_optional_descent(Node *);
int check_tuple_alternatives(Type *);
int check_accepts_void(Type *);
int check_equality_overlap(Type *, Type *);
int check_tracks_assignment(const Node *);
int check_no_value(const Node *);
void check_join_assignments(Check *, Narrow *, Check *, Narrow *, Check *);
void check_record_exit(Check *, BreakTarget *);
void check_join_writes(Check *, Narrow *, Check *, Check *);
void check_join_flow(Check *, Check *, Check *);
Type *check_flow_union(Frontend *, Type *, Type *);
int check_statement(Check *, Node *);
int check_disjoint_weak_type(Type *, Type *);
int check_missing_properties(Node *, Type *, Type *);
void require_type(Node *, Type *, Type *);
Type *check_union(Frontend *, Type *, Type *);
Type *check_property(Frontend *, Type *, const char *);
/* Whether TYPE is a record or an instance that declares a member which is no function.
 * A list or a text can stand for a record type only where the member is a method. */
int check_own_member(Frontend *, Type *, const char *);
Type *check_context_property(Frontend *, Type *, const char *);
int check_index_signature(Type *, int);
int check_declared_member(Type *, const char *);
Type *check_index(Frontend *, Type *, Type *);
int check_same_reference(Node *, Node *);
int check_same_class(Node *, Node *);
int check_receiver_value(Node *);
int check_derives_from(Node *, Node *);
Type *frontend_parameter_tuple(Frontend *, Node *, Type *, size_t);
int check_assignable(Type *, Type *, unsigned);
/* What the type parameter PARAMETER of the first type is in the second one, or NULL. */
Type *check_parameter_match(Type *, Type *, Node *parameter);
/* What PARAMETER of DECLARATION is in the type, which extends or implements it, or
 * NULL. */
Type *check_stated_argument(const Type *, const Node *declaration,
                            const Node *parameter);
int check_template_shape(Node *pattern, const char *text, const char *parameter,
                         const char **capture, size_t *length);
int check_numeric_index(Type *);
int check_covers(Type *part, Type *);
int check_implementation(Type *, Type *);
Type *check_without(Frontend *, Type *, int);
int check_unwritten_local(Check *, Symbol *);
int check_doubtful(Check *, Node *, uint32_t since);
void check_doubt(Check *, Node *, uint32_t since, Symbol *name, Type *);
int check_settle_doubts(Frontend *);
int check_plain_items(const Type *);
void check_joined(Check *, Check *, Check *);
void check_changes(Check *, Node *cause, int writes);
void check_effects(Check *, Node *);
void check_join_changes(Check *, FlowChange *before, FlowChange *, FlowChange *);
void check_turn(Check *, Node *loop);
Narrow *check_fact(Check *, Node *);
void check_prepare_flow(Check *, Node *);
Node *check_invoked_function(Node *);
void check_enter_function(Check *, Node *);
int check_readonly_field(Frontend *, Node *, Type *, int);
void check_narrow(Check *, Node *, int);
void check_assertion(Check *, Node *);
void check_truthy_tag(Check *, Node *, int);
Type *check_select_tag(Frontend *, Type *, const char *, Type *, int);
void check_discriminant(Check *, Node *, Type *, int);
Type *check_object_context(Check *, Node *, Type *);
Type *check_object_spread(Check *, Node *object, Node *entry, Type *result,
                          Type *spread);
void check_object_property(Check *, Type *, Symbol *);
int check_object_overwritten(Frontend *, Node *entry);
void check_remember(Check *, Node *, Type *);
void check_assign(Check *, Node *, Type *);
int check_assigned(Check *, Node *);
Node *check_evolving_literal(Node *);
Type *check_known(Check *, Node *);
#endif
