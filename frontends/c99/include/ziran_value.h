/* Direct access to portable ZX values through shared ZX instructions.
 * zxv_native explicitly requests a target-specific host operation. */
#ifndef ZIRAN_PORTABLE_VALUE_H
#define ZIRAN_PORTABLE_VALUE_H

typedef __zx_value zx_value;

/* Storage categories returned by zxv_value_type. These describe engine
 * values; a compatibility module decides which categories are primitives
 * or objects in its source language. */
enum {
  ZXV_UNDEFINED,
  ZXV_NUMBER,
  ZXV_BOOLEAN,
  ZXV_STRING,
  ZXV_ARRAY,
  ZXV_OBJECT,
  ZXV_FUNCTION,
  ZXV_NULL,
  ZXV_CELL,
  ZXV_USERDATA,
  ZXV_TABLE,
  ZXV_PROMISE
};

/* Public bindings for static void zx_module_init(void). Public types are
 * inferred from the exported definitions and recorded in the image's
 * descriptor table; zxv_type_source declares the shapes inference cannot
 * reach (records, unions with literals, aliases, signatures). The same
 * value slots serve C, Lua and TypeScript callers. */
void __zxv_export(const char *name, zx_value value);
#define zxv_export __zxv_export
/* Like zxv_export, with a promise that constructing this value can be
 * skipped when the image has no reader of this export. */
void __zxv_export_optional(const char *name, zx_value value);
#define zxv_export_optional __zxv_export_optional
void __zxv_type_source(const char *declaration, ...);
#define zxv_type_source __zxv_type_source
/* Marks the module's public surface as spelled by its own C declarations:
 * typed prototypes, extern records, and the annotation macros below. The
 * compiler reads them instead of inferring types; no runtime effect. */
void __zxv_declared_public(void);
#define zxv_declared_public __zxv_declared_public

zx_value __zxv_new_map(zx_value entries);
zx_value __zxv_new_set(zx_value iterable);
zx_value __zxv_error(zx_value message);
zx_value __zxv_type_error(zx_value message);
zx_value __zxv_range_error(zx_value message);
#define zxv_new_map __zxv_new_map
#define zxv_new_set __zxv_new_set
#define zxv_error __zxv_error
#define zxv_type_error __zxv_type_error
#define zxv_range_error __zxv_range_error

/* Named and side-effect imports use literal paths resolved at build time. */
zx_value __zxv_import(const char *path, const char *name);
void __zxv_load(const char *path);
zx_value __zxv_invoke(zx_value function, ...);
zx_value __zxv_list(zx_value first, ...);
zx_value __zxv_record(const char *key, ...);
zx_value __zxv_number(double number);
double __zxv_as_number(zx_value value);
zx_value __zxv_boolean(int value);
zx_value __zxv_undefined(void);
/* A new array of every argument the enclosing function was called with,
 * including any beyond its declared parameters. */
zx_value __zxv_arguments(void);
zx_value __zxv_null(void);
zx_value __zxv_array(void);
zx_value __zxv_object(void);
/* Copy aligned integer storage into a packed array of 32-bit words. The
 * independent snapshot must only hold integers. Release it with free(). */
void *__zxv_copy_words(const void *source, unsigned int words);
zx_value __zxv_get(zx_value object, zx_value key);
void __zxv_set(zx_value object, zx_value key, zx_value value);
/* The code units of a string, the logical length of an array or the elements
 * of a numeric view. Any other value is an error. */
double __zxv_length(zx_value value);
/* The code units of LEFT followed by those of RIGHT; both must be strings.
 * Joining two byte strings gives a byte string. No value converts. */
zx_value __zxv_concat(zx_value left, zx_value right);
int __zxv_equal(zx_value left, zx_value right);
int __zxv_truth(zx_value value);
int __zxv_less_equal(zx_value left, zx_value right);
int __zxv_is_number(zx_value value);
int __zxv_is_string(zx_value value);
int __zxv_is_array(zx_value value);
zx_value __zxv_typeof(zx_value value);
/* Explicit text conversion: byte strings decode UTF-8, replacing invalid
 * sequences. Passing a dynamic value through a call does not decode it. */
zx_value __zxv_to_string(zx_value value);
zx_value __zxv_keys(zx_value object);
zx_value __zxv_service(const char *name);
zx_value __zxv_value_service(const char *name);
/* Explicit host operation. The provider must be available on the target. */
zx_value __zxv_native(const char *name);
zx_value __zxv_json_parse_safe(zx_value text);
zx_value __zxv_json_stringify(zx_value value);
double __zxv_now(void);
zx_value __zxv_random_id(void);
zx_value __zxv_local_time(double seconds);
zx_value __zxv_host_locale(void);
zx_value __zxv_ui_capabilities(void);
zx_value __zxv_viewport(void);
zx_value __zxv_bounds(zx_value id);
void __zxv_focus(zx_value id);
void __zxv_focus_caret(zx_value id, double caret);
/* The string of one UTF-16 code unit. */
zx_value __zxv_char(unsigned int unit);
zx_value __zxv_empty_string(void);
zx_value __zxv_literal_string(const char *text);
/* The code unit of STRING at INDEX, truncated toward zero, or NaN outside
 * the string. STRING must be a string. */
double __zxv_char_code(zx_value string, double index);
/* protect returns [ok, value or thrown reason]. promise_info returns
 * [status, value] of an awaitable, or undefined. task_promise identifies the
 * async call currently executing, including its continuations after await. */
zx_value __zxv_protect(zx_value callback);
/* Calls BODY(), returning [true, result], or calls HANDLER(error) before
 * failing frames unwind and returns [false, result]. A handler exception
 * becomes the failure value without invoking that handler again. */
zx_value __zxv_handle_call(zx_value body, zx_value handler);
zx_value __zxv_promise_info(zx_value promise);
zx_value __zxv_task_promise(void);
/* A promise fulfilled with undefined after the given number of milliseconds. */
zx_value __zxv_delay(zx_value milliseconds);
/* Use a fresh object as a private key. The binding lasts through the call and
 * its async descendants. The caller's bindings are restored even on throw. */
zx_value __zxv_async_get(zx_value key);
zx_value __zxv_async_run(zx_value key, zx_value value, zx_value callback,
                         zx_value arguments);
/* Define an own property from a descriptor record; one with get and set
 * functions makes an accessor. The key must be a string or symbol. Returns
 * 1 when the property was defined and 0 when it was refused. */
zx_value __zxv_define_property(zx_value object, zx_value key, zx_value descriptor);
/* Delete an own property: 0 for a non-configurable property, 1 otherwise.
 * Deleting an absent property succeeds. Accessors are not invoked. The key
 * must be a string or symbol. */
zx_value __zxv_delete_property(zx_value object, zx_value key);
/* A Uint8Array of a given length, or with the bytes of an array or another
 * view. set_prototype changes an object's parent to an object or null and
 * gives 1, or 0 when the object refuses the change. */
zx_value __zxv_new_bytes(zx_value length_or_source);
/* A DataView over the supplied ArrayBuffer, sharing its bytes. */
zx_value __zxv_new_data_view(zx_value buffer);
zx_value __zxv_get_prototype(zx_value object);
zx_value __zxv_set_prototype(zx_value object, zx_value prototype);
void __zxv_throw(zx_value value);
void __zxv_print(zx_value value);

/* Mark a bound JSON decoder, including one with hooks. Keep the marker off
 * the payload so keys such as "$type" remain ordinary dictionary entries. */
static zx_value __zxv_mark_json_function(zx_value function) {
  __zxv_define_property(function, __zxv_literal_string("$zx_json"),
                        __zxv_record("value", __zxv_boolean(1)));
  return function;
}

#define zxv_mark_json_function __zxv_mark_json_function
zx_value __zxv_call0(zx_value function);
zx_value __zxv_call(zx_value function, zx_value arguments);
zx_value __zxv_call1(zx_value function, zx_value a);
zx_value __zxv_call2(zx_value function, zx_value a, zx_value b);
zx_value __zxv_call3(zx_value function, zx_value a, zx_value b, zx_value c);
/* Keep the original function signature for the compiler to check. */
zx_value __zxv_callback(const char *name, ...);
zx_value __zxv_bind(zx_value (*function)(zx_value context, zx_value arguments),
                    zx_value context);
/* Same calling convention as bind, with a non-constructible closure. */
zx_value __zxv_bind_method(zx_value (*function)(zx_value context, zx_value arguments),
                           zx_value context);
/* A non-constructible function whose call with the receiver T and arguments
 * A runs function(context, [T, ...A]); it reports NAME and LENGTH. */
zx_value __zxv_bind_receiver(zx_value (*function)(zx_value context, zx_value arguments),
                             zx_value context, zx_value name, zx_value length);
zx_value __zxv_method0(zx_value receiver, const char *method);
zx_value __zxv_method1(zx_value receiver, const char *method, zx_value a);
zx_value __zxv_method2(zx_value receiver, const char *method, zx_value a, zx_value b);
zx_value __zxv_method3(zx_value receiver, const char *method, zx_value a, zx_value b,
                       zx_value c);

#define zxv_import __zxv_import
#define zxv_load __zxv_load
#define zxv_invoke __zxv_invoke
#define zxv_list __zxv_list
#define zxv_record __zxv_record
#define zxv_number __zxv_number
#define zxv_as_number __zxv_as_number
#define zxv_boolean __zxv_boolean
#define zxv_undefined __zxv_undefined
#define zxv_arguments __zxv_arguments
#define zxv_null __zxv_null
#define zxv_array __zxv_array
#define zxv_object __zxv_object
#define zxv_copy_words __zxv_copy_words
#define zxv_get __zxv_get
#define zxv_set __zxv_set
#define zxv_length __zxv_length
#define zxv_concat __zxv_concat
#define zxv_equal __zxv_equal
#define zxv_truth __zxv_truth
#define zxv_less_equal __zxv_less_equal
#define zxv_is_number __zxv_is_number
#define zxv_is_string __zxv_is_string
#define zxv_is_array __zxv_is_array
#define zxv_typeof __zxv_typeof
#define zxv_to_string __zxv_to_string
#define zxv_keys __zxv_keys
#define zxv_service __zxv_service
#define zxv_value_service __zxv_value_service
#define zxv_native __zxv_native
#define zxv_json_parse_safe __zxv_json_parse_safe
#define zxv_json_stringify __zxv_json_stringify
#define zxv_now __zxv_now
#define zxv_random_id __zxv_random_id
#define zxv_local_time __zxv_local_time
#define zxv_host_locale __zxv_host_locale
#define zxv_ui_capabilities __zxv_ui_capabilities
#define zxv_viewport __zxv_viewport
#define zxv_bounds __zxv_bounds
#define zxv_focus __zxv_focus
#define zxv_focus_caret __zxv_focus_caret
#define zxv_char __zxv_char
#define zxv_char_code __zxv_char_code
#define zxv_protect __zxv_protect
#define zxv_handle_call __zxv_handle_call
#define zxv_promise_info __zxv_promise_info
#define zxv_task_promise __zxv_task_promise
#define zxv_delay __zxv_delay
#define zxv_async_get __zxv_async_get
#define zxv_async_run __zxv_async_run
#define zxv_define_property __zxv_define_property
#define zxv_delete_property __zxv_delete_property
#define zxv_new_bytes __zxv_new_bytes
#define zxv_new_data_view __zxv_new_data_view
#define zxv_get_prototype __zxv_get_prototype
#define zxv_set_prototype __zxv_set_prototype
#define zxv_throw __zxv_throw
#define zxv_print __zxv_print
#define zxv_call0 __zxv_call0
#define zxv_call __zxv_call
#define zxv_call1 __zxv_call1
#define zxv_call2 __zxv_call2
#define zxv_call3 __zxv_call3
#define zxv_callback(fn) __zxv_callback(#fn, (fn))
#define zxv_bind __zxv_bind
#define zxv_bind_method __zxv_bind_method
#define zxv_bind_receiver __zxv_bind_receiver
#define zxv_method0 __zxv_method0
#define zxv_method1 __zxv_method1
#define zxv_method2 __zxv_method2
#define zxv_method3 __zxv_method3

/* Declared public types. A module spells its public surface once, in C:
 * typed prototypes and extern const declarations for the exports, typedef
 * struct records with function-pointer members, enums whose enumerators
 * name string literals, and unions over callback-or-nothing. The scalars
 * are C's own types (double is number, bool is boolean, char pointers are
 * strings, bare zx_value is any). The annotations expand to nothing in a
 * plain C build; the frontend records them while parsing the declarations
 * and writes the descriptor entries for what C has no word for: optional
 * members, arrays, index signatures, and undefined or null alternatives. */
/* The runtime declares value tags with several of these names. */
#ifndef ZIRAN_ZX_RUNTIME_H
#define ZX_OPTIONAL
#define ZX_ARRAY
/* The function returns a promise of the result its declaration spells. */
#define ZX_PROMISE
/* An opaque record typedef marks a type variable. Exported signatures bind
 * their referenced variables independently. A tuple record keeps field order. */
#define ZX_PARAMETER
#define ZX_TUPLE
#define ZX_OVERLOAD
#define ZX_STRING_INDEX
#define ZX_NUMBER_INDEX
#define ZX_UNDEFINED
#define ZX_NULL
#define ZX_VOID
#define ZX_ANY
#define ZX_UNKNOWN
#define ZX_READONLY
/* The declared scalar aliases: an annotated typedef names a scalar. */
#define ZX_STRING
#define ZX_NUMBER
#define ZX_BOOLEAN
#define ZX_BYTES
#define ZX_TRUE
#define ZX_FALSE
/* The declared public name for a member whose C spelling had to differ
   (a C reserved word, for one). The argument is the member's name. */
#define ZX_NAME(x)
/* The declared public name of the type a typedef names: "Animated.Value" for a
   type inside a namespace, "default" for the type of a default export. */
#define ZX_TYPE_NAME(x)
#endif

/* Decode a counted UTF-8 range to a ZX string, replacing malformed
 * sequences with U+FFFD. ZX strings store UTF-16 units on every runner.
 * The portable compiler lowers direct calls to shared bulk instructions,
 * and the native-provider path provides the entries against the same
 * decoder the runner uses, so both builds decode identically. A provider
 * build without the entries fails to link by name. */
zx_value __zxv_decode_utf8(const char *text);
zx_value __zxv_string_from_utf8(const void *bytes, unsigned int count);
/* A byte string holding exactly COUNT bytes from BYTES, whatever their
 * encoding, in one bulk operation. */
zx_value __zxv_bytes_from(const void *bytes, unsigned int count);
zx_value __zxv_array_from(const zx_value *values, unsigned int count);
/* A new NUL-terminated copy of a string in one bulk operation: byte strings
 * keep their bytes and text strings encode as UTF-8. An embedded NUL ends
 * the C view. Release it with free(); NULL when memory is exhausted. */
char *__zxv_utf8(zx_value text);

#define zxv_string __zxv_decode_utf8
#define zxv_string_from_utf8 __zxv_string_from_utf8
#define zxv_bytes_from __zxv_bytes_from
#define zxv_array_from __zxv_array_from
#define zxv_utf8 __zxv_utf8

/* Views: the same builtins a JSX element, a signal() and a JSX expression
 * lower to. CHILDREN is an array; a binding calls FUNCTION for its first
 * value and again whenever a signal it read changes. */
zx_value __zxv_element(zx_value tag, zx_value props, zx_value children);
zx_value __zxv_signal(zx_value initial);
zx_value __zxv_binding(zx_value function);

/* Neutral value machinery for compatibility modules. Each entry lowers to
 * one engine builtin; language behavior stays in the module. */
/* Tagged equality: unlike tags differ, absent and null differ, NaN differs
 * from itself, zero signs compare equal, strings compare their code units,
 * and other values compare identity. No language conversion or hooks. */
int __zxv_same(zx_value left, zx_value right);
zx_value __zxv_bytes_of(zx_value values);
zx_value __zxv_invoke_values(zx_value function, zx_value arguments);
double __zxv_value_id(zx_value value);
int __zxv_is_closure(zx_value value);
zx_value __zxv_call_receiver(zx_value function, zx_value receiver, zx_value arguments);
double __zxv_parameter_type(zx_value function, zx_value index);
double __zxv_result_type(zx_value function);
double __zxv_value_type(zx_value value);
int __zxv_is_bytes(zx_value value);
zx_value __zxv_userdata_state(zx_value value);
int __zxv_is_accessor(zx_value value);
zx_value __zxv_userdata_class(zx_value value);
/* The code units of STRING from START, at most COUNT of them, clamped to the
 * string. A byte string's run keeps its mark. */
zx_value __zxv_units(zx_value string, double start, double count);
/* Item operations on an array as stored: its logical length must be its
 * dense storage, and a change needs an extensible array. Starts and counts
 * clamp like zxv_units. append stores VALUE after the last item and returns
 * the new length; splice replaces the run with the items of INSERTED (an
 * array, or undefined for none) and returns the removed run; range copies a
 * run; index finds VALUE by zxv_same equality from FROM, or gives -1. */
double __zxv_append(zx_value array, zx_value value);
zx_value __zxv_splice(zx_value array, double start, double count, zx_value inserted);
zx_value __zxv_range(zx_value array, double start, double count);
double __zxv_index(zx_value array, zx_value value, double from);
/* The first index from FROM, or with find_last the last index up to FROM,
 * where NEEDLE's code units occur in STRING; -1 when there is none. */
double __zxv_find(zx_value string, zx_value needle, double from);
double __zxv_find_last(zx_value string, zx_value needle, double from);
/* A plain record's own visible string keys: array-index keys ascending,
 * then the others in insertion order. No getter or proxy trap runs. */
zx_value __zxv_own_keys(zx_value record);
/* COUNT UTF-16 code units from UNITS as a string, and a string's code units
 * stored into UNITS: at most CAPACITY of them, returning the string's full
 * length in units. Both copy in one bulk operation; nothing is decoded. */
zx_value __zxv_units_from(const unsigned short *units, unsigned int count);
unsigned int __zxv_unit_data(zx_value string, unsigned short *units,
                             unsigned int capacity);
/* A plain VALUE as tree bytes at BYTES, and the value of SIZE such bytes. The
 * first gives the size of the whole tree, which is stored only if it is at most
 * CAPACITY, or -1 for a value with anything but ordinary data. */
int __zxv_tree_data(zx_value value, void *bytes, unsigned int capacity);
zx_value __zxv_tree_from(const void *bytes, unsigned int size);

/* Reflection of running code; FIBER is undefined for the running execution
 * or a suspended fiber, and indexes count from 0. The frame LEVEL steps out from the
 * calling function, or undefined past the outermost: [function, current line,
 * kind, whether a host function runs on it]. Kind is 0 for a host function,
 * 1 for compiled code without source positions and 2 for code with them.
 * Which frames a language shows is the module's choice. */
zx_value __zxv_frame_at(double level, zx_value fiber);
/* [source, first line, last line, kind, parameter count, capture count, name,
 * whether it is its module's entry], or undefined for a value that is not a
 * function. */
zx_value __zxv_function_info(zx_value function);
/* The line of each line marker in the function's code, in code order. */
zx_value __zxv_function_lines(zx_value function);
/* [name, value] of a capture or of a named local in a frame's scope, or
 * undefined. The setters store into a shared capture cell or the local and
 * return 1, or 0 when there is no such cell or local. */
/* Cell identity is opaque. Joining redirects just the destination capture,
 * leaving other references to its prior cell unchanged. */
zx_value __zxv_capture_cell(zx_value function, double index, zx_value identity);
int __zxv_join_capture(zx_value destination, double index, zx_value source,
                       double from);
zx_value __zxv_capture(zx_value function, double index);
int __zxv_set_capture(zx_value function, double index, zx_value value);
zx_value __zxv_frame_local(double level, double index, zx_value fiber);
int __zxv_set_frame_local(double level, double index, zx_value value, zx_value fiber);

/* The collector: a full collection; the heap estimate in KiB (a header for
 * each object not yet collected and the payload bytes allocated since the
 * last collection); and collection at allocation safepoints turned on (1) or
 * off (0), returning the previous setting. */
void __zxv_gc_collect(void);
double __zxv_gc_count(void);
int __zxv_gc_automatic(int on);

/* Fibers: FIBER_NEW(function) makes one; the first resume calls
 * function(value). fiber_yield suspends the running fiber and its resume
 * returns [0, value]; the next resume's value is what fiber_yield returns. A
 * body that returns R gives [1, R] and one that throws E gives [2, E].
 * fiber_state is 0 suspended or not started, 1 running, 2 resuming another
 * fiber and 3 finished; fiber_current is the running fiber or undefined. */
zx_value __zxv_fiber_new(zx_value function);
zx_value __zxv_fiber_resume(zx_value fiber, zx_value value);
zx_value __zxv_fiber_yield(zx_value value);
double __zxv_fiber_state(zx_value fiber);
zx_value __zxv_fiber_current(void);

/* Awaitables: results that arrive later. awaitable_new makes an open one, and
 * an async function of any language can wait for it. awaitable_settle settles
 * it with exactly this value and returns 1, or 0 when it was settled before.
 * awaitable_react calls done(state, value) or failed(state, error) in a turn of
 * its own once it is settled. awaitable_parent sets the object, or null, on which this
 * module looks up members of awaitables; without a setting it is the caller's.
 * job_enqueue calls function(...arguments) in a turn of its own. task_finish
 * makes the running async body call function(awaitable, value) when it ends
 * without an error, instead of settling its awaitable. */
zx_value __zxv_awaitable_new(void);
int __zxv_awaitable_settle(zx_value awaitable, zx_value value, int failed);
void __zxv_awaitable_react(zx_value awaitable, zx_value done, zx_value failed,
                           zx_value state);
void __zxv_awaitable_parent(zx_value parent);
void __zxv_job_enqueue(zx_value function, zx_value arguments);
void __zxv_task_finish(zx_value function);

/* Adds a function that gives the text for a thrown value that nothing catches, or
 * undefined for one that it does not know. */
void __zxv_error_text(zx_value function);

#define zxv_same __zxv_same
#define zxv_bytes_of __zxv_bytes_of
#define zxv_invoke_values __zxv_invoke_values
#define zxv_value_id __zxv_value_id
#define zxv_is_closure __zxv_is_closure
#define zxv_call_receiver __zxv_call_receiver
#define zxv_parameter_type __zxv_parameter_type
#define zxv_result_type __zxv_result_type
#define zxv_value_type __zxv_value_type
#define zxv_is_bytes __zxv_is_bytes
#define zxv_userdata_state __zxv_userdata_state
#define zxv_is_accessor __zxv_is_accessor
#define zxv_userdata_class __zxv_userdata_class
#define zxv_units __zxv_units
#define zxv_append __zxv_append
/* Strict object operations: OBJECT must be an object, KEY a string or a
 * symbol and ARGUMENTS a dense array; any other operand is an engine error.
 * property_get reads for RECEIVER; property_set writes for RECEIVER and
 * gives 1, or 0 when refused; property_keys lists every own string and
 * symbol key; prevent_extensions gives 1 or 0. call_this calls FUNCTION with
 * THIS; construct runs [[Construct]] with NEW_TARGET, failing as `new` does
 * for a non-constructor; is_constructor tests [[Construct]]. */
zx_value __zxv_property_get(zx_value object, zx_value key, zx_value receiver);
int __zxv_property_set(zx_value object, zx_value key, zx_value value,
                       zx_value receiver);
int __zxv_property_has(zx_value object, zx_value key);
zx_value __zxv_property_keys(zx_value object);
int __zxv_prevent_extensions(zx_value object);
zx_value __zxv_call_this(zx_value function, zx_value self, zx_value arguments);
zx_value __zxv_construct(zx_value function, zx_value arguments, zx_value new_target);
int __zxv_is_constructor(zx_value value);
/* Whether VALUE is an object that wraps a plain value of KIND: 2 for text, 32
 * for a number, 114 for a big integer, 128 for a symbol and 177 for a boolean.
 * It reads the wrapped value itself and runs no code of the program. */
int __zxv_boxed_is(zx_value value, double kind);
/* The plain value an object wraps, read from the object itself; an object
 * that wraps none is an engine error. key_description is the description a
 * unique key was made with, or undefined; digits writes a big integer in a
 * radix from 2 to 36. */
zx_value __zxv_boxed_value(zx_value object);
zx_value __zxv_key_description(zx_value key);
/* The unique key that every module and language gets for the text NAME. */
zx_value __zxv_shared_key(zx_value name);
/* The parent that the program names for a whole KIND of values, or null; instance makes
 * a new record an instance of the class with that kind. The methods that the program
 * registered for values of a KIND are a list of name, core number and function. */
zx_value __zxv_kind_parent(zx_value kind);
zx_value __zxv_instance(zx_value kind, zx_value record);
zx_value __zxv_kind_methods(zx_value kind);
/* The runner's own function with this number, which is a constant. */
zx_value __zxv_builtin(unsigned int number);
zx_value __zxv_digits(zx_value integer, double radix);
/* A pattern in PCRE2's default syntax over code units, or the reason as a
 * string. OPTIONS: 1 ignores case, 2 matches code points, 4 allows a group
 * set only in an earlier repetition to be left unset. pattern_match gives a
 * start and an end offset per group, -1 for an unset one, or null; its
 * OPTIONS: 1 matches at START only, 2 searches from 0 and leaves START to
 * callout 2. ZX_BUILTIN_PATTERN_MATCH describes the callouts. */
zx_value __zxv_pattern_compile(zx_value text, double options);
zx_value __zxv_pattern_match(zx_value pattern, zx_value text, double start,
                             double options);
/* The host's locale data: an operation and the array of its operands, as the
 * specification of the LOCALE builtin lists them. */
zx_value __zxv_locale(double operation, zx_value operands);
/* A delegating object: every object operation calls METHODS[operation] (in
 * ZX_OPERATION order) as method(STATE, operands...). KIND bit 1 makes it
 * callable and bit 2 constructible. exotic_state gives STATE, or undefined
 * for any other value. exotic_revoke ends the object's operations: each
 * later one fails as the engine's revoked-object error without a method. */
zx_value __zxv_exotic_new(zx_value methods, zx_value state, zx_value kind,
                          zx_value backing);
zx_value __zxv_exotic_state(zx_value value);
zx_value __zxv_exotic_revoke(zx_value value);
/* Hidden object state. state_set gives an ordinary OBJECT a VALUE that no
 * property operation or copy can see, and the class NAME it reports. KEY is an
 * object the module keeps to itself: only the same object reads or replaces
 * the state, and setting it with another is a type error. state_get gives
 * undefined for a value without a state under KEY; check the state's type
 * before use. */
zx_value __zxv_state_set(zx_value object, zx_value key, zx_value name, zx_value value);
/* The same for a new object with PROTOTYPE; OBJECT is undefined. */
zx_value __zxv_state_new(zx_value object, zx_value key, zx_value name, zx_value value,
                         zx_value prototype);
zx_value __zxv_state_get(zx_value value, zx_value key);
/* Arithmetic on two integers of any size (BigInt values). Both operands must be
 * such integers: nothing converts. A division by zero is a RangeError. */
zx_value __zxv_integer_add(zx_value left, zx_value right);
zx_value __zxv_integer_subtract(zx_value left, zx_value right);
zx_value __zxv_integer_multiply(zx_value left, zx_value right);
zx_value __zxv_integer_divide(zx_value left, zx_value right);
zx_value __zxv_integer_remainder(zx_value left, zx_value right);
zx_value __zxv_integer_power(zx_value left, zx_value right);
zx_value __zxv_integer_and(zx_value left, zx_value right);
zx_value __zxv_integer_or(zx_value left, zx_value right);
zx_value __zxv_integer_xor(zx_value left, zx_value right);
zx_value __zxv_integer_shift_left(zx_value left, zx_value right);
zx_value __zxv_integer_shift_right(zx_value left, zx_value right);
int __zxv_integer_less(zx_value left, zx_value right);
/* text_hash gives the 32-bit FNV-1a hash of TEXT over its code points, and 0
 * for the empty text. table_changes gives a number that grows with every write
 * to a Map or Set, by anyone, so a copy of TABLE can tell whether it is current. */
zx_value __zxv_text_hash(zx_value text);
zx_value __zxv_table_changes(zx_value table);
#define zxv_splice __zxv_splice
#define zxv_range __zxv_range
#define zxv_index __zxv_index
#define zxv_find __zxv_find
#define zxv_find_last __zxv_find_last
#define zxv_own_keys __zxv_own_keys
#define zxv_units_from __zxv_units_from
#define zxv_property_get __zxv_property_get
#define zxv_property_set __zxv_property_set
#define zxv_property_has __zxv_property_has
#define zxv_property_keys __zxv_property_keys
#define zxv_shared_key __zxv_shared_key
#define zxv_kind_parent __zxv_kind_parent
#define zxv_instance __zxv_instance
#define zxv_kind_methods __zxv_kind_methods
#define zxv_builtin __zxv_builtin
#define zxv_prevent_extensions __zxv_prevent_extensions
#define zxv_call_this __zxv_call_this
#define zxv_construct __zxv_construct
#define zxv_is_constructor __zxv_is_constructor
#define zxv_boxed_is __zxv_boxed_is
#define zxv_boxed_value __zxv_boxed_value
#define zxv_key_description __zxv_key_description
#define zxv_digits __zxv_digits
#define zxv_pattern_compile __zxv_pattern_compile
#define zxv_pattern_match __zxv_pattern_match
#define zxv_locale __zxv_locale
#define zxv_exotic_new __zxv_exotic_new
#define zxv_exotic_state __zxv_exotic_state
#define zxv_exotic_revoke __zxv_exotic_revoke
#define zxv_state_set __zxv_state_set
#define zxv_state_new __zxv_state_new
#define zxv_state_get __zxv_state_get
#define zxv_text_hash __zxv_text_hash
#define zxv_integer_add __zxv_integer_add
#define zxv_integer_subtract __zxv_integer_subtract
#define zxv_integer_multiply __zxv_integer_multiply
#define zxv_integer_divide __zxv_integer_divide
#define zxv_integer_remainder __zxv_integer_remainder
#define zxv_integer_power __zxv_integer_power
#define zxv_integer_and __zxv_integer_and
#define zxv_integer_or __zxv_integer_or
#define zxv_integer_xor __zxv_integer_xor
#define zxv_integer_shift_left __zxv_integer_shift_left
#define zxv_integer_shift_right __zxv_integer_shift_right
#define zxv_integer_less __zxv_integer_less
#define zxv_table_changes __zxv_table_changes
#define zxv_unit_data __zxv_unit_data
#define zxv_tree_data __zxv_tree_data
#define zxv_tree_from __zxv_tree_from

#define zxv_frame_at __zxv_frame_at
#define zxv_function_info __zxv_function_info
#define zxv_function_lines __zxv_function_lines
#define zxv_capture_cell(fn, i) __zxv_capture_cell((fn), (i), zxv_boolean(1))
#define zxv_join_capture __zxv_join_capture
#define zxv_capture __zxv_capture
#define zxv_set_capture __zxv_set_capture
#define zxv_frame_local __zxv_frame_local
#define zxv_set_frame_local __zxv_set_frame_local
#define zxv_gc_collect __zxv_gc_collect
#define zxv_gc_count __zxv_gc_count
#define zxv_gc_automatic __zxv_gc_automatic

/* Text and item algorithms over the neutral operations above, for every
 * module. Strings are UTF-16 code units and nothing converts: each piece
 * must already be a string, and a non-string is an error from the operation
 * that meets it. An unused helper adds nothing to an image. */
void *__c_malloc(unsigned int size);
void __c_free(void *pointer);

static inline int __zxv_starts_with(zx_value text, zx_value prefix) {
  return __zxv_find_last(text, prefix, 0) == 0;
}

static inline int __zxv_ends_with(zx_value text, zx_value suffix) {
  double at = __zxv_length(text) - __zxv_length(suffix);
  return at >= 0 && __zxv_find(text, suffix, at) == at;
}

/* The code units of TEXT from START to its end. */
static inline zx_value __zxv_units_after(zx_value text, double start) {
  return __zxv_units(text, start, __zxv_length(text) - start);
}

/* The strings of ITEMS with SEPARATOR between them, as one text string
 * built in a single copy. */
static inline zx_value __zxv_join_items(zx_value items, zx_value separator) {
  unsigned int count = (unsigned int)__zxv_length(items);
  unsigned int width = (unsigned int)__zxv_length(separator), total = 0;
  for (unsigned int i = 0; i < count; i++) {
    total +=
        (unsigned int)__zxv_length(__zxv_get(items, __zxv_number(i))) + (i ? width : 0);
  }
  unsigned short *units = (unsigned short *)__c_malloc(total ? 2 * total : 2);
  if (!units) {
    __zxv_throw(__zxv_decode_utf8("out of memory"));
  }
  unsigned int at = 0;
  for (unsigned int i = 0; i < count; i++) {
    if (i) {
      at += __zxv_unit_data(separator, units + at, width);
    }
    at += __zxv_unit_data(__zxv_get(items, __zxv_number(i)), units + at, total - at);
  }
  zx_value joined = __zxv_units_from(units, total);
  __c_free(units);
  return joined;
}

/* TEXT cut at each SEPARATOR from left to right; an empty SEPARATOR gives
 * every code unit. */
static inline zx_value __zxv_split(zx_value text, zx_value separator) {
  zx_value parts = __zxv_array();
  double length = __zxv_length(text), width = __zxv_length(separator), start = 0;
  if (!width) {
    for (double i = 0; i < length; i++) {
      __zxv_append(parts, __zxv_units(text, i, 1));
    }
    return parts;
  }
  for (double at; (at = __zxv_find(text, separator, start)) >= 0; start = at + width) {
    __zxv_append(parts, __zxv_units(text, start, at - start));
  }
  __zxv_append(parts, __zxv_units(text, start, length - start));
  return parts;
}

/* TEXT with every non-empty OLD, from left to right, replaced. */
static inline zx_value __zxv_replace_all(zx_value text, zx_value old,
                                         zx_value replacement) {
  if (!__zxv_length(old)) {
    __zxv_throw(__zxv_decode_utf8("replacing requires a non-empty string"));
  }
  return __zxv_join_items(__zxv_split(text, old), replacement);
}

/* TEXT with its first OLD replaced, or TEXT itself without one. */
static inline zx_value __zxv_replace_first(zx_value text, zx_value old,
                                           zx_value replacement) {
  double at = __zxv_find(text, old, 0);
  if (at < 0) {
    return text;
  }
  zx_value before = __zxv_concat(__zxv_units(text, 0, at), replacement);
  return __zxv_concat(before, __zxv_units_after(text, at + __zxv_length(old)));
}

/* COUNT copies of TEXT. */
static inline zx_value __zxv_repeat(zx_value text, double count) {
  zx_value copies = __zxv_array();
  for (double i = 0; i < count; i++) {
    __zxv_append(copies, text);
  }
  return __zxv_join_items(copies, __zxv_empty_string());
}

#define zxv_starts_with __zxv_starts_with
#define zxv_ends_with __zxv_ends_with
#define zxv_units_after __zxv_units_after
#define zxv_join_items __zxv_join_items
#define zxv_split __zxv_split
#define zxv_replace_all __zxv_replace_all
#define zxv_replace_first __zxv_replace_first
#define zxv_repeat __zxv_repeat

#define zxv_fiber_new __zxv_fiber_new
#define zxv_fiber_resume __zxv_fiber_resume
#define zxv_fiber_yield __zxv_fiber_yield
#define zxv_fiber_state __zxv_fiber_state
#define zxv_fiber_current __zxv_fiber_current
#define zxv_awaitable_new __zxv_awaitable_new
#define zxv_awaitable_settle __zxv_awaitable_settle
#define zxv_awaitable_react __zxv_awaitable_react
#define zxv_awaitable_parent __zxv_awaitable_parent
#define zxv_job_enqueue __zxv_job_enqueue
#define zxv_task_finish __zxv_task_finish
#define zxv_error_text __zxv_error_text
#endif
