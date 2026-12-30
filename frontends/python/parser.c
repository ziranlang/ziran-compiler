/* Use CPython's grammar at compile time only. The resulting module follows
 * the common dynamic binder, lowerer, image writer and execution path. */
#include "parser.h"
#include "../../core/language.h"
#include "../../../platform/process.h"
#include "../../../platform/streams.h"
#include "../../../zx/guarded.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "intrinsics.h"
#include "tk.h"
#include "selectors.h"

typedef struct Tree {
  const char *field, *kind, *text;
  size_t offset;
  int module_call;
  int unset; /* A read of a name that may have no value. */
  struct Tree *child, *next;
} Tree;

typedef struct Binding {
  const char *name;
  int outer, parameter, global, cell;
  int unset; /* The name may have no value when an inner function reads it. */
  size_t index;
  struct Binding *next;
} Binding;

typedef struct ScopePy {
  Binding *bindings;
  const char *class_name; /* The members of the class whose body this is. */
  Tree *definition;       /* The function of a plain view. */
  const char *prefix;     /* What the variables of a module begin with. */
  struct ScopePy *parent;
} ScopePy;

typedef struct FloatConstant {
  const char *text;
  double number;
  unsigned id;
  int negative;
  struct FloatConstant *next;
} FloatConstant;

/* What the writer of a plain view has to know about a node. */
enum { CALLED = 1, TEXTS, LISTS, MEASURED, LISTENS };

typedef struct PlainMark {
  Tree *node;
  int kind;
  struct PlainMark *next;
} PlainMark;

typedef struct Python {
  struct Python *imports;
  Binding *libraries;
  unsigned intrinsic_modules, public_imports, site_builtins;
  Binding *projection;
  unsigned projection_id;
  FloatConstant *floats;
  Source *source, *generated;
  Arena *arena;
  ScopePy *scope;
  Frontend *frontend;
  const char *compiler_root;
  unsigned serial, loop;
  struct AsyncName *async_names;
  /* The files of the program, first the entry, and the one that is written now. */
  struct PyModule *modules, *module;
  const char *directory; /* Where the program finds them, or NULL. */
  int nesting;           /* The blocks around the statement. */
  int finds_modules;     /* The program looks for modules by name. */
  int trying;            /* The try statements around it that catch something. */
  /* The function being written returns its value in a box. */
  int boxed;
  int async_entry, asyncio_sync, asyncio_events, asyncio_predicates, awaits_cancellable,
      uses_tk, uses_namespace, uses_builtins, uses_gettext;
  /* See plain_view.h. */
  int plain_view;
  PlainMark *plain_marks;
  /* The module imports or names a way to run code that could redirect
     standard output or rebind print. */
  int redirects;
  /* The attributes and imported names of the source, each between spaces. The members
   * of operator and sys are linked by name, or all when a module is used as a value. */
  struct Python *members;
  Binding *member_modules;
  int all_members, imports_sys;
  int uses_environment;
  /* A % whose left side may be a str. */
  int uses_percent;
  /* Text constants that name a method, for getattr. */
  int names_text, names_format, names_number, names_factory;
  /* One more than the number of the class around the function being written, and
     whether the program reads what Python works out for an object: its class, its
     fields or its text. */
  size_t class_id;
  int names_special, names_member, names_getattribute, names_enums, names_operators;
  /* The program asks for the names of functions. OUTER_NAME precedes those made here.
   */
  int uses_names;
  /* int, str, bytes, max ... get more than one value, or keywords, or could. */
  int converts;
  /* Something reads where an error was raised. */
  int names_traces, uses_code, generator_state, generator_frames, coroutine_info,
      in_coroutine, in_async_generator, coroutine_methods, has_coroutines, uses_cells,
      checks_recursion;
  const char *outer_name;
  /* Nothing can read the annotations of functions, so they are left out. The names that
   * the program reads then tell which imported types it needs. */
  int drops_annotations;
  struct Python *read;
  int uses_annotations, uses_type_params, lazy_type, prepares_classes;
  size_t capacity;
  char *buffer;
} Python;

/* Preorder records terminated by an empty line. Only identifiers and JSON
 * literals cross the line boundary. Validate scope errors without executing
 * imports, decorators, defaults or any other part of the user program.
 * Keep ordinary literals on CPython's built-in formatting path. Only strings
 * needing escapes use the string encoder. Infinite numbers still need JSON's
 * spelling instead of the shorter Python spelling. */
static const char grammar[] =
    "import _ast, sys\n"
    "emit = sys.stdout.write\n"
    "def record(field, node, literal=False):\n"
    "    if field in ('annotation', 'returns') and deferred:\n"
    "        import ast\n"
    "        node, literal = ast.unparse(node), True\n"
    "    kind = type(node).__name__\n"
    "    if isinstance(node, _ast.AST):\n"
    "        offset = lines[getattr(node, 'lineno', 1)-1] + getattr(node, "
    "'col_offset', 0)\n"
    "        emit(f'{field} {kind} {offset}\\n')\n"
    "        for key in node._fields:\n"
    "            value = getattr(node, key, None)\n"
    "            if isinstance(value, list):\n"
    "                for item in value:\n"
    "                    record(key, item)\n"
    "            elif key == 'value' and kind in ('Constant', 'MatchSingleton'):\n"
    "                record(key, value, True)\n"
    "            elif value is not None:\n"
    "                record(key, value)\n"
    "    else:\n"
    "        if isinstance(node, bytes): node = list(node)\n"
    "        if isinstance(node, complex): node = [node.real, node.imag]\n"
    "        if literal and kind != 'ellipsis':\n"
    "            if node is None:\n"
    "                node = 'null'\n"
    "            elif type(node) is bool:\n"
    "                node = 'true' if node else 'false'\n"
    "            elif (type(node) is str and node.isascii() and node.isprintable()\n"
    "                  and '\"' not in node and '\\\\' not in node):\n"
    "                node = '\"' + node + '\"'\n"
    "            elif type(node) is str:\n"
    "                from _json import encode_basestring_ascii\n"
    /* Quote explicit high surrogates before JSON expands supplementary scalars.
     * U+FFFF outside this two-unit token is always literal. */
    "                if not node.isascii():\n"
    "                    node = ''.join(c + chr(0xffff) if 0xd800 <= ord(c) <= 0xdbff "
    "else c for c in node)\n"
    "                node = encode_basestring_ascii(node)\n"
    "            elif type(node) is float and -1e999 < node < 1e999:\n"
    "                node = repr(node)\n"
    "            elif kind == 'bytes':\n"
    "                node = str(node)\n"
    "            elif kind == 'complex' and all(-1e999 < n < 1e999 for n in node):\n"
    "                node = str(node)\n"
    "            elif type(node) is not int:\n"
    "                import json\n"
    "                node = json.dumps(node)\n"
    "        emit(f'{field} {kind} 0 {node}\\n')\n"
    "    emit('\\n')\n"
    "def parse(data, path):\n"
    "    global lines, deferred\n"
    "    tree = compile(data, path, 'exec', flags=_ast.PyCF_ONLY_AST)\n"
    /* Use the validated code flags for this source. Unparse syntax only,
     * without resolving or evaluating any of its annotation expressions. */
    "    deferred = compile(tree, path, 'exec').co_flags & 0x1000000\n"
    "    lines = [0]\n"
    "    for line in data.splitlines(True):\n"
    "        lines.append(lines[-1] + len(line))\n"
    "    record('root', tree)\n"
    /* Isolated CPython loads warnings on its first diagnostic. In that case
       leave this tree uncached. Once loaded, reset the warning registry per
       source so repeated warnings still reach stderr and bypass the cache. */
    "def describe(data, path):\n"
    "    # Introspection is requested after the linker has seen all the imports.\n"
    "    # Source diagnostics have already been reported by the syntax pass.\n"
    "    import json, warnings\n"
    "    with warnings.catch_warnings():\n"
    "        warnings.simplefilter('ignore')\n"
    "        tree = compile(data, path, 'exec', flags=_ast.PyCF_ONLY_AST)\n"
    "        root = compile(tree, path, 'exec')\n"
    "    starts = [0]\n"
    "    for line in data.splitlines(True):\n"
    "        starts.append(starts[-1] + len(line))\n"
    "    def offset(node):\n"
    "        return starts[node.lineno - 1] + node.col_offset\n"
    "    definitions = {}\n"
    "    def visit(node):\n"
    "        if isinstance(node, _ast.GeneratorExp):\n"
    "            definitions.setdefault(('<genexpr>', node.lineno), []).append(node)\n"
    "        if isinstance(node, (_ast.FunctionDef, _ast.AsyncFunctionDef, "
    "_ast.Lambda)):\n"
    "            first = (getattr(node, 'decorator_list', None) or [node])[0].lineno\n"
    "            key = (getattr(node, 'name', '<lambda>'), first)\n"
    "            definitions.setdefault(key, []).append(node)\n"
    "        for key in node._fields:\n"
    "            value = getattr(node, key, None)\n"
    "            if isinstance(value, _ast.AST): visit(value)\n"
    "            elif isinstance(value, list):\n"
    "                for item in value:\n"
    "                    if isinstance(item, _ast.AST): visit(item)\n"
    "    visit(tree)\n"
    "    records = []\n"
    "    def constant(x):\n"
    "        if type(x) is type(root): return ['code', describe_code(x)]\n"
    "        if type(x) is bytes: return ['bytes', list(x)]\n"
    "        if type(x) is int: return ['int', hex(abs(x)), x < 0]\n"
    "        if type(x) is float: return ['float', repr(x)]\n"
    "        if type(x) is complex: return ['complex', repr(x.real), repr(x.imag)]\n"
    "        if x is ...: return ['ellipsis']\n"
    "        if type(x) in (tuple, frozenset):\n"
    "            values = [constant(item) for item in x]\n"
    "            if type(x) is frozenset: values.sort(key=repr)\n"
    "            return [type(x).__name__, values]\n"
    "        return x\n"
    "    def describe_code(code):\n"
    "        names = ('name', 'qualname', 'filename', 'firstlineno', 'argcount',\n"
    "                 'posonlyargcount', 'kwonlyargcount', 'nlocals', 'flags', "
    "'stacksize',\n"
    "                 'names', 'varnames', 'cellvars', 'freevars')\n"
    "        fields = {'co_'+k:getattr(code, 'co_'+k) for k in names}\n"
    "        for k in ('co_code', 'co_linetable', 'co_exceptiontable', 'co_lnotab'):\n"
    "            fields[k] = list(getattr(code, k))\n"
    "        lines, positions = list(code.co_lines()), list(code.co_positions())\n"
    "        nodes = definitions.get((code.co_name, code.co_firstlineno))\n"
    "        location = None\n"
    "        if nodes:\n"
    "            # Lambdas on one line can have the same qualified name. Match the\n"
    "            # body position rather than the order of defaults and nested scopes.\n"
    "            chosen = nodes[0]\n"
    "            if len(nodes) > 1 and isinstance(chosen, _ast.Lambda):\n"
    "                points = {(line, col) for line, _, col, _ in positions if col}\n"
    "                matches = [n for n in nodes if (n.body.lineno, n.body.col_offset) "
    "in points]\n"
    "                if matches: chosen = min(matches, key=offset)\n"
    "            if len(nodes) > 1 and isinstance(chosen, _ast.GeneratorExp):\n"
    "                points = {(line, col) for line, _, col, _ in positions if col}\n"
    "                matches = [n for n in nodes if (n.elt.lineno, n.elt.col_offset) "
    "in points]\n"
    "                if matches: chosen = min(matches, key=offset)\n"
    "            nodes.remove(chosen)\n"
    "            location = offset(chosen)\n"
    "        values = [constant(x) for x in code.co_consts]\n"
    "        records.append([location, fields, values, lines, positions])\n"
    "        return len(records) - 1\n"
    "    with warnings.catch_warnings():\n"
    "        warnings.simplefilter('ignore', DeprecationWarning)\n"
    "        describe_code(root)\n"
    "    emit('description root 0\\n')\n"
    "    record('metadata', json.dumps(records, separators=(',', ':')), True)\n"
    "    for location, fields, *_ in records:\n"
    "        if location is None: continue\n"
    "        if fields['co_cellvars'] or fields['co_freevars']:\n"
    "            emit(f'scope closure {location}\\n')\n"
    "            for name in fields['co_cellvars']: record('cell', name)\n"
    "            for name in fields['co_freevars']: record('free', name)\n"
    "            emit('\\n')\n"
    "    emit('\\n')\n"
    "def module_names(data, path):\n"
    "    emit('root ModuleNames 0\\n')\n"
    "    record('builtin_module_names', sys.builtin_module_names, True)\n"
    "    record('stdlib_module_names', sorted(sys.stdlib_module_names), True)\n"
    "    emit('\\n')\n"
    "def startup(data, path):\n"
    "    # The parser itself disables site initialization. Linked applications\n"
    "    # provide the site builtins in the isolated application profile.\n"
    "    emit('root Startup 0\\n')\n"
    "    for key in ('abiflags', 'api_version', 'dont_write_bytecode', 'platlibdir', "
    "'pycache_prefix'):\n"
    "        if hasattr(sys, key): record(key, getattr(sys, key), True)\n"
    "    for key in ('debug', 'inspect', 'interactive', 'optimize', "
    "'dont_write_bytecode',\n"
    "                'no_user_site', 'no_site', 'ignore_environment', 'verbose', "
    "'bytes_warning',\n"
    "                'quiet', 'hash_randomization', 'isolated', 'dev_mode', "
    "'utf8_mode',\n"
    "                'warn_default_encoding', 'safe_path', 'int_max_str_digits', "
    "'gil'):\n"
    "        if hasattr(sys.flags, key):\n"
    "            record('flag_' + key, 0 if key == 'no_site' else getattr(sys.flags, "
    "key), True)\n"
    "    emit('\\n')\n"
    "def request(data, path):\n"
    "    if 'warnings' not in sys.modules:\n"
    "        parse(data, path)\n"
    "        if 'warnings' in sys.modules: print('warning')\n"
    "        return\n"
    "    import warnings\n"
    "    with warnings.catch_warnings():\n"
    "        warned = False\n"
    "        show = warnings.showwarning\n"
    "        def warning(*args, **kwargs):\n"
    "            nonlocal warned\n"
    "            warned = True\n"
    "            show(*args, **kwargs)\n"
    "        warnings.showwarning = warning\n"
    "        parse(data, path)\n"
    "        if warned: print('warning')\n"
#if defined(__linux__) && !defined(ZIRAN_COMPILER_ZX)
    "stream = sys.stdin.buffer\n"
    "for header in stream:\n"
    "    size, length, metadata = map(int, header.split())\n"
    "    path = stream.read(size).decode(sys.getfilesystemencoding(),\n"
    "                                    'surrogateescape')\n"
    "    data = stream.read(length)\n"
    "    if len(data) != length: raise EOFError('incomplete Python source')\n"
    "    (request, describe, startup, module_names)[metadata](data, path)\n"
    "    del data\n"
    "    emit('\\0')\n"
    "    sys.stdout.flush()\n"
#else
    "(request, describe, startup, "
    "module_names)[int(sys.argv[2])](sys.stdin.buffer.read(), "
    "sys.argv[1])\n"
#endif
    ;

#ifdef ZIRAN_COMPILER_ZX
#include "../../../platform/files.h"
int compiler_capture_request(char *const argv[], const char *input, size_t length,
                             ZiranProcessResult *result);
#else
#include "syntax_cache.h"
#endif

#if defined(__linux__) && !defined(ZIRAN_COMPILER_ZX)
typedef struct ParsedSource {
  PythonCacheEntry cache;
  char *bytes;
  size_t length;
  struct ParsedSource *next;
} ParsedSource;

typedef struct PythonParser {
  ZiranChannel channel;
  ParsedSource *pending;
  int failed, close_error;
} PythonParser;

static void python_parser_finish(Arena *arena) {
  PythonParser *parser = arena->python_parser;
  if (parser) {
    parser->close_error = ziran_channel_finish(&parser->channel) != 0;
  }
}

/* Do not publish a partial cache when the parser sends a final response
   but fails before exiting. Each source has a separate warning marker. */
static void python_parser_wait(Arena *arena) {
  PythonParser *parser = arena->python_parser;
  if (!parser) {
    return;
  }
  int failed =
      ziran_channel_wait(&parser->channel) || parser->failed || parser->close_error;
  arena->python_parser = NULL;
  for (ParsedSource *item = parser->pending; item; item = item->next) {
    if (!failed) {
      python_cache_write(arena, &item->cache, item->bytes, item->length);
    }
    free(item->bytes);
  }
  if (failed && !parser->failed) {
    zx_error("Python parser failed during shutdown");
  }
}
#endif

static Tree *decode(Python *p, char **input, unsigned depth) {
  if (depth > 600) {
    source_error(p->source, 0, "Python tree too deep");
  }
  Tree *node = source_alloc(p->arena, sizeof *node);
  char *line = *input, *end = strchr(line, '\n');
  if (!end) {
    source_error(p->source, 0, "incomplete Python syntax tree");
  }
  *end = 0;
  *input = end + 1;
  char *kind = strchr(line, ' '), *offset = kind ? strchr(kind + 1, ' ') : NULL;
  if (!offset) {
    source_error(p->source, 0, "invalid Python syntax tree");
  }
  *kind++ = 0;
  *offset++ = 0;
  node->field = line;
  node->kind = kind;
  node->offset = strtoul(offset, &end, 10);
  node->text = *end == ' ' ? end + 1 : "";
  Tree **tail = &node->child;
  while (**input != '\n') {
    *tail = decode(p, input, depth + 1);
    tail = &(*tail)->next;
  }
  (*input)++;
  return node;
}

enum PythonRequest { PY_SYNTAX, PY_CODE, PY_STARTUP, PY_MODULE_NAMES };

static Tree *parse_request(Python *p, enum PythonRequest metadata) {
  Source *s = p->source;
  char *input;
#ifndef ZIRAN_COMPILER_ZX
  PythonCacheEntry cache = {0};
  input = metadata == PY_SYNTAX ? python_syntax_read(s, &cache) : NULL;
  if (input) {
    return decode(p, &input, 0);
  }
#endif
  size_t length = metadata == PY_SYNTAX || metadata == PY_CODE ? s->length : 0;
  ZiranProcessResult result = {0};
#if defined(__linux__) && !defined(ZIRAN_COMPILER_ZX)
  /* Request only the exact sources reached by the linker. The two byte
     counts cover paths containing newlines, overlays and encoded sources.
     Names and escaped literals in a reply cannot contain a raw NUL. */
  PythonParser *session = p->arena->python_parser;
  if (!session) {
    const char *argv[] = {"python3", "-I", "-S", "-c", grammar, NULL};
    session = source_alloc(p->arena, sizeof *session);
    if (ziran_channel_open(&session->channel, argv)) {
      source_error(s, 0, "Python frontend requires python3 on PATH");
    }
    p->arena->python_parser = session;
  }
  ZiranChannel *parser = &session->channel;
  char header[64];
  size_t path_size = strlen(s->path);
  int n =
      snprintf(header, sizeof header, "%zu %zu %d\n", path_size, length, (int)metadata);
  if (n < 0 || (size_t)n >= sizeof header || ziran_channel_send(parser, header, n) ||
      ziran_channel_send(parser, s->path, path_size) ||
      (length && ziran_channel_send(parser, s->text, length)) ||
      ziran_channel_receive(parser, &result.output, &result.length)) {
    session->failed = 1;
    python_parser_finish(p->arena);
    python_parser_wait(p->arena);
    source_error(s, 0, "Python parser rejected source");
  }
#else
  char mode[] = {(char)('0' + metadata), 0};
#ifdef ZIRAN_COMPILER_ZX
  char *argv[] = {"python3", "-I", "-S", "-c", (char *)grammar, (char *)s->path, mode, NULL};
  int failed = compiler_capture_request(argv, s->text, length, &result);
#else
  FILE *file = host_stream_input(s->text, length);
  if (!file) {
    source_error(s, 0, "cannot prepare Python input");
  }
  const char *argv[] = {"python3", "-I", "-S", "-c", grammar, s->path, mode, NULL};
  ZiranProcess process = {.argv = argv, .input = file, .capture_output = 1};
  int failed = ziran_process_run(&process, &result);
  fclose(file);
#endif
  if (failed) {
    source_error(s, 0, "Python frontend requires python3 on PATH");
  }
  if (result.status) {
    free(result.output);
    source_error(s, 0, "Python parser rejected source");
  }
#endif
  input = source_text(p->arena, result.output, result.length);
  Tree *tree = decode(p, &input, 0);
#ifndef ZIRAN_COMPILER_ZX
  /* Never suppress diagnostics on the next build. */
  if (!*input && cache.path) {
#if defined(__linux__) && !defined(ZIRAN_COMPILER_ZX)
    ParsedSource *item = source_alloc(p->arena, sizeof *item);
    *item = (ParsedSource){cache, result.output, result.length, session->pending};
    session->pending = item;
    return tree;
#else
    python_cache_write(p->arena, &cache, result.output, result.length);
#endif
  }
#endif
  free(result.output);
  return tree;
}

static Tree *parse_tree(Python *p) {
  return parse_request(p, PY_SYNTAX);
}

static int is(Tree *n, const char *kind) {
  return n && !strcmp(n->kind, kind);
}

static Tree *find(Tree *n, const char *name) {
  for (; n; n = n->next) {
    if (!strcmp(n->field, name)) {
      return n;
    }
  }
  return NULL;
}

static Tree *field(Tree *n, const char *name) {
  return n ? find(n->child, name) : NULL;
}

static Tree *more(Tree *n) {
  return n ? find(n->next, n->field) : NULL;
}

static const char *text(Tree *n, const char *key) {
  Tree *value = field(n, key);
  return value ? value->text : "";
}

static int count(Tree *n) {
  int length = 0;
  for (; n; n = more(n)) {
    length++;
  }
  return length;
}

static _Noreturn void unsupported(Python *p, Tree *n, const char *what) {
  source_error(p->source, n->offset, "Python: unsupported %s (%s)", what, n->kind);
}

static void emit(Python *p, const char *fmt, ...) {
  va_list args, copy;
  va_start(args, fmt);
  va_copy(copy, args);
  int size = vsnprintf(NULL, 0, fmt, copy);
  va_end(copy);
  size_t used = p->generated->length;
  if (size < 0 || used + size >= SIZE_MAX / 2) {
    source_error(p->source, 0, "Python module too large");
  }
  if (used + size + 1 > p->capacity) {
    p->capacity = 2 * (used + size + 1024);
    char *buffer = source_alloc(p->arena, p->capacity);
    if (used) {
      memcpy(buffer, p->buffer, used);
    }
    p->buffer = buffer;
  }
  vsnprintf(p->buffer + used, size + 1, fmt, args);
  va_end(args);
  p->generated->length += size;
}

static void mark(Python *p, Tree *n) {
  /* Library files keep no positions: their functions answer for no source line,
     which is what the traceback library itself relies on. */
  const char *at = p->source ? p->source->path : NULL;
  if (at && strstr(at, "/modules/python/library/")) {
    return;
  }
  SourcePosition *pos = source_alloc(p->arena, sizeof *pos);
  *pos = (SourcePosition){p->arena->positions, p->generated, p->source,
                          p->generated->length, n->offset};
  p->arena->positions = pos;
}

static unsigned line_at(const Source *source, size_t offset) {
  unsigned line = 1;
  for (size_t i = 0; i < offset && i < source->length; i++) {
    line += source->text[i] == '\n';
  }
  return line;
}

static Binding *lookup(ScopePy *scope, const char *name) {
  for (Binding *b = scope->bindings; b; b = b->next) {
    if (!strcmp(name, b->name)) {
      return b;
    }
  }
  return NULL;
}

/* NAMES has a space before and after every name. */
static int listed(const char *names, const char *name) {
  size_t length = strlen(name);
  if (!length) {
    return 0;
  }
  for (const char *at = strstr(names, name); at; at = strstr(at + 1, name)) {
    if (at != names && at[-1] == ' ' && at[length] == ' ') {
      return 1;
    }
  }
  return 0;
}

/* The scope that ID belongs to. A class body is seen only from itself. */
static ScopePy *name_scope(Python *p, const char *id) {
  for (ScopePy *s = p->scope; s; s = s->parent) {
    if ((!s->class_name || s == p->scope) && lookup(s, id)) {
      return s;
    }
  }
  return NULL;
}

/* The scope that keeps the variable, behind `global` and `nonlocal`. */
static ScopePy *name_owner(Python *p, const char *id) {
  ScopePy *scope = name_scope(p, id);
  Binding *b = scope ? lookup(scope, id) : NULL;
  while (b && b->outer && !b->parameter && scope->parent) {
    int global = b->global;
    do {
      scope = scope->parent;
      b = scope->class_name || (global && scope->parent) ? NULL : lookup(scope, id);
    } while (!b && scope->parent);
  }
  return scope;
}

static const char *variables(ScopePy *scope) {
  return scope && scope->prefix ? scope->prefix : "$v_";
}

static void bind_name(Python *p, const char *name, int outer) {
  if (!*name) {
    return;
  }
  Binding *b = lookup(p->scope, name);
  if (!b) {
    b = source_alloc(p->arena, sizeof *b);
    *b = (Binding){.name = name, .next = p->scope->bindings};
    p->scope->bindings = b;
  }
  b->outer |= outer;
}

static int function(Tree *n) {
  return is(n, "FunctionDef") || is(n, "AsyncFunctionDef") || is(n, "Lambda");
}

static int yields(Tree *body) {
  for (Tree *n = body; n; n = n->next) {
    if (is(n, "Yield") || is(n, "YieldFrom")) {
      return 1;
    }
    if (!function(n) && !is(n, "ClassDef") && yields(n->child)) {
      return 1;
    }
  }
  return 0;
}

#include "async_calls.h"

static int comprehension(Tree *n) {
  return field(n, "generators") != NULL;
}

static const char *tk_module(const char *module) {
  static const char *const names[] = {"tkinter",
                                      "tkinter.ttk",
                                      "tkinter.constants",
                                      "tkinter.messagebox",
                                      "tkinter.filedialog",
                                      "tkinter.font",
                                      NULL};
  for (size_t i = 0; names[i]; ++i) {
    if (!strcmp(names[i], module)) {
      return names[i] + strlen("tkinter");
    }
  }
  return NULL;
}

static const char *const *tk_names(const char *suffix) {
  if (!*suffix) {
    return tk_exports;
  }
  if (!strcmp(suffix, ".ttk")) {
    return ttk_exports;
  }
  if (!strcmp(suffix, ".constants")) {
    return tk_constants;
  }
  return NULL;
}

static const char *const errno_names[] = {"errorcode",
#define PY_ERROR_CODE(name) #name,
#include "error_codes.h"
#undef PY_ERROR_CODE
                                          NULL};

static const int errno_values[] = {
#define PY_ERROR_CODE(name) name,
#include "error_codes.h"
#undef PY_ERROR_CODE
};

/* Use the same ordered __all__ for lexical bindings, import execution and
 * module introspection. A module may also expose names outside __all__. */
static const char *const *library_exports(const char *module) {
  /* stat reexports the accelerator after defining the additional file flags. */
  static const char *const stat_names[] = {"FILE_ATTRIBUTE_ARCHIVE",
                                           "FILE_ATTRIBUTE_COMPRESSED",
                                           "FILE_ATTRIBUTE_DEVICE",
                                           "FILE_ATTRIBUTE_DIRECTORY",
                                           "FILE_ATTRIBUTE_ENCRYPTED",
                                           "FILE_ATTRIBUTE_HIDDEN",
                                           "FILE_ATTRIBUTE_INTEGRITY_STREAM",
                                           "FILE_ATTRIBUTE_NORMAL",
                                           "FILE_ATTRIBUTE_NOT_CONTENT_INDEXED",
                                           "FILE_ATTRIBUTE_NO_SCRUB_DATA",
                                           "FILE_ATTRIBUTE_OFFLINE",
                                           "FILE_ATTRIBUTE_READONLY",
                                           "FILE_ATTRIBUTE_REPARSE_POINT",
                                           "FILE_ATTRIBUTE_SPARSE_FILE",
                                           "FILE_ATTRIBUTE_SYSTEM",
                                           "FILE_ATTRIBUTE_TEMPORARY",
                                           "FILE_ATTRIBUTE_VIRTUAL",
                                           "SF_RESTRICTED",
                                           "SF_APPEND",
                                           "SF_ARCHIVED",
                                           "SF_DATALESS",
                                           "SF_FIRMLINK",
                                           "SF_IMMUTABLE",
                                           "SF_NOUNLINK",
                                           "SF_SETTABLE",
                                           "SF_SNAPSHOT",
                                           "ST_ATIME",
                                           "ST_CTIME",
                                           "ST_DEV",
                                           "ST_GID",
                                           "ST_INO",
                                           "ST_MODE",
                                           "ST_MTIME",
                                           "ST_NLINK",
                                           "ST_SIZE",
                                           "ST_UID",
                                           "S_ENFMT",
                                           "S_IEXEC",
                                           "S_IFBLK",
                                           "S_IFCHR",
                                           "S_IFDIR",
                                           "S_IFDOOR",
                                           "S_IFIFO",
                                           "S_IFLNK",
                                           "S_IFMT",
                                           "S_IFPORT",
                                           "S_IFREG",
                                           "S_IFSOCK",
                                           "S_IFWHT",
                                           "S_IMODE",
                                           "S_IREAD",
                                           "S_IRGRP",
                                           "S_IROTH",
                                           "S_IRUSR",
                                           "S_IRWXG",
                                           "S_IRWXO",
                                           "S_IRWXU",
                                           "S_ISBLK",
                                           "S_ISCHR",
                                           "S_ISDIR",
                                           "S_ISDOOR",
                                           "S_ISFIFO",
                                           "S_ISGID",
                                           "S_ISLNK",
                                           "S_ISPORT",
                                           "S_ISREG",
                                           "S_ISSOCK",
                                           "S_ISUID",
                                           "S_ISVTX",
                                           "S_ISWHT",
                                           "S_IWGRP",
                                           "S_IWOTH",
                                           "S_IWRITE",
                                           "S_IWUSR",
                                           "S_IXGRP",
                                           "S_IXOTH",
                                           "S_IXUSR",
                                           "UF_APPEND",
                                           "UF_COMPRESSED",
                                           "UF_DATAVAULT",
                                           "UF_HIDDEN",
                                           "UF_IMMUTABLE",
                                           "UF_NODUMP",
                                           "UF_NOUNLINK",
                                           "UF_OPAQUE",
                                           "UF_SETTABLE",
                                           "UF_TRACKED",
                                           "filemode",
                                           NULL};
  static const char *const mimetypes_names[] = {
      "knownfiles",      "inited",          "MimeTypes",
      "guess_type",      "guess_file_type", "guess_all_extensions",
      "guess_extension", "add_type",        "init",
      "read_mime_types", "suffix_map",      "encodings_map",
      "types_map",       "common_types",    NULL};
  static const char *const abc_core_names[] = {"get_cache_token", NULL};
  static const char *const abc_names[] = {"abstractmethod",
                                          "abstractclassmethod",
                                          "abstractstaticmethod",
                                          "abstractproperty",
                                          "get_cache_token",
                                          "ABCMeta",
                                          "update_abstractmethods",
                                          "ABC",
                                          NULL};
  static const char *const cmath_names[] = {
      "acos", "acosh", "asin", "asinh", "atan",    "atanh",    "cos",   "cosh",
      "e",    "exp",   "inf",  "infj",  "isclose", "isfinite", "isinf", "isnan",
      "log",  "log10", "nan",  "nanj",  "phase",   "pi",       "polar", "rect",
      "sin",  "sinh",  "sqrt", "tan",   "tanh",    "tau",      NULL};
  static const char *const enum_names[] = {"Enum",
                                           "IntEnum",
                                           "StrEnum",
                                           "Flag",
                                           "IntFlag",
                                           "ReprEnum",
                                           "EnumType",
                                           "EnumMeta",
                                           "auto",
                                           "unique",
                                           "member",
                                           "nonmember",
                                           "property",
                                           "FlagBoundary",
                                           "EnumCheck",
                                           "STRICT",
                                           "CONFORM",
                                           "EJECT",
                                           "KEEP",
                                           "UNIQUE",
                                           "CONTINUOUS",
                                           "NAMED_FLAGS",
                                           "verify",
                                           "EnumDict",
                                           "global_enum",
                                           "global_enum_repr",
                                           "global_flag_repr",
                                           "global_str",
                                           "pickle_by_enum_name",
                                           "pickle_by_global_name",
                                           NULL};
  static const char *const pprint_names[] = {"pprint",      "pformat",  "isreadable",
                                             "isrecursive", "saferepr", "PrettyPrinter",
                                             "pp",          NULL};
  static const char *const ipaddress_names[] = {
      "ip_address",         "ip_network",
      "ip_interface",       "IPv4Address",
      "IPv6Address",        "IPv4Interface",
      "IPv6Interface",      "IPv4Network",
      "IPv6Network",        "AddressValueError",
      "NetmaskValueError",  "v4_int_to_packed",
      "v6_int_to_packed",   "summarize_address_range",
      "collapse_addresses", "get_mixed_type_key",
      "IPV4LENGTH",         "IPV6LENGTH",
      "functools",          NULL};
  static const char *const configparser_names[] = {"NoSectionError",
                                                   "DuplicateOptionError",
                                                   "DuplicateSectionError",
                                                   "NoOptionError",
                                                   "InterpolationError",
                                                   "InterpolationDepthError",
                                                   "InterpolationMissingOptionError",
                                                   "InterpolationSyntaxError",
                                                   "ParsingError",
                                                   "MissingSectionHeaderError",
                                                   "MultilineContinuationError",
                                                   "ConfigParser",
                                                   "RawConfigParser",
                                                   "Interpolation",
                                                   "BasicInterpolation",
                                                   "ExtendedInterpolation",
                                                   "SectionProxy",
                                                   "ConverterMapping",
                                                   "DEFAULTSECT",
                                                   "MAX_INTERPOLATION_DEPTH",
                                                   "UNNAMED_SECTION",
                                                   NULL};
  static const char *const tomllib_names[] = {"loads", "load", "TOMLDecodeError", NULL};
  static const char *const ntpath_names[] = {"normcase",
                                             "isabs",
                                             "join",
                                             "splitdrive",
                                             "splitroot",
                                             "split",
                                             "splitext",
                                             "basename",
                                             "dirname",
                                             "commonprefix",
                                             "getsize",
                                             "getmtime",
                                             "getatime",
                                             "getctime",
                                             "islink",
                                             "exists",
                                             "lexists",
                                             "isdir",
                                             "isfile",
                                             "ismount",
                                             "isreserved",
                                             "expanduser",
                                             "expandvars",
                                             "normpath",
                                             "abspath",
                                             "curdir",
                                             "pardir",
                                             "sep",
                                             "pathsep",
                                             "defpath",
                                             "altsep",
                                             "extsep",
                                             "devnull",
                                             "realpath",
                                             "supports_unicode_filenames",
                                             "relpath",
                                             "samefile",
                                             "sameopenfile",
                                             "samestat",
                                             "commonpath",
                                             "isjunction",
                                             "isdevdrive",
                                             "ALLOW_MISSING",
                                             NULL};
  static const char *const glob_names[] = {"glob", "iglob", "escape", "translate",
                                           NULL};
  static const char *const filecmp_names[] = {
      "clear_cache", "cmp", "dircmp", "cmpfiles", "DEFAULT_IGNORES", NULL};
  static const char *const fileinput_names[] = {
      "input",           "close",        "nextfile",    "filename", "lineno",
      "filelineno",      "fileno",       "isfirstline", "isstdin",  "FileInput",
      "hook_compressed", "hook_encoded", NULL};
  static const char *const linecache_names[] = {"getline", "clearcache", "checkcache",
                                                "lazycache", NULL};
  static const char *const py_abc_names[] = {"ABCMeta", "get_cache_token", NULL};
  static const char *const statistics_helper_names[] = {NULL};
  static const char *const collection_names[] = {
      "ChainMap",   "Counter",     "OrderedDict", "UserDict",   "UserList",
      "UserString", "defaultdict", "deque",       "namedtuple", NULL};
  static const char *const collection_protocols[] = {
      "Awaitable",  "Coroutine",  "AsyncIterable",  "AsyncIterator",   "AsyncGenerator",
      "Hashable",   "Iterable",   "Iterator",       "Generator",       "Reversible",
      "Sized",      "Container",  "Callable",       "Collection",      "Set",
      "MutableSet", "Mapping",    "MutableMapping", "MappingView",     "KeysView",
      "ItemsView",  "ValuesView", "Sequence",       "MutableSequence", "ByteString",
      "Buffer",     NULL};
  static const char *const time_names[] = {"CLOCK_BOOTTIME",
                                           "CLOCK_MONOTONIC",
                                           "CLOCK_MONOTONIC_RAW",
                                           "CLOCK_PROCESS_CPUTIME_ID",
                                           "CLOCK_REALTIME",
                                           "CLOCK_TAI",
                                           "CLOCK_THREAD_CPUTIME_ID",
                                           "altzone",
                                           "asctime",
                                           "clock_getres",
                                           "clock_gettime",
                                           "clock_gettime_ns",
                                           "clock_settime",
                                           "clock_settime_ns",
                                           "ctime",
                                           "daylight",
                                           "get_clock_info",
                                           "gmtime",
                                           "localtime",
                                           "mktime",
                                           "monotonic",
                                           "monotonic_ns",
                                           "perf_counter",
                                           "perf_counter_ns",
                                           "process_time",
                                           "process_time_ns",
                                           "pthread_getcpuclockid",
                                           "sleep",
                                           "strftime",
                                           "strptime",
                                           "struct_time",
                                           "thread_time",
                                           "thread_time_ns",
                                           "time",
                                           "time_ns",
                                           "timezone",
                                           "tzname",
                                           "tzset",
                                           NULL};
  static const char *const strptime_names[] = {NULL};
  static const char *const core_typing_names[] = {
      "Generic",       "NoDefault",       "ParamSpec",
      "ParamSpecArgs", "ParamSpecKwargs", "TypeAliasType",
      "TypeVar",       "TypeVarTuple",    NULL};
  static const char *const typing_names[] = {"ForwardRef",
                                             "Any",
                                             "Never",
                                             "NoReturn",
                                             "Self",
                                             "LiteralString",
                                             "TypeAlias",
                                             "ClassVar",
                                             "Final",
                                             "Required",
                                             "NotRequired",
                                             "ReadOnly",
                                             "TypeGuard",
                                             "TypeIs",
                                             "Unpack",
                                             "Pattern",
                                             "Match",
                                             "IO",
                                             "BinaryIO",
                                             "TextIO",
                                             "Concatenate",
                                             "List",
                                             "Dict",
                                             "Tuple",
                                             "Set",
                                             "FrozenSet",
                                             "Type",
                                             "Counter",
                                             "Deque",
                                             "DefaultDict",
                                             "OrderedDict",
                                             "ChainMap",
                                             "Awaitable",
                                             "Coroutine",
                                             "AsyncIterable",
                                             "AsyncIterator",
                                             "Iterable",
                                             "Iterator",
                                             "Reversible",
                                             "Container",
                                             "Collection",
                                             "AbstractSet",
                                             "MutableSet",
                                             "Mapping",
                                             "MutableMapping",
                                             "Sequence",
                                             "MutableSequence",
                                             "ByteString",
                                             "MappingView",
                                             "KeysView",
                                             "ItemsView",
                                             "ValuesView",
                                             "Generator",
                                             "AsyncGenerator",
                                             "Hashable",
                                             "Sized",
                                             "TypeVar",
                                             "NoDefault",
                                             "ParamSpec",
                                             "TypeVarTuple",
                                             "ParamSpecArgs",
                                             "ParamSpecKwargs",
                                             "TypeAliasType",
                                             "Generic",
                                             "Union",
                                             "Optional",
                                             "Literal",
                                             "Annotated",
                                             "get_origin",
                                             "get_args",
                                             "get_type_hints",
                                             "NewType",
                                             "Callable",
                                             "AnyStr",
                                             "Text",
                                             "ContextManager",
                                             "AsyncContextManager",
                                             "Protocol",
                                             "runtime_checkable",
                                             "is_protocol",
                                             "get_protocol_members",
                                             "SupportsInt",
                                             "SupportsFloat",
                                             "SupportsComplex",
                                             "SupportsBytes",
                                             "SupportsIndex",
                                             "SupportsAbs",
                                             "SupportsRound",
                                             "NamedTuple",
                                             "TypedDict",
                                             "is_typeddict",
                                             "overload",
                                             "get_overloads",
                                             "clear_overloads",
                                             "assert_never",
                                             "reveal_type",
                                             "dataclass_transform",
                                             "TYPE_CHECKING",
                                             "cast",
                                             "assert_type",
                                             "final",
                                             "override",
                                             "no_type_check",
                                             "no_type_check_decorator",
                                             NULL};
  static const char *const types_names[] = {"SimpleNamespace",
                                            "MappingProxyType",
                                            "GenericAlias",
                                            "UnionType",
                                            "NoneType",
                                            "EllipsisType",
                                            "NotImplementedType",
                                            "FunctionType",
                                            "LambdaType",
                                            "MethodType",
                                            "BuiltinFunctionType",
                                            "BuiltinMethodType",
                                            "GetSetDescriptorType",
                                            "MemberDescriptorType",
                                            "GeneratorType",
                                            "AsyncGeneratorType",
                                            "CoroutineType",
                                            "CellType",
                                            "ModuleType",
                                            "new_class",
                                            "resolve_bases",
                                            "prepare_class",
                                            "get_original_bases",
                                            "DynamicClassAttribute",
                                            "CodeType",
                                            "FrameType",
                                            "TracebackType",
                                            NULL};
  static const char *const dataclasses_names[] = {
      "dataclass",    "field",   "Field",          "FrozenInstanceError",
      "InitVar",      "KW_ONLY", "MISSING",        "fields",
      "asdict",       "astuple", "make_dataclass", "replace",
      "is_dataclass", NULL};
  static const char *const array_names[] = {"array", "ArrayType", "typecodes", NULL};
  static const char *const decimal_names[] = {"Decimal",
                                              "MAX_PREC",
                                              "MAX_EMAX",
                                              "MIN_EMIN",
                                              "MIN_ETINY",
                                              "Context",
                                              "DecimalTuple",
                                              "getcontext",
                                              "setcontext",
                                              "localcontext",
                                              "DecimalException",
                                              "InvalidOperation",
                                              "DivisionByZero",
                                              "Inexact",
                                              "Rounded",
                                              "Subnormal",
                                              "Overflow",
                                              "Underflow",
                                              "Clamped",
                                              "FloatOperation",
                                              "ROUND_CEILING",
                                              "ROUND_FLOOR",
                                              "ROUND_DOWN",
                                              "ROUND_UP",
                                              "ROUND_HALF_UP",
                                              "ROUND_HALF_DOWN",
                                              "ROUND_HALF_EVEN",
                                              "ROUND_05UP",
                                              NULL};
  static const char *const pickle_names[] = {"PickleBuffer",
                                             "PickleError",
                                             "PicklingError",
                                             "UnpicklingError",
                                             "Pickler",
                                             "Unpickler",
                                             "dump",
                                             "dumps",
                                             "load",
                                             "loads",
                                             NULL};
  static const char *const pickle_published[] = {"PickleBuffer",
                                                 "PickleError",
                                                 "PicklingError",
                                                 "UnpicklingError",
                                                 "Pickler",
                                                 "Unpickler",
                                                 "dump",
                                                 "dumps",
                                                 "load",
                                                 "loads",
                                                 "HIGHEST_PROTOCOL",
                                                 "DEFAULT_PROTOCOL",
                                                 NULL};
  static const char *const pickletools_names[] = {"dis", "genops", "optimize", NULL};
  static const char *const fractions_names[] = {"Fraction", NULL};
  static const char *const numbers_names[] = {"Number",   "Complex",  "Real",
                                              "Rational", "Integral", NULL};
  static const char *const colorsys_names[] = {"rgb_to_yiq", "yiq_to_rgb", "rgb_to_hls",
                                               "hls_to_rgb", "rgb_to_hsv", "hsv_to_rgb",
                                               NULL};
  static const char *const fnmatch_names[] = {"filter", "fnmatch", "fnmatchcase",
                                              "translate", NULL};
  static const char *const keyword_names[] = {"iskeyword", "issoftkeyword", "kwlist",
                                              "softkwlist", NULL};
  static const char *const textwrap_names[] = {
      "TextWrapper", "wrap", "fill", "dedent", "indent", "shorten", NULL};
  /* CPython 3.13 token numbers follow the public names in order from
   * ENDMARKER through N_TOKENS. NT_OFFSET begins the parser range. */
  /* tokenize re-exports the same ordered vocabulary before its own API. */
#define PY_TOKEN_EXPORTS                                                               \
  "tok_name", "ISTERMINAL", "ISNONTERMINAL", "ISEOF", "EXACT_TOKEN_TYPES",             \
      "ENDMARKER", "NAME", "NUMBER", "STRING", "NEWLINE", "INDENT", "DEDENT", "LPAR",  \
      "RPAR", "LSQB", "RSQB", "COLON", "COMMA", "SEMI", "PLUS", "MINUS", "STAR",       \
      "SLASH", "VBAR", "AMPER", "LESS", "GREATER", "EQUAL", "DOT", "PERCENT",          \
      "LBRACE", "RBRACE", "EQEQUAL", "NOTEQUAL", "LESSEQUAL", "GREATEREQUAL", "TILDE", \
      "CIRCUMFLEX", "LEFTSHIFT", "RIGHTSHIFT", "DOUBLESTAR", "PLUSEQUAL", "MINEQUAL",  \
      "STAREQUAL", "SLASHEQUAL", "PERCENTEQUAL", "AMPEREQUAL", "VBAREQUAL",            \
      "CIRCUMFLEXEQUAL", "LEFTSHIFTEQUAL", "RIGHTSHIFTEQUAL", "DOUBLESTAREQUAL",       \
      "DOUBLESLASH", "DOUBLESLASHEQUAL", "AT", "ATEQUAL", "RARROW", "ELLIPSIS",        \
      "COLONEQUAL", "EXCLAMATION", "OP", "TYPE_IGNORE", "TYPE_COMMENT",                \
      "SOFT_KEYWORD", "FSTRING_START", "FSTRING_MIDDLE", "FSTRING_END", "COMMENT",     \
      "NL", "ERRORTOKEN", "ENCODING", "N_TOKENS", "NT_OFFSET"
  static const char *const token_names[] = {PY_TOKEN_EXPORTS, NULL};
  static const char *const tokenize_names[] = {PY_TOKEN_EXPORTS,
                                               "tokenize",
                                               "generate_tokens",
                                               "detect_encoding",
                                               "untokenize",
                                               "TokenInfo",
                                               "open",
                                               "TokenError",
                                               NULL};
#undef PY_TOKEN_EXPORTS
  static const char *const hashlib_names[] = {"md5",
                                              "sha1",
                                              "sha224",
                                              "sha256",
                                              "sha384",
                                              "sha512",
                                              "blake2b",
                                              "blake2s",
                                              "sha3_224",
                                              "sha3_256",
                                              "sha3_384",
                                              "sha3_512",
                                              "shake_128",
                                              "shake_256",
                                              "new",
                                              "algorithms_guaranteed",
                                              "algorithms_available",
                                              "file_digest",
                                              NULL};
  static const char *const sys_names[] = {"__stderr__",
                                          "__stdin__",
                                          "__stdout__",
                                          "abiflags",
                                          "addaudithook",
                                          "api_version",
                                          "audit",
                                          "argv",
                                          "builtin_module_names",
                                          "byteorder",
                                          "copyright",
                                          "_getframe",
                                          "displayhook",
                                          "dont_write_bytecode",
                                          "exc_info",
                                          "exception",
                                          "executable",
                                          "exit",
                                          "flags",
                                          "float_info",
                                          "float_repr_style",
                                          "get_coroutine_origin_tracking_depth",
                                          "get_int_max_str_digits",
                                          "getdefaultencoding",
                                          "getfilesystemencodeerrors",
                                          "getfilesystemencoding",
                                          "getrecursionlimit",
                                          "hash_info",
                                          "hexversion",
                                          "int_info",
                                          "intern",
                                          "is_finalizing",
                                          "maxsize",
                                          "maxunicode",
                                          "modules",
                                          "path",
                                          "platlibdir",
                                          "pycache_prefix",
                                          "set_coroutine_origin_tracking_depth",
                                          "set_int_max_str_digits",
                                          "setrecursionlimit",
                                          "stderr",
                                          "stdin",
                                          "stdlib_module_names",
                                          "stdout",
                                          "version",
                                          "version_info",
                                          "warnoptions",
                                          NULL};
  static const char *const operator_names[] = {
      "abs",         "add",     "and_",       "attrgetter", "call",         "concat",
      "contains",    "countOf", "delitem",    "eq",         "floordiv",     "ge",
      "getitem",     "gt",      "iadd",       "iand",       "iconcat",      "ifloordiv",
      "ilshift",     "imatmul", "imod",       "imul",       "index",        "indexOf",
      "inv",         "invert",  "ior",        "ipow",       "irshift",      "is_",
      "is_not",      "isub",    "itemgetter", "itruediv",   "ixor",         "le",
      "length_hint", "lshift",  "lt",         "matmul",     "methodcaller", "mod",
      "mul",         "ne",      "neg",        "not_",       "or_",          "pos",
      "pow",         "rshift",  "setitem",    "sub",        "truediv",      "truth",
      "xor",         NULL};
  static const char *const sha3_names[] = {
      "sha3_224", "sha3_256", "sha3_384", "sha3_512", "shake_128", "shake_256", NULL};
  static const char *const blake2_names[] = {"blake2b",
                                             "blake2s",
                                             "BLAKE2B_SALT_SIZE",
                                             "BLAKE2B_PERSON_SIZE",
                                             "BLAKE2B_MAX_KEY_SIZE",
                                             "BLAKE2B_MAX_DIGEST_SIZE",
                                             "BLAKE2S_SALT_SIZE",
                                             "BLAKE2S_PERSON_SIZE",
                                             "BLAKE2S_MAX_KEY_SIZE",
                                             "BLAKE2S_MAX_DIGEST_SIZE",
                                             NULL};
  static const char *const secrets_names[] = {
      "choice",        "randbelow",      "randbits",
      "SystemRandom",  "token_bytes",    "token_hex",
      "token_urlsafe", "compare_digest", NULL};
  static const char *const hmac_names[] = {
      "trans_5C", "trans_36", "digest_size",    "new",
      "digest",   "HMAC",     "compare_digest", NULL};
  static const char *const hashlib_low_names[] = {"new",
                                                  "HASH",
                                                  "HMAC",
                                                  "UnsupportedDigestmodError",
                                                  "openssl_md5",
                                                  "openssl_sha1",
                                                  "openssl_sha224",
                                                  "openssl_sha256",
                                                  "openssl_sha384",
                                                  "openssl_sha512",
                                                  "hmac_new",
                                                  "hmac_digest",
                                                  "compare_digest",
                                                  NULL};
  static const char *const md5_low_names[] = {"md5", "MD5Type", NULL};
  static const char *const sha1_low_names[] = {"sha1", "SHA1Type", NULL};
  static const char *const sha2_low_names[] = {"sha224",     "sha256",     "sha384",
                                               "sha512",     "SHA224Type", "SHA256Type",
                                               "SHA384Type", "SHA512Type", NULL};
  static const char *const uuid_names[] = {"UUID",
                                           "SafeUUID",
                                           "RESERVED_NCS",
                                           "RFC_4122",
                                           "RESERVED_MICROSOFT",
                                           "RESERVED_FUTURE",
                                           "uuid3",
                                           "uuid4",
                                           "uuid5",
                                           "NAMESPACE_DNS",
                                           "NAMESPACE_URL",
                                           "NAMESPACE_OID",
                                           "NAMESPACE_X500",
                                           "os",
                                           "sys",
                                           NULL};
  static const char *const wave_names[] = {"open", "Error", "Wave_read", "Wave_write",
                                           NULL};
  static const char *const zipfile_names[] = {
      "BadZipFile",   "BadZipfile", "error",      "ZIP_STORED", "ZIP_DEFLATED",
      "ZIP_BZIP2",    "ZIP_LZMA",   "is_zipfile", "ZipInfo",    "ZipFile",
      "LargeZipFile", "Path",       "PyZipFile",  NULL};
  static const char *const zipapp_names[] = {"ZipAppError", "create_archive",
                                             "get_interpreter", NULL};
  static const char *const tarfile_names[] = {"TarFile",
                                              "TarInfo",
                                              "is_tarfile",
                                              "TarError",
                                              "ReadError",
                                              "CompressionError",
                                              "StreamError",
                                              "ExtractError",
                                              "HeaderError",
                                              "ENCODING",
                                              "USTAR_FORMAT",
                                              "GNU_FORMAT",
                                              "PAX_FORMAT",
                                              "DEFAULT_FORMAT",
                                              "open",
                                              "FilterError",
                                              "AbsolutePathError",
                                              "OutsideDestinationError",
                                              "SpecialFileError",
                                              "AbsoluteLinkError",
                                              "LinkOutsideDestinationError",
                                              "LinkFallbackError",
                                              "fully_trusted_filter",
                                              "tar_filter",
                                              "data_filter",
                                              NULL};
  static const char *const shutil_names[] = {"copyfileobj",
                                             "copyfile",
                                             "copymode",
                                             "copystat",
                                             "copy",
                                             "copy2",
                                             "copytree",
                                             "move",
                                             "rmtree",
                                             "Error",
                                             "SpecialFileError",
                                             "ExecError",
                                             "make_archive",
                                             "get_archive_formats",
                                             "register_archive_format",
                                             "unregister_archive_format",
                                             "get_unpack_formats",
                                             "register_unpack_format",
                                             "unregister_unpack_format",
                                             "unpack_archive",
                                             "ignore_patterns",
                                             "chown",
                                             "which",
                                             "get_terminal_size",
                                             "SameFileError",
                                             "disk_usage",
                                             NULL};
  static const char *const plist_names[] = {"InvalidFileException",
                                            "FMT_XML",
                                            "FMT_BINARY",
                                            "load",
                                            "dump",
                                            "loads",
                                            "dumps",
                                            "UID",
                                            NULL};
  static const char *const gettext_names[] = {"NullTranslations",
                                              "GNUTranslations",
                                              "Catalog",
                                              "bindtextdomain",
                                              "find",
                                              "translation",
                                              "install",
                                              "textdomain",
                                              "dgettext",
                                              "dngettext",
                                              "gettext",
                                              "ngettext",
                                              "pgettext",
                                              "dpgettext",
                                              "npgettext",
                                              "dnpgettext",
                                              NULL};
  static const char *const wsgi_names[] = {"util", "headers", NULL};
  static const char *const wsgi_util_names[] = {
      "FileWrapper",     "guess_scheme",           "application_uri", "request_uri",
      "shift_path_info", "setup_testing_defaults", "is_hop_by_hop",   NULL};
  static const char *const wsgi_header_names[] = {"Headers", "re", "tspecials", NULL};
  static const char *const sched_names[] = {"scheduler", NULL};
  static const char *const rpc_names[] = {"client", NULL};
  static const char *const rpc_client_names[] = {"Error",
                                                 "Fault",
                                                 "ResponseError",
                                                 "Binary",
                                                 "DateTime",
                                                 "Boolean",
                                                 "boolean",
                                                 "MININT",
                                                 "MAXINT",
                                                 "Marshaller",
                                                 "Unmarshaller",
                                                 "ExpatParser",
                                                 "escape",
                                                 "getparser",
                                                 "dumps",
                                                 "loads",
                                                 "gzip",
                                                 "gzip_encode",
                                                 "gzip_decode",
                                                 "GzipDecodedResponse",
                                                 "base64",
                                                 "errno",
                                                 "expat",
                                                 "sys",
                                                 "time",
                                                 "MultiCall",
                                                 "MultiCallIterator",
                                                 "ProtocolError",
                                                 "Transport",
                                                 "SafeTransport",
                                                 "ServerProxy",
                                                 "Server",
                                                 "http",
                                                 "urllib",
                                                 NULL};
  static const char *const dbm_names[] = {"open", "whichdb", "error", NULL};
  static const char *const dumb_names[] = {"error", "open", NULL};
  static const char *const shelf_names[] = {"Shelf", "BsdDbShelf", "DbfilenameShelf",
                                            "open", NULL};
  static const char *const expat_names[] = {
      "sys",
      "model",
      "XML_PARAM_ENTITY_PARSING_NEVER",
      "XML_PARAM_ENTITY_PARSING_UNLESS_STANDALONE",
      "XML_PARAM_ENTITY_PARSING_ALWAYS",
      "XMLParserType",
      "errors",
      "native_encoding",
      "ParserCreate",
      "ExpatError",
      "error",
      "ErrorString",
      NULL};
  static const char *const accelerator_names[] = {
      "Element", "SubElement", "TreeBuilder", "XMLParser", "ParseError", NULL};
  static const char *const xml_names[] = {"etree", "parsers", NULL};
  static const char *const etree_names[] = {"ElementTree", NULL};
  static const char *const parser_names[] = {"expat", NULL};
  static const char *const tree_names[] = {"C14NWriterTarget",
                                           "canonicalize",
                                           "Comment",
                                           "Element",
                                           "ElementTree",
                                           "fromstring",
                                           "fromstringlist",
                                           "indent",
                                           "iselement",
                                           "iterparse",
                                           "parse",
                                           "ParseError",
                                           "PI",
                                           "ProcessingInstruction",
                                           "QName",
                                           "SubElement",
                                           "tostring",
                                           "TreeBuilder",
                                           "VERSION",
                                           "XML",
                                           "XMLID",
                                           "XMLParser",
                                           "XMLPullParser",
                                           "register_namespace",
                                           NULL};
  static const char *const tokenizer_names[] = {"TokenizerIter", NULL};
  static const char *const tabnanny_names[] = {"check", "NannyNag", "process_tokens",
                                               NULL};
  static const char *const nturl2path_names[] = {"url2pathname", "pathname2url", NULL};
  static const char *const quopri_names[] = {"encode", "decode", "encodestring",
                                             "decodestring", NULL};
  static const char *const reprlib_names[] = {"Repr", "repr", "recursive_repr", NULL};
  static const char *const getopt_names[] = {"GetoptError", "error", "getopt",
                                             "gnu_getopt", NULL};
  static const char *const graphlib_names[] = {"TopologicalSorter", "CycleError", NULL};
  static const char *const copy_names[] = {"Error", "copy", "deepcopy", "replace",
                                           NULL};
  static const char *const copyreg_names[] = {
      "pickle",           "constructor",           "add_extension",
      "remove_extension", "clear_extension_cache", NULL};
  static const char *const compat_pickle_names[] = {"IMPORT_MAPPING",
                                                    "REVERSE_IMPORT_MAPPING",
                                                    "NAME_MAPPING",
                                                    "REVERSE_NAME_MAPPING",
                                                    "PYTHON2_EXCEPTIONS",
                                                    "MULTIPROCESSING_EXCEPTIONS",
                                                    "PYTHON3_OSERROR_EXCEPTIONS",
                                                    "PYTHON3_IMPORTERROR_EXCEPTIONS",
                                                    NULL};
  static const char *const opcode_metadata_names[] = {
      "_specializations", "_specialized_opmap",      "opmap",
      "HAVE_ARGUMENT",    "MIN_INSTRUMENTED_OPCODE", NULL};
  static const char *const opcode_core_names[] = {"stack_effect",
                                                  "is_valid",
                                                  "has_arg",
                                                  "has_const",
                                                  "has_name",
                                                  "has_jump",
                                                  "has_free",
                                                  "has_local",
                                                  "has_exc",
                                                  "get_nb_ops",
                                                  "get_intrinsic1_descs",
                                                  "get_intrinsic2_descs",
                                                  "get_specialization_stats",
                                                  NULL};
  if (!strcmp(module, "_compat_pickle")) {
    return compat_pickle_names;
  }
  if (!strcmp(module, "_opcode_metadata")) {
    return opcode_metadata_names;
  }
  if (!strcmp(module, "_opcode")) {
    return opcode_core_names;
  }
  if (!strcmp(module, "stat")) {
    return stat_names;
  }
  if (!strcmp(module, "_stat")) {
    const char *const *names = stat_names;
    while (!strncmp(*names, "FILE_ATTRIBUTE_", 15) ||
           !strcmp(*names, "SF_RESTRICTED")) {
      names++;
    }
    return names;
  }
  if (!strcmp(module, "abc")) {
    return abc_names;
  }
  if (!strcmp(module, "_abc")) {
    return abc_core_names;
  }
  if (!strcmp(module, "string")) {
    static const char *const names[] = {"ascii_letters",
                                        "ascii_lowercase",
                                        "ascii_uppercase",
                                        "capwords",
                                        "digits",
                                        "hexdigits",
                                        "octdigits",
                                        "printable",
                                        "punctuation",
                                        "whitespace",
                                        "Formatter",
                                        "Template",
                                        NULL};
    return names;
  }
  if (!strcmp(module, "re")) {
    static const char *const names[] = {"match",
                                        "fullmatch",
                                        "search",
                                        "sub",
                                        "subn",
                                        "split",
                                        "findall",
                                        "finditer",
                                        "compile",
                                        "purge",
                                        "escape",
                                        "error",
                                        "Pattern",
                                        "Match",
                                        "A",
                                        "I",
                                        "L",
                                        "M",
                                        "S",
                                        "X",
                                        "U",
                                        "ASCII",
                                        "IGNORECASE",
                                        "LOCALE",
                                        "MULTILINE",
                                        "DOTALL",
                                        "VERBOSE",
                                        "UNICODE",
                                        "NOFLAG",
                                        "RegexFlag",
                                        "PatternError",
                                        NULL};
    return names;
  }
  if (!strcmp(module, "enum")) {
    return enum_names;
  }
  if (!strcmp(module, "pprint")) {
    return pprint_names;
  }
  if (!strcmp(module, "ipaddress")) {
    return ipaddress_names;
  }
  if (!strcmp(module, "configparser")) {
    return configparser_names;
  }
  if (!strcmp(module, "tomllib")) {
    return tomllib_names;
  }
  if (!strcmp(module, "ntpath")) {
    return ntpath_names;
  }
  if (!strcmp(module, "glob")) {
    return glob_names;
  }
  if (!strcmp(module, "filecmp")) {
    return filecmp_names;
  }
  if (!strcmp(module, "fileinput")) {
    return fileinput_names;
  }
  if (!strcmp(module, "linecache")) {
    return linecache_names;
  }
  if (!strcmp(module, "_py_abc")) {
    return py_abc_names;
  }
  if (!strcmp(module, "_statistics")) {
    return statistics_helper_names;
  }
  if (!strcmp(module, "collections") || !strcmp(module, "_collections")) {
    return collection_names;
  }
  if (!strcmp(module, "_collections_abc") || !strcmp(module, "collections.abc")) {
    return collection_protocols;
  }
  if (!strcmp(module, "time")) {
    return time_names;
  }
  if (!strcmp(module, "_strptime")) {
    return strptime_names;
  }
  if (!strcmp(module, "_typing")) {
    return core_typing_names;
  }
  if (!strcmp(module, "_zoneinfo")) {
    static const char *const zone_names[] = {"ZoneInfo", NULL};
    return zone_names;
  }
  if (!strcmp(module, "_warnings")) {
    static const char *const place_names[] = {
        "_caller",       "_source_line",     "warn",
        "warn_explicit", "_filters_mutated", "filters",
        "_onceregistry", "_defaultaction",   NULL};
    return place_names;
  }
  if (!strcmp(module, "importlib")) {
    static const char *const importlib_names[] = {"import_module", NULL};
    return importlib_names;
  }
  if (!strcmp(module, "typing")) {
    return typing_names;
  }
  if (!strcmp(module, "types")) {
    return types_names;
  }
  if (!strcmp(module, "dataclasses")) {
    return dataclasses_names;
  }
  if (!strcmp(module, "array")) {
    return array_names;
  }
  if (!strcmp(module, "cmath")) {
    return cmath_names;
  }
  if (!strcmp(module, "decimal") || !strcmp(module, "_decimal") ||
      !strcmp(module, "_pydecimal")) {
    return decimal_names;
  }
  if (!strcmp(module, "pickle")) {
    return pickle_published;
  }
  if (!strcmp(module, "_pickle")) {
    return pickle_names;
  }
  if (!strcmp(module, "pickletools")) {
    return pickletools_names;
  }
  if (!strcmp(module, "fractions")) {
    return fractions_names;
  }
  if (!strcmp(module, "numbers")) {
    return numbers_names;
  }
  if (!strcmp(module, "colorsys")) {
    return colorsys_names;
  }
  if (!strcmp(module, "fnmatch")) {
    return fnmatch_names;
  }
  if (!strcmp(module, "keyword")) {
    return keyword_names;
  }
  if (!strcmp(module, "textwrap")) {
    return textwrap_names;
  }
  if (!strcmp(module, "errno")) {
    return errno_names;
  }
  if (!strcmp(module, "token")) {
    return token_names;
  }
  if (!strcmp(module, "wave")) {
    return wave_names;
  }
  if (!strcmp(module, "hashlib")) {
    return hashlib_names;
  }
  if (!strcmp(module, "_sha3")) {
    return sha3_names;
  }
  if (!strcmp(module, "mimetypes")) {
    return mimetypes_names;
  }
  if (!strcmp(module, "_blake2")) {
    return blake2_names;
  }
  if (!strcmp(module, "sys")) {
    return sys_names;
  }
  if (!strcmp(module, "operator") || !strcmp(module, "_operator")) {
    return operator_names;
  }
  if (!strcmp(module, "secrets")) {
    return secrets_names;
  }
  if (!strcmp(module, "hmac")) {
    return hmac_names;
  }
  if (!strcmp(module, "_hashlib")) {
    return hashlib_low_names;
  }
  if (!strcmp(module, "_md5")) {
    return md5_low_names;
  }
  if (!strcmp(module, "_sha1")) {
    return sha1_low_names;
  }
  if (!strcmp(module, "_sha2")) {
    return sha2_low_names;
  }
  if (!strcmp(module, "uuid")) {
    return uuid_names;
  }
  if (!strcmp(module, "zipfile")) {
    return zipfile_names;
  }
  if (!strcmp(module, "zipapp")) {
    return zipapp_names;
  }
  if (!strcmp(module, "tarfile")) {
    return tarfile_names;
  }
  if (!strcmp(module, "shutil")) {
    return shutil_names;
  }
  if (!strcmp(module, "plistlib")) {
    return plist_names;
  }
  if (!strcmp(module, "wsgiref")) {
    return wsgi_names;
  }
  if (!strcmp(module, "wsgiref.util")) {
    return wsgi_util_names;
  }
  if (!strcmp(module, "wsgiref.headers")) {
    return wsgi_header_names;
  }
  if (!strcmp(module, "sched")) {
    return sched_names;
  }
  if (!strcmp(module, "locale")) {
    static const char *const locale_names[] = {"normalize", NULL};
    return locale_names;
  }
  if (!strcmp(module, "gettext")) {
    return gettext_names;
  }
  if (!strcmp(module, "xmlrpc")) {
    return rpc_names;
  }
  if (!strcmp(module, "xmlrpc.client")) {
    return rpc_client_names;
  }
  if (!strcmp(module, "dbm")) {
    return dbm_names;
  }
  if (!strcmp(module, "dbm.dumb")) {
    return dumb_names;
  }
  if (!strcmp(module, "shelve")) {
    return shelf_names;
  }
  if (!strcmp(module, "pyexpat") || !strcmp(module, "xml.parsers.expat")) {
    return !strcmp(module, "pyexpat") ? expat_names + 1 : expat_names;
  }
  if (!strcmp(module, "_elementtree")) {
    return accelerator_names;
  }
  if (!strcmp(module, "xml")) {
    return xml_names;
  }
  if (!strcmp(module, "xml.etree")) {
    return etree_names;
  }
  if (!strcmp(module, "xml.parsers")) {
    return parser_names;
  }
  if (!strcmp(module, "xml.etree.ElementTree")) {
    return tree_names;
  }
  if (!strcmp(module, "tokenize")) {
    return tokenize_names;
  }
  if (!strcmp(module, "_tokenize")) {
    return tokenizer_names;
  }
  if (!strcmp(module, "tabnanny")) {
    return tabnanny_names;
  }
  if (!strcmp(module, "nturl2path")) {
    return nturl2path_names;
  }
  if (!strcmp(module, "quopri")) {
    return quopri_names;
  }
  if (!strcmp(module, "reprlib")) {
    return reprlib_names;
  }
  if (!strcmp(module, "getopt")) {
    return getopt_names;
  }
  if (!strcmp(module, "graphlib")) {
    return graphlib_names;
  }
  if (!strcmp(module, "copy")) {
    return copy_names;
  }
  if (!strcmp(module, "copyreg")) {
    return copyreg_names;
  }
  return NULL;
}

static void async_functions(Python *p, Tree *body, int entry);
static void declarations(Python *p, Tree *body);
static const char *slot(Python *p, const char *name);
static void block(Python *p, Tree *body);
static Tree *parse_tree(Python *p);
static const char *stdlib_module(const char *module);
static const char *module_path(Python *p, const char *module);
static const char *local_module_suffix(Python *p, const char *module);
#include "program_modules.h"

/* A path as the folder of the program sees it. */
static const char *short_path(Python *p, const char *path) {
  size_t length = p->directory ? strlen(p->directory) : 0;
  return length && !strncmp(path, p->directory, length) ? path + length : path;
}

static void import_all_builtins(Python *p, int assign);

static void collect(Python *p, Tree *n) {
  if (!p->scope->parent && is(n, "AnnAssign")) {
    bind_name(p, "__annotations__", 0);
  }
  PyModule *star = star_module(p, n);
  if (star) {
    for (Binding *b = star_names(p, star); b; b = b->next) {
      bind_name(p, b->name, 0);
    }
    return;
  }
  if (is(n, "ImportFrom")) {
    if (!strcmp(text(n, "module"), "builtins") &&
        !strcmp(text(field(n, "names"), "name"), "*")) {
      import_all_builtins(p, 0);
      return;
    }
    const char *const *exports = library_exports(text(n, "module"));
    if (exports && !strcmp(text(field(n, "names"), "name"), "*")) {
      for (size_t i = 0; exports[i]; i++) {
        bind_name(p, exports[i], 0);
      }
      return;
    }
    const char *suffix = tk_module(text(n, "module"));
    if (suffix) {
      p->uses_tk = 1;
      if (!strcmp(text(field(n, "names"), "name"), "*")) {
        const char *const *names = tk_names(suffix);
        if (!names) {
          unsupported(p, n, "wildcard Tk import");
        }
        for (size_t i = 0; names[i]; ++i) {
          bind_name(p, names[i], 0);
        }
        return;
      }
    }
  }
  if (is(n, "Import")) {
    for (Tree *a = field(n, "names"); a; a = more(a)) {
      if (tk_module(text(a, "name"))) {
        p->uses_tk = 1;
      }
    }
  }
  if (function(n) || is(n, "ClassDef")) {
    bind_name(p, text(n, "name"), 0);
    return;
  }
  if (is(n, "Global") && !p->scope->parent) {
    return;
  }
  if (is(n, "Global") || is(n, "Nonlocal")) {
    for (Tree *v = field(n, "names"); v; v = more(v)) {
      bind_name(p, v->text, 1);
      lookup(p->scope, v->text)->global = is(n, "Global");
    }
    return;
  }
  if (is(n, "Name") && !is(field(n, "ctx"), "Load")) {
    bind_name(p, text(n, "id"), 0);
  }
  if (is(n, "MatchMapping") && field(n, "rest")) {
    bind_name(p, text(n, "rest"), 0);
  }
  if (is(n, "MatchAs") || is(n, "MatchStar") || is(n, "ExceptHandler")) {
    bind_name(p, text(n, "name"), 0);
  }
  if (is(n, "alias")) {
    const char *raw = field(n, "asname") ? text(n, "asname") : text(n, "name");
    const char *dot = field(n, "asname") ? NULL : strchr(raw, '.');
    bind_name(p, dot ? source_text(p->arena, raw, (size_t)(dot - raw)) : raw, 0);
  }
  for (Tree *item = n->child; item; item = item->next) {
    if (is(n, "comprehension") && !strcmp(item->field, "target")) {
      continue;
    }
    collect(p, item);
  }
}

/* operator and sys are made of single members. */
static int by_member(const char *module) {
  return listed(" operator _operator sys collections _collections typing types ",
                module);
}

static const char *stdlib_module(const char *module);

/* Whether something in the program could read the annotations of a function. A module
 * of the program itself isn't looked into. */
static int reads_annotations(Python *p, Tree *n) {
  static const char readers[] =
      " __annotations__ get_type_hints get_annotations signature getfullargspec "
      "singledispatch singledispatchmethod exec eval globals vars ";
  if (is(n, "Import") || is(n, "ImportFrom")) {
    for (Tree *a = field(n, "names"); a; a = more(a)) {
      const char *module = is(n, "Import") ? text(a, "name") : text(n, "module");
      if (!strcmp(module, "inspect") ||
          (!library_name(module) && !program_import(p, n, module))) {
        return 1;
      }
    }
  }
  const char *name = is(n, "Name")        ? text(n, "id")
                     : is(n, "Attribute") ? text(n, "attr")
                     : is(n, "alias")     ? text(n, "name")
                                          : "";
  if (*name && listed(readers, name)) {
    return 1;
  }
  if (is(n, "Constant") && is(field(n, "value"), "str") &&
      !strcmp(field(n, "value")->text, "\"__annotations__\"")) {
    return 1;
  }
  for (Tree *child = n->child; child; child = child->next) {
    if (reads_annotations(p, child)) {
      return 1;
    }
  }
  return 0;
}

/* An annotation that calls something has an effect of its own. */
static int calls(Tree *n) {
  for (; n; n = n->next) {
    if (is(n, "Call") || is(n, "NamedExpr") || is(n, "Await") || calls(n->child)) {
      return 1;
    }
  }
  return 0;
}

static int annotation_field(Tree *n, Tree *child) {
  return (is(n, "arg") && !strcmp(child->field, "annotation")) ||
         (function(n) && !strcmp(child->field, "returns"));
}

/* The names that code reads, without the annotations that are left out. */
static void collect_read(Python *p, Tree *n) {
  if (is(n, "Name")) {
    emit(p->read, "%s ", text(n, "id"));
  }
  for (Tree *child = n->child; child; child = child->next) {
    if (annotation_field(n, child)) {
      p->drops_annotations &= !calls(child);
    } else {
      collect_read(p, child);
    }
  }
}

/* A type that only annotations name. */
static int only_annotates(Python *p, Tree *n, const char *module, const char *name) {
  return p->drops_annotations && !p->scope->parent && is(n, "ImportFrom") &&
         strcmp(name, "*") &&
         listed(" typing _typing collections.abc _collections_abc ", module) &&
         !listed(p->read->buffer, name);
}

/* The methods behind the operators and functions of the built-in types. */
#define OPERATOR_METHODS                                                               \
  " __len__ __iter__ __next__ __reversed__ __contains__ __getitem__ __setitem__ "      \
  "__delitem__ "                                                                       \
  "__hash__ __str__ __repr__ __format__ __bool__ __int__ __index__ __trunc__ "         \
  "__float__ __abs__ __neg__ __pos__ __invert__ __round__ __divmod__ __rdivmod__ "     \
  "__eq__ __ne__ __lt__ __le__ __gt__ __ge__ __add__ __sub__ __mul__ __truediv__ "     \
  "__floordiv__ __mod__ __pow__ __lshift__ __rshift__ __and__ __or__ __xor__ "         \
  "__radd__ __rsub__ __rmul__ __rtruediv__ __rfloordiv__ __rmod__ __rpow__ "           \
  "__rlshift__ __rrshift__ __rand__ __ror__ __rxor__ __iadd__ __imul__ __iand__ "      \
  "__ior__ __ixor__ __isub__ "

/* Some standard modules expose their imports as ordinary Python attributes.
 * Collect the owners before linking so either import order shares one namespace. */
enum {
  IMPORT_ENCODINGS = 1,
  IMPORT_IPADDRESS = 2,
  IMPORT_UUID = 4,
  IMPORT_XML = 8,
  IMPORT_XMLRPC = 16,
  IMPORT_SHUTIL = 32,
  IMPORT_TARFILE = 64,
  IMPORT_SYS_OWNERS = IMPORT_ENCODINGS | IMPORT_UUID | IMPORT_XML | IMPORT_XMLRPC
};

static void collect_members(Python *p, Tree *n) {
  if (is(n, "Attribute")) {
    emit(p->members, "%s ", text(n, "attr"));
  } else if (is(n, "Import") || is(n, "ImportFrom")) {
    for (Tree *a = field(n, "names"); a; a = more(a)) {
      const char *name = text(a, "name");
      if (only_annotates(p, n, text(n, "module"),
                         field(a, "asname") ? text(a, "asname") : name)) {
        continue;
      }
      if (is(n, "ImportFrom")) {
        p->imports_sys |= !strcmp(name, "*") && !strcmp(text(n, "module"), "sys");
        emit(p->members, "%s ", name);
        p->all_members |= !strcmp(name, "*") && by_member(text(n, "module"));
      } else if (by_member(name)) {
        p->imports_sys |= !strcmp(name, "sys");
        Binding *b = source_alloc(p->arena, sizeof *b);
        b->name = field(a, "asname") ? text(a, "asname") : name;
        b->next = p->member_modules;
        p->member_modules = b;
      }
    }
  } else if (is(n, "Name")) {
    for (Binding *b = p->member_modules; b; b = b->next) {
      p->all_members |= !strcmp(b->name, text(n, "id"));
    }
  }
}

/* A function that converts its first argument in a way that others can choose. */
static int conversion(Tree *n) {
  return is(n, "Name") &&
         listed(" int str bytes bytearray max min type iter ", text(n, "id"));
}

/* Whether such a function gets more than one argument at N, or goes to where that can
 * happen. What takes a type or calls it with one value doesn't count. */
static int converts(Tree *n) {
  Tree *value = field(n, "value");
  if ((is(n, "Assign") || is(n, "Return")) && value) {
    return conversion(value);
  }
  if (!is(n, "Call")) {
    return 0;
  }
  Tree *fn = field(n, "func"), *arg = field(n, "args");
  const char *name = is(fn, "Name") ? text(fn, "id") : "";
  if (*name && conversion(fn) && !listed(" max min type iter ", name)) {
    return arg && (more(arg) || is(arg, "Starred")) ? 1 : field(n, "keywords") != NULL;
  }
  if (*name && listed(" isinstance issubclass map defaultdict print ", name)) {
    return 0;
  }
  for (; arg; arg = more(arg)) {
    if (conversion(arg)) {
      return 1;
    }
  }
  return 0;
}

static void collect_globals(Python *p, Tree *n) {
  collect_members(p, n);
  p->has_coroutines |= is(n, "AsyncFunctionDef");
  if (is(n, "Constant") && is(field(n, "value"), "str")) {
    const char *quoted = field(n, "value")->text;
    size_t length = strlen(quoted);
    char name[32];
    if (length > 2 && length < sizeof name) {
      snprintf(name, sizeof name, "%.*s", (int)length - 2, quoted + 1);
      p->names_text |= listed(" " PY_UNICODE_METHODS, name);
      p->names_format |= listed(" format format_map ", name);
      p->names_factory |= listed(PY_FACTORY_METHODS, name);
      p->names_number |= listed(PY_INT_METHODS, name) || listed(PY_FLOAT_METHODS, name);
    }
  }
  if ((is(n, "Attribute") && !strcmp(text(n, "attr"), "__type_params__")) ||
      (is(n, "Constant") && is(field(n, "value"), "str") &&
       !strcmp(field(n, "value")->text, "\"__type_params__\""))) {
    p->uses_type_params = 1;
  }
  if (is(n, "Attribute") && !strcmp(text(n, "attr"), "__annotations__")) {
    p->uses_annotations = 1;
  }
  if (function(n) && !strcmp(text(n, "name"), "__prepare__")) {
    p->prepares_classes = 1;
  }
  if (is(n, "Attribute") &&
      listed(" __name__ __qualname__ __module__ __get__ __set__ __delete__ ",
             text(n, "attr"))) {
    p->uses_names = 1;
  }
  const char *read = is(n, "Attribute") ? text(n, "attr") : "";
  char quoted_name[32] = "";
  if (is(n, "Constant") && is(field(n, "value"), "str") &&
      strlen(field(n, "value")->text) < sizeof quoted_name) {
    const char *value = field(n, "value")->text;
    snprintf(quoted_name, sizeof quoted_name, "%.*s", (int)strlen(value) - 2,
             value + 1);
    read = quoted_name;
  }
  if (read == quoted_name && (!strcmp(read, "environ") || !strcmp(read, "environb"))) {
    emit(p->members, "%s ", read);
  }
  if (*read && !strchr(read, ' ')) {
    p->uses_cells |= !strcmp(read, "__closure__");
    p->checks_recursion |= !strcmp(read, "setrecursionlimit");
    p->coroutine_methods |= listed(" send throw close ", read);
    p->coroutine_info |= listed(
        " CoroutineType cr_code cr_origin cr_frame cr_running cr_suspended cr_await ",
        read);
    if (!strcmp(read, "gi_frame")) {
      p->names_traces = p->uses_code = p->generator_state = p->generator_frames = 1;
    }
    p->generator_state |= listed(" gi_running gi_suspended gi_yieldfrom ", read);
    p->uses_code |= listed(" __code__ gi_code ", read) || !strncmp(read, "co_", 3);
    p->names_traces |= listed(" __traceback__ with_traceback tb_next tb_lineno "
                              "tb_frame exc_info _getframe ",
                              read);
    p->uses_percent |= !strcmp(read, "__mod__") || !strcmp(read, "__rmod__");
    p->names_operators |=
        listed(OPERATOR_METHODS, read) &&
        !(is(field(n, "value"), "Call") &&
          is(field(field(n, "value"), "func"), "Name") &&
          !strcmp(text(field(field(n, "value"), "func"), "id"), "super"));
    p->names_special |= listed(
        " __name__ __qualname__ __class__ __dict__ __doc__ __mro__ mro __bases__ "
        "__cause__ __context__ __suppress_context__ "
        "__module__ __traceback__ args add_note with_traceback "
        "__type_params__ __annotations__ ",
        read);
    p->names_member |= listed(" __repr__ __str__ __eq__ __ne__ __hash__ __setattr__ "
                              "__delattr__ __getattribute__ __format__ __init__ "
                              "__subclasshook__ __init_subclass__ ",
                              read) &&
                       strcmp(read, "__init__");
  }
  if (is(n, "Name") && !strcmp(text(n, "id"), "vars")) {
    p->names_special = 1;
  }
  if (is(n, "alias")) {
    read = text(n, "name");
  }
  if ((is(n, "alias") && listed(" string re ", read)) ||
      (is(n, "ImportFrom") && listed(" string re ", text(n, "module")))) {
    p->names_enums |= 5;
  }
  if (!strcmp(read, "global_enum") ||
      (is(n, "ImportFrom") && !strcmp(text(n, "module"), "enum") &&
       !strcmp(text(field(n, "names"), "name"), "*"))) {
    p->uses_namespace = 1;
    p->finds_modules = 1;
  }
  p->names_enums |=
      !strcmp(read, "IntEnum") ? 1
      : (!strcmp(read, "StrEnum") || !strcmp(read, "FlagBoundary") ||
         !strcmp(read, "EnumCheck") || !strcmp(read, "STRICT") ||
         !strcmp(read, "CONFORM") || !strcmp(read, "EJECT") || !strcmp(read, "KEEP") ||
         !strcmp(read, "UNIQUE") || !strcmp(read, "CONTINUOUS") ||
         !strcmp(read, "NAMED_FLAGS") || !strcmp(read, "verify"))
          ? 2
      : !strcmp(read, "Flag")                ? 4
      : !strcmp(read, "IntFlag")             ? 5
      : is(n, "alias") && !strcmp(read, "*") ? 7
                                             : 0;
  if (function(n) && !strcmp(text(n, "name"), "__getattribute__")) {
    p->names_getattribute = 1;
  }
  if (is(n, "Constant") && is(field(n, "value"), "str") &&
      (!strcmp(field(n, "value")->text, "\"__name__\"") ||
       !strcmp(field(n, "value")->text, "\"__qualname__\"") ||
       !strcmp(field(n, "value")->text, "\"__module__\""))) {
    p->uses_names = 1;
  }
  if (is(n, "Import") || is(n, "ImportFrom")) {
    p->redirects = 1;
  }
  if (is(n, "Name")) {
    static const char *const dynamic[] = {"exec",       "eval",         "compile",
                                          "__import__", "__builtins__", "globals",
                                          "vars",       "locals",       NULL};
    for (size_t i = 0; dynamic[i]; i++) {
      if (!strcmp(text(n, "id"), dynamic[i])) {
        p->redirects = 1;
      }
    }
    if (!strcmp(text(n, "id"), "get_type_hints")) {
      p->uses_namespace = 1;
    }
  }
  p->converts |= converts(n);
  if (is(n, "Import") || is(n, "ImportFrom")) {
    for (Tree *a = field(n, "names"); a; a = more(a)) {
      const char *module = is(n, "Import") ? text(a, "name") : text(n, "module");
      if (!strcmp(module, "encodings")) {
        p->public_imports |= IMPORT_ENCODINGS;
      } else if (!strcmp(module, "ipaddress")) {
        p->public_imports |= IMPORT_IPADDRESS;
        p->uses_names = 1; /* functools.wraps and update_wrapper */
      } else if (!strcmp(module, "shutil")) {
        p->public_imports |= IMPORT_SHUTIL;
      } else if (!strcmp(module, "tarfile")) {
        p->public_imports |= IMPORT_TARFILE;
      } else if (!strcmp(module, "uuid")) {
        p->public_imports |= IMPORT_UUID;
      } else if (*module && listed(" xml xml.parsers xml.parsers.expat ", module)) {
        p->public_imports |= IMPORT_XML;
      } else if (*module && listed(" xmlrpc xmlrpc.client ", module)) {
        p->public_imports |= IMPORT_XMLRPC;
      }
      if (!strcmp(module, "gettext")) {
        p->uses_gettext = 1;
      }
      if (!strcmp(module, "builtins")) {
        p->uses_builtins = 1;
      }
      /* wraps and update_wrapper copy names. */
      if (!strcmp(module, "functools")) {
        p->uses_names = 1;
      }
    }
  }
  if (is(n, "Call") && is(field(n, "func"), "Name") && !field(n, "args") &&
      !field(n, "keywords")) {
    const char *id = text(field(n, "func"), "id");
    if (!strcmp(id, "globals") || !strcmp(id, "locals") || !strcmp(id, "vars") ||
        !strcmp(id, "dir") || !strcmp(id, "get_type_hints")) {
      p->uses_namespace = 1;
    }
  }
  if (is(n, "Global")) {
    for (Tree *name = field(n, "names"); name; name = more(name)) {
      bind_name(p, name->text, 0);
    }
  }
  for (Tree *child = n->child; child; child = child->next) {
    /* `module.member` names the member, not the module as a value. */
    if (is(n, "Attribute") && is(child, "Name") && !strcmp(child->field, "value")) {
      continue;
    }
    collect_globals(p, child);
  }
}

#include "name_flow.h"

static void declarations(Python *p, Tree *body) {
  for (Tree *n = body; n; n = more(n)) {
    if (!p->scope->parent) {
      collect_globals(p, n);
    }
    collect(p, n);
  }
  for (Binding *b = p->scope->bindings; b; b = b->next) {
    if (!b->outer) {
      emit(p, "let %s%s;\n", variables(p->scope), b->name);
    }
  }
  if (!p->plain_view) {
    name_flow(p, body);
  }
}

static void expr(Python *, Tree *);
static void block(Python *, Tree *);
static void plain_tested(Python *p, Tree *parent, Tree *n);
static void plain_loop_statement(Python *p, Tree *n);
static int plain_marked(const Python *p, const Tree *n);
static int plain_expression(Python *p, Tree *n);
static void define(Python *, Tree *, int);
static void class_def(Python *, Tree *, const char *);

/* The variable of NAME where a statement stores it: a member in the body of a class. */
static const char *slot(Python *p, const char *name) {
  const char *members = p->scope->class_name;
  Binding *b = members ? lookup(p->scope, name) : NULL;
  int member = b && !b->outer;
  const char *before = member ? members : variables(name_owner(p, name));
  size_t size = strlen(name) + strlen(before) + 1;
  char *result = source_alloc(p->arena, size);
  snprintf(result, size, "%s%s", before, name);
  return result;
}

static int name_bound(Python *p, const char *id) {
  return name_scope(p, id) != NULL;
}

static const char *const exceptions[] = {"ArithmeticError",
                                         "AssertionError",
                                         "AttributeError",
                                         "BaseException",
                                         "BaseExceptionGroup",
                                         "BlockingIOError",
                                         "BrokenPipeError",
                                         "BufferError",
                                         "BytesWarning",
                                         "ChildProcessError",
                                         "ConnectionAbortedError",
                                         "ConnectionError",
                                         "ConnectionRefusedError",
                                         "ConnectionResetError",
                                         "DeprecationWarning",
                                         "EOFError",
                                         "EncodingWarning",
                                         "EnvironmentError",
                                         "Exception",
                                         "ExceptionGroup",
                                         "FileExistsError",
                                         "FileNotFoundError",
                                         "FloatingPointError",
                                         "FutureWarning",
                                         "GeneratorExit",
                                         "IOError",
                                         "ImportError",
                                         "ImportWarning",
                                         "IndentationError",
                                         "IndexError",
                                         "InterruptedError",
                                         "IsADirectoryError",
                                         "KeyError",
                                         "KeyboardInterrupt",
                                         "LookupError",
                                         "MemoryError",
                                         "ModuleNotFoundError",
                                         "NameError",
                                         "NotADirectoryError",
                                         "NotImplementedError",
                                         "OSError",
                                         "OverflowError",
                                         "PendingDeprecationWarning",
                                         "PermissionError",
                                         "ProcessLookupError",
                                         "PythonFinalizationError",
                                         "RecursionError",
                                         "ReferenceError",
                                         "ResourceWarning",
                                         "RuntimeError",
                                         "RuntimeWarning",
                                         "StopAsyncIteration",
                                         "StopIteration",
                                         "SyntaxError",
                                         "SyntaxWarning",
                                         "SystemError",
                                         "SystemExit",
                                         "TabError",
                                         "TimeoutError",
                                         "TypeError",
                                         "UnboundLocalError",
                                         "UnicodeDecodeError",
                                         "UnicodeEncodeError",
                                         "UnicodeError",
                                         "UnicodeTranslateError",
                                         "UnicodeWarning",
                                         "UserWarning",
                                         "ValueError",
                                         "Warning",
                                         "ZeroDivisionError"};

/* Use the same public names for declaration and for the snapshot made by
 * from builtins import *. Dunder names stay private. */
static void import_all_builtins(Python *p, int assign) {
  static const char *const other[] = {"None",      "True",   "False", "object",
                                      "type",      "quit",   "exit",  "credits",
                                      "copyright", "license"};

  static const struct {
    const char *const *keys;
    size_t count;
  } groups[] = {
      {builtins, sizeof builtins / sizeof *builtins},
      {extra_builtins, sizeof extra_builtins / sizeof *extra_builtins},
      {exceptions, sizeof exceptions / sizeof *exceptions},
      {other, sizeof other / sizeof *other},
  };

  for (size_t i = 0; i < sizeof groups / sizeof *groups; i++) {
    for (size_t j = 0; j < groups[i].count; j++) {
      const char *key = groups[i].keys[j];
      if (*key == '_' ||
          (groups[i].keys == extra_builtins && !strcmp(key, "AttributeError"))) {
        continue;
      }
      if (assign) {
        emit(p, "%s=$builtins.%s;", slot(p, key), key);
      } else {
        bind_name(p, key, 0);
      }
    }
  }
}

/* Bind the actual intrinsic values. A user binding named len, for example,
 * must not affect an explicit import of builtins.len. */
static void builtins_module(Python *p) {
  emit(p, "const $builtins = Object.assign($builtinScope,{__name__: 'builtins', None: "
          "null, True: true, False: false, "
          "__debug__: true, object: $baseObject, type: $pythonType,");
  for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++) {
    const char *key = builtins[i];
    emit(p, "%s:$%s,", key, !strcmp(key, "iter") ? "iterator" : key);
  }
  for (size_t i = 0; i < sizeof extra_builtins / sizeof *extra_builtins; i++) {
    const char *key = extra_builtins[i];
    if (strcmp(key, "AttributeError")) {
      emit(p, "%s:$py_%s,", key, key);
    }
  }
  for (size_t i = 0; i < sizeof exceptions / sizeof *exceptions; i++) {
    emit(p, "%s:$errors.types.%s,", exceptions[i], exceptions[i]);
  }
  emit(p, "});\n");
}

/* The name of a builtin function that ATTR asks N for, or NULL. */
static const char *builtin_name(Python *p, Tree *n, const char *attr) {
  if (!is(n, "Name") || !listed(" __name__ __qualname__ ", attr) ||
      name_bound(p, text(n, "id"))) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++) {
    if (!strcmp(text(n, "id"), builtins[i])) {
      return builtins[i];
    }
  }
  for (size_t i = 0; i < sizeof extra_builtins / sizeof *extra_builtins; i++) {
    if (!strcmp(text(n, "id"), extra_builtins[i])) {
      return extra_builtins[i];
    }
  }
  return NULL;
}

/* Builtin functions have no name of their own. A program that asks for names gets them
 * where it uses such a function as a value. */
static int plain_builtin(Python *p, const char *id) {
  return !name_bound(p, id) &&
         listed(
             " print len sum min max abs round sorted any all repr next iter chr ord "
             "pow divmod isinstance issubclass aiter anext id hash input open bin oct "
             "hex ascii hasattr getattr setattr delattr callable format ",
             id);
}

/* Whether NAME means something outside the class body that binds it too. */
static int known_name(Python *p, const char *id) {
  if (name_bound(p, id) || (p->site_builtins & site_builtin(id)) ||
      listed(" object type iter __name__ __file__ __debug__ ", id)) {
    return 1;
  }
  for (size_t i = 0; i < sizeof exceptions / sizeof *exceptions; i++) {
    if (!strcmp(id, exceptions[i])) {
      return 1;
    }
  }
  for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++) {
    if (!strcmp(id, builtins[i])) {
      return 1;
    }
  }
  for (size_t i = 0; i < sizeof extra_builtins / sizeof *extra_builtins; i++) {
    if (!strcmp(id, extra_builtins[i])) {
      return 1;
    }
  }
  return 0;
}

static void name_ref(Python *p, Tree *n);

/* A read of ID that raises NameError without a value. A module's name without a value
 * lets the built-in one through. */
static void checked_name(Python *p, Tree *n, ScopePy *scope) {
  const char *id = text(n, "id");
  ScopePy *own = p->scope, none = {0};
  ScopePy *module = scope;
  while (module->parent) {
    module = module->parent;
  }
  Binding *b = lookup(scope, id);
  int global = scope == module || b->global;
  ScopePy *owner = name_owner(p, id);
  const char *own_name = slot(p, id);
  emit(p, "(%s!==undefined?%s:", own_name, own_name);
  p->scope = &none;
  if (global && known_name(p, id)) {
    name_ref(p, n);
  } else {
    emit(p, "$unbound('%s',%d)", id, global ? 0 : owner == own ? 1 : 2);
  }
  p->scope = own;
  emit(p, ")");
}

/* Whether the read N of a name of SCOPE needs a check. */
static int unset_read(Python *p, Tree *n, ScopePy *scope) {
  Binding *b = lookup(scope, text(n, "id"));
  if (p->uses_cells) {
    ScopePy *owner = name_owner(p, text(n, "id"));
    Binding *stored = owner ? lookup(owner, text(n, "id")) : NULL;
    if (stored && stored->cell) {
      return 1;
    }
  }
  if (scope == p->scope && !b->global) {
    return n->unset;
  }
  if (b->global) {
    while (scope->parent) {
      scope = scope->parent;
    }
    b = lookup(scope, text(n, "id"));
  }
  return !b || b->unset;
}

static void name_ref(Python *p, Tree *n) {
  const char *id = text(n, "id");
  Binding *member = p->scope->class_name ? lookup(p->scope, id) : NULL;
  if (member && !member->outer) {
    ScopePy *scope = p->scope;
    const char *name = slot(p, id);
    p->scope = scope->parent;
    int known = known_name(p, id);
    emit(p, known ? "(%s!==undefined?%s:" : "%s", name, name);
    if (known) {
      name_ref(p, n);
      emit(p, ")");
    }
    p->scope = scope;
    return;
  }
  if (p->class_id && !strcmp(id, "__class__")) {
    emit(p, "$cls%zu", p->class_id - 1);
    return;
  }
  ScopePy *scope = name_scope(p, id);
  if (scope) {
    if (p->lazy_type) {
      emit(p, "$lib__typing.$resolve('%s',%s)", id, slot(p, id));
    } else if (!p->plain_view && unset_read(p, n, scope)) {
      checked_name(p, n, scope);
    } else {
      emit(p, "%s", slot(p, id));
    }
    return;
  }
  if (!strcmp(id, "object") || !strcmp(id, "type")) {
    emit(p, "%s", !strcmp(id, "type") ? "$pythonType" : "$baseObject");
    return;
  }
  if (!strcmp(id, "iter")) {
    emit(p, "$iterator");
    return;
  }
  if (!strcmp(id, "__debug__")) {
    /* The Python frontend keeps assertions enabled. */
    emit(p, "true");
    return;
  }
  if (!strcmp(id, "__name__")) {
    emit(p, p->module->name && *p->module->name ? "'%s'" : "$moduleName",
         p->module->name);
    return;
  }
  if (!strcmp(id, "__file__")) {
    emit(p, "'%s'", short_path(p, p->source->path));
    return;
  }
  for (size_t i = 0; i < sizeof exceptions / sizeof *exceptions; i++) {
    if (!strcmp(id, exceptions[i])) {
      emit(p, "$errors.types.%s", id);
      return;
    }
  }
  for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++) {
    if (!strcmp(id, builtins[i])) {
      emit(p, "$%s", id);
      return;
    }
  }
  for (size_t i = 0; i < sizeof extra_builtins / sizeof *extra_builtins; i++) {
    if (!strcmp(id, extra_builtins[i])) {
      emit(p, "$py_%s", id);
      return;
    }
  }
  if (p->lazy_type) {
    emit(p, "$lib__typing.$resolve('%s',undefined)", id);
    return;
  }
  /* Site objects and gettext.install share the live builtins namespace. */
  if ((p->site_builtins & site_builtin(id)) ||
      (p->uses_gettext && listed(" _ gettext ngettext pgettext npgettext ", id))) {
    if (p->uses_namespace) {
      emit(p, "($module%u.%s!==undefined?$module%u.%s:", p->module->id, id,
           p->module->id, id);
    }
    emit(p, "$globalName($builtinScope,'%s')", id);
    if (p->uses_namespace) {
      emit(p, ")");
    }
    return;
  }
  if (p->uses_namespace) {
    emit(p, "$globalName($module%u,'%s')", p->module->id, id);
    return;
  }
  /* A program can try whether a name exists. */
  if (p->trying) {
    emit(p, "$unbound('%s',0)", id);
    return;
  }
  source_error(p->source, n->offset, "Python: unknown name '%s'", id);
}

static void list(Python *p, Tree *n) {
  for (; n; n = more(n)) {
    expr(p, n);
    if (more(n)) {
      emit(p, ",");
    }
  }
}

static void target(Python *p, Tree *n) {
  if (is(n, "Name")) {
    emit(p, "%s", slot(p, text(n, "id")));
  } else if (is(n, "Attribute")) {
    expr(p, field(n, "value"));
    emit(p, ".%s", text(n, "attr"));
  } else if (is(n, "Tuple") || is(n, "List")) {
    emit(p, "[");
    for (Tree *v = field(n, "elts"); v; v = more(v)) {
      target(p, v);
      if (more(v)) {
        emit(p, ",");
      }
    }
    emit(p, "]");
  } else if (is(n, "Starred")) {
    emit(p, "...");
    target(p, field(n, "value"));
  } else {
    unsupported(p, n, "assignment target");
  }
}

static const char *operator_name(Python *p, Tree *op) {
  static const struct {
    const char *name, *symbol;
  } operators[] = {
      {"Add", "+"},        {"Sub", "-"},       {"Mult", "*"},       {"MatMult", "@"},
      {"Div", "/"},        {"FloorDiv", "//"}, {"Mod", "%"},        {"Pow", "**"},
      {"BitOr", "|"},      {"BitXor", "^"},    {"BitAnd", "&"},     {"LShift", "<<"},
      {"RShift", ">>"},    {"Eq", "=="},       {"NotEq", "!="},     {"Lt", "<"},
      {"LtE", "<="},       {"Gt", ">"},        {"GtE", ">="},       {"Is", "is"},
      {"IsNot", "is not"}, {"In", "in"},       {"NotIn", "not in"}, {"UAdd", "+"},
      {"USub", "-"},       {"Invert", "~"}};

  for (size_t i = 0; i < sizeof operators / sizeof *operators; i++) {
    if (is(op, operators[i].name)) {
      return operators[i].symbol;
    }
  }
  unsupported(p, op, "operator");
}

/* Common operators have a helper of their own, so no operator name is compared
   while the program runs. Emits the call up to its first operand. */
static void operator_call(Python *p, const char *symbol, const char *general) {
  static const struct {
    const char *symbol, *helper, *inplace;
  } helpers[] = {
      {"+", "$opAdd", "$inAdd"}, {"*", "$opMul", "$inMul"}, {"-", "$opSub", "$inSub"},
      {"%", "$opMod", NULL},     {"//", "$opFloor", NULL},  {"&", "$opAnd", "$inAnd"},
      {"^", "$opXor", "$inXor"}, {">>", "$opShr", NULL},    {"<", "$opLt", NULL},
      {">", "$opGt", NULL},      {"<=", "$opLe", NULL},     {">=", "$opGe", NULL},
      {"==", "$opEq", NULL},     {"!=", "$opNe", NULL}};

  int inplace = !strcmp(general, "$inplace");
  for (size_t i = 0; i < sizeof helpers / sizeof *helpers; i++) {
    const char *helper = inplace ? helpers[i].inplace : helpers[i].helper;
    if (helper && !strcmp(symbol, helpers[i].symbol)) {
      emit(p, "%s(", helper);
      return;
    }
  }
  emit(p, "%s('%s',", general, symbol);
}

int python_operator_guard(const char *name, size_t length, int compare) {
  if (!compare) {
    static const char *const bits[] = {"&", "|", "^", "<<", ">>"};
    for (unsigned i = 0; i < sizeof bits / sizeof *bits; ++i) {
      if (length == strlen(bits[i]) && !memcmp(name, bits[i], length)) {
        return ZX_GUARD_BIT_AND + i;
      }
    }
  }
  static const char *const operators[] = {"+",  "-",  "*", "/",  "//", "%",
                                          "==", "!=", "<", "<=", ">",  ">="};
  for (int i = compare ? ZX_GUARD_EQ : 0; i < (compare ? ZX_GUARD_TRUTH : ZX_GUARD_EQ);
       i++) {
    if (length == strlen(operators[i]) && !memcmp(name, operators[i], length)) {
      return i;
    }
  }
  return -1;
}

static int fold_integer_op(Python *p, Tree *operation, double x, double y,
                           double *out) {
  const char *name = operator_name(p, operation);
  int op = python_operator_guard(name, strlen(name), 0);
  if (op < 0 || op == ZX_GUARD_DIV || op == ZX_GUARD_FLOOR_DIV ||
      op == ZX_GUARD_FLOOR_MOD) {
    return 0;
  }
  return zx_guard_number(op, x, y, out);
}

/* Decide literal integer subtrees before selecting the dynamic operator
   library. User-defined operators, floats, large integers and errors keep
   the original dispatch. Limit work on deep, partially constant trees. */
static int constant_integer(Python *p, Tree *n, unsigned depth, double *out) {
  if (!depth) {
    return 0;
  }
  if (is(n, "Constant")) {
    Tree *value = field(n, "value");
    if (!is(value, "int")) {
      return 0;
    }
    unsigned long long x = strtoull(value->text, NULL, 10);
    if (x > 9007199254740991ULL) {
      return 0;
    }
    *out = (double)x;
    return 1;
  }
  if (is(n, "UnaryOp")) {
    Tree *op = field(n, "op");
    if ((!is(op, "USub") && !is(op, "UAdd")) ||
        !constant_integer(p, field(n, "operand"), depth - 1, out)) {
      return 0;
    }
    if (is(op, "USub")) {
      *out = -*out;
    }
    return 1;
  }
  double x, y;
  if (!is(n, "BinOp") || !constant_integer(p, field(n, "left"), depth - 1, &x) ||
      !constant_integer(p, field(n, "right"), depth - 1, &y)) {
    return 0;
  }
  return fold_integer_op(p, field(n, "op"), x, y, out);
}

/* An await in a manually resumable coroutine yields its operand. Synthetic
 * expression scopes must delegate those yields to the same caller. */
static int resumable(Python *p) {
  return p->in_coroutine && p->coroutine_methods;
}

static const char *wait_operator(Python *p) {
  return resumable(p) ? "yield " : "await ";
}

static void comparison(Python *p, Tree *n) {
  Tree *op = field(n, "ops"), *rhs = field(n, "comparators");
  int chain = more(op) != NULL, waits = chain && suspends(p, n);
  if (chain) {
    emit(p, waits && resumable(p) ? "(yield* (function*(){let $r,$left="
            : waits               ? "(await (async()=>{let $r,$left="
                                  : "(()=>{let $r,$left=");
  } else {
    operator_call(p, operator_name(p, op), "$compare");
  }
  expr(p, field(n, "left"));
  for (; op; op = more(op), rhs = more(rhs)) {
    if (chain) {
      emit(p, ";$r=");
      operator_call(p, operator_name(p, op), "$compare");
      emit(p, "$left,$left=");
    } else {
      emit(p, ",");
    }
    expr(p, rhs);
    emit(p, !chain ? ")" : more(op) ? ");if(!$bool($r))return $r" : ");");
  }
  if (chain) {
    emit(p, waits ? "return $r;})())" : "return $r;})()");
  }
}

static void keyword_arguments(Python *p, Tree *kw, int comma) {
  if (!kw) {
    return;
  }
  if (comma) {
    emit(p, ",");
  }
  int spread = 0;
  for (Tree *k = kw; k; k = more(k)) {
    spread |= field(k, "arg") == NULL;
  }
  if (!spread) {
    emit(p, "{$keywords:{");
    for (; kw; kw = more(kw)) {
      emit(p, "%s:", text(kw, "arg"));
      expr(p, field(kw, "value"));
      emit(p, ",");
    }
    emit(p, "}}");
    return;
  }
  /* Merge each ** mapping before evaluating the next expression. Adjacent
   * named arguments form one group, as in CPython's DICT_MERGE. */
  emit(p, "...$spreadKeywords(");
  int named = 0;
  for (Tree *k = kw; k; k = more(k)) {
    int explicit_key = field(k, "arg") != NULL;
    if (!explicit_key || !named) {
      emit(p, "$mergeKeywords(");
    }
    named = explicit_key;
  }
  emit(p, "new Map()");
  while (kw) {
    if (field(kw, "arg")) {
      emit(p, ",new Map([");
      do {
        emit(p, "['%s',", text(kw, "arg"));
        expr(p, field(kw, "value"));
        emit(p, "],");
        kw = more(kw);
      } while (kw && field(kw, "arg"));
      emit(p, "])");
    } else {
      emit(p, ",");
      expr(p, field(kw, "value"));
      kw = more(kw);
    }
    emit(p, ")");
  }
  emit(p, ")");
}

static void arguments(Python *p, Tree *n, int prefix) {
  Tree *args = field(n, "args");
  if (prefix && args) {
    emit(p, ",");
  }
  list(p, args);
  keyword_arguments(p, field(n, "keywords"), prefix || args);
}

/* A sole generator argument to a known synchronous builtin cannot escape.
   Keep the producer and its consumer in one scope and preserve early exits. */
typedef struct {
  const char *name, *initial, *before, *after, *finish;
} PyConsumer;

static const PyConsumer consumers[] = {
    {"sum", "0", "$out=$binary('+',$out,", ");", ""},
    {"any", "false", "if($bool(", "))return true;", ""},
    {"all", "true", "if(!$bool(", "))return false;", ""},
    {"list", "[]", "$method($out,'append',", ");", ""},
    {"tuple", "[]", "$method($out,'append',", ");", "$out.$tuple=true;"},
    {"set", "$set()", "$out.add(", ");", ""},
};

static void comp(Python *, Tree *, const PyConsumer *);
static void assign(Python *p, Tree *t, unsigned id);

/* Optimized Python function scopes expose a fresh, insertion-ordered
 * snapshot on every call. Unassigned slots are not part of the mapping. */
static void local_names(Python *p, int names_only) {
  if (!p->scope->parent) {
    emit(p, names_only ? "$dir($module%u)" : "$globalsOf($module%u)", p->module->id);
    return;
  }
  size_t count = 0;
  for (Binding *b = p->scope->bindings; b; b = b->next) {
    count++;
  }
  Binding **ordered = source_alloc(p->arena, (count + 1) * sizeof *ordered);
  size_t used = 0;
  for (Binding *b = p->scope->bindings; b; b = b->next) {
    if (!b->outer || b->parameter) {
      ordered[used++] = b;
    }
  }
  if (names_only) {
    emit(p, "Array.from(");
  }
  emit(p, "$localNames([");
  while (used) {
    const char *name = ordered[--used]->name;
    emit(p, "['%s',$v_%s],", name, name);
  }
  emit(p, "])");
  if (names_only) {
    emit(p, ".keys()).sort()");
  }
}

/* Every argument is a string literal. */
static int literal_strings(Tree *arg) {
  for (; arg; arg = more(arg)) {
    if (!is(arg, "Constant") || !is(field(arg, "value"), "str")) {
      return 0;
    }
  }
  return 1;
}

/* These methods link their library only when a program names them. */
static const char *method_helper(const char *name) {
  if (listed(PY_FACTORY_METHODS, name)) {
    return "$factoryMethod";
  }
  return !strcmp(name, "encode") || !strcmp(name, "decode")       ? "$codecMethod"
         : !strcmp(name, "format") || !strcmp(name, "format_map") ? "$formatMethod"
         : listed(" " PY_UNICODE_METHODS, name)                   ? "$textMethod"
         : listed(PY_INT_METHODS, name) || listed(PY_FLOAT_METHODS, name)
             ? "$numberMethod"
         : listed(" send throw close ", name) ? "$generatorMethod"
                                              : "$method";
}

static const char *method_receivers(Python *p, const char *name);

/* dict.get(d, k) and the like go through the methods of the value itself. */
static int type_method_known(Python *p, Tree *n) {
  char names[96];
  const char *types = method_receivers(p, text(n, "attr"));
  snprintf(names, sizeof names, " %s ", types ? types : "");
  return name_bound(p, text(field(n, "value"), "id")) ||
         listed(names, text(field(n, "value"), "id"));
}

/* A method read from a builtin type: str.strip, int.from_bytes. */
static int type_method(Python *p, Tree *n) {
  static const char *const functions[][3] = {
      {"str", "maketrans", "$makeTrans"},
      {"bytes", "maketrans", "$bytesMakeTrans"},
      {"bytearray", "maketrans", "$bytesMakeTrans"},
      {"bytes", "fromhex", "$bytes.fromhex"},
      {"bytearray", "fromhex", "$bytearray.fromhex"},
      {"int", "from_bytes", "$fromBytes"},
      {"bool", "from_bytes", "$boolFromBytes"},
      {"float", "fromhex", "$floatFromHex"}};
  Tree *value = field(n, "value");
  if (!is(value, "Name") || name_bound(p, text(value, "id"))) {
    return 0;
  }
  const char *type = text(value, "id"), *name = text(n, "attr");
  for (size_t i = 0; i < sizeof functions / sizeof *functions; i++) {
    if (!strcmp(type, functions[i][0]) && !strcmp(name, functions[i][1])) {
      emit(p, "%s", functions[i][2]);
      return 1;
    }
  }
  /* bool inherits the method descriptors of int. */
  if (!strcmp(type, "bool")) {
    type = "int";
  }
  char names[96];
  const char *types = method_receivers(p, name);
  snprintf(names, sizeof names, " %s ", types ? types : "");
  if (!strcmp(type, "dict") || !listed(names, type)) {
    return 0;
  }
  emit(p, "$typeMethod('%s','%s',%s)", type, name, method_helper(name));
  return 1;
}

/* A built-in type that a class extends has to be prepared for it. */
static void class_base(Python *p, Tree *n) {
  static const char *const types[] = {"dict", "list",  "tuple", "str",       "bytes",
                                      "int",  "float", "set",   "frozenset", "type"};
  Tree *value = is(n, "Subscript") ? field(n, "value") : n;
  const char *id = is(value, "Name") ? text(value, "id") : "";
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (!strcmp(id, types[i]) && !name_bound(p, id)) {
      emit(p, value == n ? "$%sClass" : "($%sClass,", id);
      if (value != n) {
        expr(p, n);
        emit(p, ")");
      }
      return;
    }
  }
  expr(p, n);
}

/* super() or super(C, self), as far as the comma before the name that is read. */
static int super_call(Python *p, Tree *n, const char *helper) {
  Tree *fn = field(n, "func"), *args = field(n, "args");
  if (!is(n, "Call") || !is(fn, "Name") || strcmp(text(fn, "id"), "super") ||
      name_bound(p, "super") || field(n, "keywords") || (!args && !p->class_id) ||
      (args && (!more(args) || more(more(args))))) {
    return 0;
  }
  emit(p, "%s(", helper);
  if (args) {
    list(p, args);
  } else {
    emit(p, "$cls%zu,$me%zu", p->class_id - 1, p->class_id - 1);
  }
  return 1;
}

/* The function reads super() or __class__, itself or in a function inside it. */
static int uses_super(Tree *n) {
  for (; n; n = n->next) {
    if ((is(n, "Call") && is(field(n, "func"), "Name") && !field(n, "args") &&
         !strcmp(text(field(n, "func"), "id"), "super")) ||
        (!is(n, "ClassDef") && uses_super(n->child))) {
      return 1;
    }
  }
  return 0;
}

/* The function that a direct call of a conversion needs, or NULL. */
static const char *conversion_call(Python *p, Tree *n) {
  Tree *fn = field(n, "func"), *arg = field(n, "args");
  const char *name = is(fn, "Name") ? text(fn, "id") : "";
  if (!*name || !listed(" int str bytes iter ", name) || name_bound(p, name)) {
    return NULL;
  }
  if (!strcmp(name, "iter")) {
    return arg && more(arg) ? "$callIterator" : NULL;
  }
  if ((arg && (more(arg) || is(arg, "Starred"))) || field(n, "keywords")) {
    return !strcmp(name, "int")   ? "$integerFrom"
           : !strcmp(name, "str") ? "$textFrom"
                                  : "$bytesFrom";
  }
  return arg && !strcmp(name, "bytes") && !is(field(arg, "value"), "int") ? "$bytesOf"
                                                                          : NULL;
}

static void call(Python *p, Tree *n) {
  Tree *fn = field(n, "func"), *arg = field(n, "args");
  /* print of string literals, in a module that cannot redirect standard
     output or rebind print, writes the same line as the builtin without
     converting values through $str. */
  if (is(fn, "Name") && !strcmp(text(fn, "id"), "print") && !p->redirects &&
      !field(n, "keywords") && !name_bound(p, "print") && literal_strings(arg)) {
    emit(p, "($line(");
    if (!arg) {
      emit(p, "\"\"");
    }
    for (Tree *a = arg; a; a = more(a)) {
      emit(p, "%s%s", a == arg ? "" : "+\" \"+", field(a, "value")->text);
    }
    emit(p, "),null)");
    return;
  }
  if (is(fn, "Name") && !arg && !field(n, "keywords") &&
      !name_bound(p, text(fn, "id"))) {
    const char *id = text(fn, "id");
    if (!strcmp(id, "globals")) {
      emit(p, "$globalsOf($module%u)", p->module->id);
      return;
    }
    if (!strcmp(id, "locals") || !strcmp(id, "vars") || !strcmp(id, "dir")) {
      local_names(p, !strcmp(id, "dir"));
      return;
    }
  }
  if (is(fn, "Name") && is(arg, "GeneratorExp") && !more(arg) &&
      !field(n, "keywords") && !name_bound(p, text(fn, "id"))) {
    for (size_t i = 0; i < sizeof consumers / sizeof *consumers; i++) {
      if (!strcmp(text(fn, "id"), consumers[i].name)) {
        comp(p, arg, &consumers[i]);
        return;
      }
    }
  }
  if (super_call(p, n, "$superObject")) {
    emit(p, ")");
    return;
  }
  if (is(fn, "Attribute") && super_call(p, field(fn, "value"), "$superGet")) {
    emit(p, ",'%s')(", text(fn, "attr"));
    arguments(p, n, 0);
    emit(p, ")");
    return;
  }
  if (is(fn, "Name") && !strcmp(text(fn, "id"), "type") && !name_bound(p, "type") &&
      (more(arg) || is(arg, "Starred"))) {
    emit(p, "$typeOf(");
    if (more(arg) && is(more(arg), "Tuple") && !more(more(more(arg)))) {
      expr(p, arg);
      emit(p, ",$tuple([");
      for (Tree *base = field(more(arg), "elts"); base; base = more(base)) {
        class_base(p, base);
        emit(p, ",");
      }
      emit(p, "]),");
      expr(p, more(more(arg)));
      keyword_arguments(p, field(n, "keywords"), 1);
    } else {
      arguments(p, n, 0);
    }
    emit(p, ")");
    return;
  }
  if (is(fn, "Name") && field(n, "keywords") && listed(" max min ", text(fn, "id")) &&
      !name_bound(p, text(fn, "id"))) {
    emit(p, "$extreme('%s',", text(fn, "id"));
    arguments(p, n, 0);
    emit(p, ")");
    return;
  }
  if (is(fn, "Name") && !strcmp(text(fn, "id"), "vars") && arg && !more(arg) &&
      !name_bound(p, "vars")) {
    emit(p, "$py_vars(");
    expr(p, arg);
    emit(p, ")");
    return;
  }
  const char *direct = conversion_call(p, n);
  if (direct) {
    emit(p, "%s(", direct);
    arguments(p, n, 0);
    emit(p, ")");
    return;
  }
  int run = run_call(p, n), boxed = async_function_call(p, n);
  if (boxed && p->names_traces) {
    /* A synchronous Python call around asyncio.run still has a caller when
     * the generated async function starts or resumes on a later turn. */
    emit(p, "(%s$syncCallers.invoke($runningCalls(),", wait_operator(p));
    name_ref(p, fn);
    arguments(p, n, 1);
    emit(p, ")).$value");
    return;
  }
  if (run || boxed) {
    emit(p, "(%s", wait_operator(p));
  }
  if (fn->module_call) {
    emit(p, "$moduleCall(");
    expr(p, field(fn, "value"));
    emit(p, ",'%s'", text(fn, "attr"));
    arguments(p, n, 1);
  } else if (is(fn, "Attribute") && type_method(p, fn)) {
    emit(p, "(");
    arguments(p, n, 0);
  } else if (is(fn, "Attribute")) {
    const char *attr = text(fn, "attr"), *helper = method_helper(attr);
    int tk = p->uses_tk && !strcmp(helper, "$method");
    emit(p, "%s(", tk ? "$tkAttribute" : helper);
    expr(p, field(fn, "value"));
    emit(p, ",\"%s\"", attr);
    if (tk) {
      emit(p, ",true)(");
    }
    arguments(p, n, !tk);
  } else {
    if (is(fn, "Name")) {
      name_ref(p, fn);
    } else {
      expr(p, fn);
    }
    emit(p, "(");
    arguments(p, n, 0);
  }
  emit(p, boxed ? ")).$value" : run ? "))" : ")");
}

static int builtin_call_named(Python *p, Tree *iter, const char *name) {
  if (!is(iter, "Call") || field(iter, "keywords")) {
    return 0;
  }
  Tree *fn = field(iter, "func");
  return is(fn, "Name") && !strcmp(text(fn, "id"), name) && !name_bound(p, name);
}

/* A direct use of the builtin with fixed arity needs only its induction
   values. Keep evaluation left to right, including for empty ranges. */
static int range_call(Python *p, Tree *iter) {
  return builtin_call_named(p, iter, "range");
}

static int range_arity(Tree *args) {
  int n = 0;
  for (Tree *arg = args; arg; arg = more(arg)) {
    if (is(arg, "Starred") || ++n > 3) {
      return 0;
    }
  }
  return n;
}

static const char *range_arg(int n, int i) {
  return n == 1 || i == 1 ? "stop" : i == 0 ? "start" : "step";
}

static void range_loop(Python *p, Tree *args, int n, unsigned id, int parameters) {
  if (!parameters) {
    int i = 0;
    for (Tree *arg = args; arg; arg = more(arg)) {
      emit(p, "let $%s%u=", range_arg(n, i++), id);
      expr(p, arg);
      emit(p, ";");
    }
  }
  /* Preserve constructor coercions and exceptions for dynamic operands. */
  int guards = 0, i = 0;
  for (Tree *arg = args; arg; arg = more(arg), i++) {
    Tree *v = field(arg, "value");
    if (is(arg, "Constant") && is(v, "int") &&
        strtoull(v->text, NULL, 10) <= 9007199254740991ULL) {
      continue;
    }
    if (!guards && n == 2) {
      emit(p, "let $step%u=1;", id);
    }
    emit(p, "%stypeof $%s%u!=='number'", guards++ ? "||" : "if(", range_arg(n, i), id);
  }
  if (n == 3) {
    emit(p, "%s$step%u===0", guards++ ? "||" : "if(", id);
  }
  if (guards) {
    emit(p, "){const $r%u=$range(", id);
    for (i = 0; i < n; i++) {
      emit(p, "%s$%s%u", i ? "," : "", range_arg(n, i), id);
    }
    emit(p, ");");
    for (i = 0; i < n; i++) {
      const char *name = range_arg(n, i);
      emit(p, "$%s%u=$r%u.%s;", name, id, id, name);
    }
    /* The constructor widens even the implicit unit step when the start
       is a BigInt. Keep that step for counted loops and comprehensions. */
    if (n == 2) {
      emit(p, "$step%u=$r%u.step;", id, id);
    }
    emit(p, "}");
  }
  emit(p, "for(let $tmp%u=", id);
  if (n == 1) {
    emit(p, "0;");
  } else {
    emit(p, "$start%u;", id);
  }
  if (n == 3) {
    emit(p, "$step%u>0?$tmp%u<$stop%u:$tmp%u>$stop%u;$tmp%u+=$step%u){", id, id, id, id,
         id, id, id);
  } else if (n == 2 && guards) {
    emit(p, "$tmp%u<$stop%u;$tmp%u+=$step%u){", id, id, id, id);
  } else {
    emit(p, "$tmp%u<$stop%u;$tmp%u+=1){", id, id, id);
  }
}

/* Whether something that can run later is made in N. */
static int makes_functions(Tree *n) {
  for (; n; n = n->next) {
    if (is(n, "Lambda") || is(n, "GeneratorExp") || makes_functions(n->child)) {
      return 1;
    }
  }
  return 0;
}

static void comp(Python *p, Tree *n, const PyConsumer *consumer) {
  int generator = !consumer && is(n, "GeneratorExp"), dict = is(n, "DictComp"),
      set = is(n, "SetComp");
  Tree *first = field(n, "generators"), *outer = field(first, "iter");
  /* Evaluate the first iterable in the enclosing scope. A generator must
     also validate its outer range before the first next() call. */
  int bounds =
      !generator && range_call(p, outer) ? range_arity(field(outer, "args")) : 0;
  unsigned outer_id = bounds ? ++p->serial : 0;
  int waits = !generator && suspends(p, n);
  /* A traceback names a generator, also where its consumer runs it in place. */
  int named = consumer && !waits && p->names_traces;
  emit(p, generator && p->generator_state ? "$generatorState.mark((function*("
          : generator                     ? "$generatorTypes.mark((function*("
          : waits && resumable(p)         ? "(yield* (function*("
          : waits                         ? "(await (async("
          : named                         ? "(function genexpr("
                                          : "((");
  if (bounds) {
    for (int i = 0; i < bounds; i++) {
      emit(p, "%s$%s%u", i ? "," : "", range_arg(bounds, i), outer_id);
    }
  } else {
    emit(p, "$outer");
  }
  emit(p, generator                          ? "){"
          : named || (waits && resumable(p)) ? "){let $out="
                                             : ")=>{let $out=");
  if (!generator) {
    emit(p, "%s;",
         consumer ? consumer->initial
         : dict   ? "$dict()"
         : set    ? "$set()"
                  : "[]");
  }
  ScopePy local = {.parent = p->scope}, names = {0};
  /* Functions made for the items share the variables, so they all see the last item. */
  int shared = makes_functions(n->child);
  if (shared) {
    p->scope = &names;
    for (Tree *g = first; g; g = more(g)) {
      collect(p, field(g, "target"));
    }
    for (Binding *b = names.bindings; b; b = b->next) {
      emit(p, "let $v_%s;", b->name);
      if (p->uses_cells && !p->module->library) {
        emit(p, "const $cell_%s=$linkedCell(()=>$v_%s,$x=>$v_%s=$x);", b->name, b->name,
             b->name);
      }
    }
  }
  p->scope = &local;
  for (Tree *g = first; g; g = more(g)) {
    if (strcmp(text(g, "is_async"), "0")) {
      unsupported(p, g, "async comprehension");
    }
    Tree *iter = field(g, "iter"), *args = field(iter, "args");
    int arity = g == first ? bounds : range_call(p, iter) ? range_arity(args) : 0;
    unsigned id = g == first && bounds ? outer_id : ++p->serial;
    if (arity) {
      range_loop(p, args, arity, id, g == first);
    } else {
      emit(p, "for(const $tmp%u of $iter(", id);
      if (g == first) {
        emit(p, "$outer");
      } else {
        expr(p, iter);
      }
      emit(p, ")){");
    }
    Tree *to = field(g, "target");
    if (is(to, "Name")) {
      emit(p, shared ? "" : "let ");
      target(p, to);
      emit(p, "=$tmp%u;", id);
    } else {
      ScopePy own = {0};
      p->scope = &own;
      collect(p, to);
      p->scope = &local;
      for (Binding *b = shared ? NULL : own.bindings; b; b = b->next) {
        emit(p, "let $v_%s;", b->name);
      }
      assign(p, to, id);
    }
    collect(p, field(g, "target"));
    if (shared && p->uses_cells) {
      for (Binding *b = local.bindings; b; b = b->next) {
        b->cell = 1;
      }
    }
    for (Tree *test = field(g, "ifs"); test; test = more(test)) {
      emit(p, "if(!$bool(");
      expr(p, test);
      emit(p, "))continue;");
    }
  }
  if (dict) {
    emit(p, "$put($out,");
    expr(p, field(n, "key"));
    emit(p, ",");
    expr(p, field(n, "value"));
  } else {
    emit(p, "%s",
         consumer    ? consumer->before
         : generator ? "yield ("
         : set       ? "$out.add("
                     : "$method($out,'append',");
    if (generator && p->generator_frames && !p->module->library) {
      emit(p, "$generatorFrames.at(%u,", line_at(p->source, n->offset));
      expr(p, field(n, "elt"));
      emit(p, ")");
    } else {
      expr(p, field(n, "elt"));
    }
  }
  emit(p, "%s", consumer ? consumer->after : ");");
  for (Tree *g = first; g; g = more(g)) {
    emit(p, "}");
  }
  if (consumer) {
    emit(p, "%s", consumer->finish);
  }
  p->scope = local.parent;
  emit(p, generator ? "})(" : "return $out;})(");
  if (bounds) {
    list(p, field(outer, "args"));
  } else {
    expr(p, outer);
  }
  if (generator && p->uses_code && !p->module->library) {
    emit(p, "),$codes%u.get(%zu))", p->module->id, n->offset);
  } else {
    emit(p, generator || waits ? "))" : ")");
  }
}

/* Direct attribute calls already dispatch through $method. Only link the
 * receiver binding code for a method that is read as a value. */
static const char *method_receivers(Python *p, const char *name) {
  static const struct {
    const char *type, *names;
  } builtins[] = {{"list", PY_LIST_METHODS},
                  {"tuple", PY_TUPLE_METHODS},
                  {"range", PY_RANGE_METHODS},
                  {"frozenset", PY_FROZENSET_METHODS},
                  {"dict", PY_DICT_METHODS},
                  {"set", PY_SET_METHODS},
                  {"str", PY_STR_METHODS},
                  {"bytes", PY_BYTES_METHODS},
                  {"bytearray", PY_BYTEARRAY_METHODS},
                  {"memoryview", PY_MEMORYVIEW_METHODS},
                  {"int", PY_INT_METHODS},
                  {"float", PY_FLOAT_METHODS},
                  {"complex", PY_COMPLEX_METHODS}};

  char types[80] = "";
  for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++) {
    if (listed(builtins[i].names, name)) {
      snprintf(types + strlen(types), sizeof types - strlen(types), "%s%s",
               *types ? " " : "", builtins[i].type);
    }
  }
  return *types ? source_text(p->arena, types, strlen(types)) : NULL;
}

/* CPython keeps float literals in the code object's constant table. Preserve
 * that identity while arithmetic and explicit float conversions allocate their
 * own results. Compare binary payloads so positive and negative zero differ. */
static void float_constant(Python *p, const char *text, int negative) {
  double number = strtod(text, NULL);
  if (negative) {
    number = -number;
  }
  FloatConstant *constant = p->floats;
  while (constant && memcmp(&constant->number, &number, sizeof number)) {
    constant = constant->next;
  }
  if (!constant) {
    constant = source_alloc(p->arena, sizeof *constant);
    *constant = (FloatConstant){.text = text,
                                .number = number,
                                .id = p->serial++,
                                .negative = negative,
                                .next = p->floats};
    p->floats = constant;
  }
  emit(p, "$floatConst%u", constant->id);
}

/* An expression that cannot be a str: % on it is only the remainder. */
static int not_text(Python *p, Tree *n) {
  if (is(n, "Constant")) {
    return !is(field(n, "value"), "str");
  }
  if (is(n, "UnaryOp") || is(n, "Compare")) {
    return 1;
  }
  if (is(n, "BinOp")) {
    Tree *op = field(n, "op");
    if (is(op, "Add") || is(op, "Mult")) {
      return not_text(p, field(n, "left")) && not_text(p, field(n, "right"));
    }
    return !is(op, "Mod") || not_text(p, field(n, "left"));
  }
  if (is(n, "Call") && is(field(n, "func"), "Name")) {
    static const char *const numeric[] = {"abs", "float", "hash", "id",
                                          "int", "len",   "ord",  "round"};
    const char *name = text(field(n, "func"), "id");
    for (size_t i = 0; i < sizeof numeric / sizeof *numeric; i++) {
      if (!strcmp(name, numeric[i])) {
        return !name_bound(p, name);
      }
    }
  }
  return 0;
}

/* A directly awaited, fixed-arity generator request never escapes. The helper
 * checks the receiver and method before entering the same resume function as
 * a deferred request. Tracked frames must retain the original await operand. */
static int await_generator_method(Python *p, Tree *call, int cancellable) {
  if (!is(call, "Call") || p->uses_tk || field(call, "keywords")) {
    return 0;
  }
  Tree *fn = field(call, "func"), *arg = field(call, "args");
  if (!is(fn, "Attribute") || fn->module_call) {
    return 0;
  }
  const char *name = text(fn, "attr");
  if (!strcmp(name, "asend")) {
    if (!arg || more(arg) || is(arg, "Starred")) {
      return 0;
    }
  } else if (arg || (strcmp(name, "__anext__") && strcmp(name, "aclose"))) {
    return 0;
  }
  if (find_module(p, "warnings")) {
    mark(p, call);
  }
  emit(p, "($agStep=$awaitGeneratorMethod(");
  expr(p, field(fn, "value"));
  emit(p, ",'%s',", name);
  expr(p, arg);
  emit(p, ",%s),$agStep.done===undefined?await $agStep.request:$agStep.value)",
       cancellable ? "$cancellable" : "null");
  return 1;
}

static void expr(Python *p, Tree *n) {
  if (!n) {
    emit(p, "null");
    return;
  }
  /* A nested call or a decorator can be on a different line from its
   * enclosing statement. Report the location where the call was made. */
  if ((is(n, "Call") || (n->field && part_of(n, "decorator_list"))) &&
      find_module(p, "warnings")) {
    mark(p, n);
  }
  if (p->plain_view && plain_expression(p, n)) {
    return;
  }
  Tree *value = field(n, "value"), *op = field(n, "op");
  if (is(n, "Constant") || is(n, "MatchSingleton")) {
    if (is(value, "complex")) {
      emit(p, "$complex(...%s)", value->text);
      return;
    }
    if (is(value, "ellipsis")) {
      emit(p, "$Ellipsis");
      return;
    }
    if (is(value, "bytes")) {
      emit(p, "$bytesLiteral(%s)", value->text);
      return;
    }
    if (is(value, "float")) {
      float_constant(p, value->text, 0);
      return;
    }
    int big = is(value, "int") && strtoull(value->text, NULL, 10) > 9007199254740991ULL;
    emit(p, "%s%s", value->text, big ? "n" : "");
  } else if (is(n, "Name")) {
    const char *id = text(n, "id");
    int named = p->uses_names && plain_builtin(p, id);
    emit(p, named ? "$named(" : "");
    name_ref(p, n);
    if (named) {
      emit(p, ",'%s','%s')", id, id);
    }
  } else if (is(n, "BinOp")) {
    double folded;
    if (constant_integer(p, n, 24, &folded)) {
      emit(p, "(%lld)", (long long)folded);
      return;
    }
    if (is(op, "Add") && builtin_call_named(p, field(n, "right"), "memoryview")) {
      /* Only a directly constructed view is a temporary. A saved view still
         prevents its exporter from resizing after concatenation. */
      emit(p, "$addView(");
    } else if (is(op, "BitOr")) {
      emit(p, "$typeOr(");
    } else {
      operator_call(p, operator_name(p, op), "$binary");
      if (is(op, "Mod") && !not_text(p, field(n, "left"))) {
        p->uses_percent = 1;
      }
    }
    expr(p, field(n, "left"));
    emit(p, ",");
    expr(p, field(n, "right"));
    emit(p, ")");
  } else if (is(n, "UnaryOp")) {
    if (is(op, "USub") || is(op, "UAdd")) {
      /* Built-in numeric literals have no user-defined unary method. Keep
         the sign visible to the common constant folder, including -0.0. */
      Tree *operand = field(n, "operand"), *literal = field(operand, "value");
      if (is(operand, "Constant") && (is(literal, "int") || is(literal, "float"))) {
        if (is(literal, "float")) {
          float_constant(p, literal->text, is(op, "USub"));
          return;
        }
        int negate =
            is(op, "USub") && !(is(literal, "int") && !strcmp(literal->text, "0"));
        emit(p, negate ? "(-" : "(");
        expr(p, operand);
        emit(p, ")");
        return;
      }
      emit(p, "$numberUnary('%s',", operator_name(p, op));
      expr(p, field(n, "operand"));
      emit(p, ")");
      return;
    }
    if (is(op, "Invert")) {
      emit(p, "$numberUnary('~',");
      expr(p, field(n, "operand"));
      emit(p, ")");
      return;
    }
    emit(p, "(%s(", is(op, "Not") ? "!$bool" : operator_name(p, op));
    expr(p, field(n, "operand"));
    emit(p, "))");
  } else if (is(n, "Compare")) {
    comparison(p, n);
  } else if (is(n, "BoolOp")) {
    /* A box keeps the await from running a coroutine that is only a value. */
    int waits = suspends(p, n);
    const char *box = waits ? "[" : "", *end = waits ? "]" : "";
    emit(p, waits && resumable(p) ? "(yield* (function*(){let $x;"
            : waits               ? "(await (async()=>{let $x;"
                                  : "(()=>{let $x;");
    for (Tree *v = field(n, "values"); v; v = more(v)) {
      emit(p, "$x=");
      expr(p, v);
      emit(p, ";");
      if (more(v)) {
        emit(p, "if(%s$bool($x))return %s$x%s;", is(op, "And") ? "!" : "", box, end);
      }
    }
    emit(p, "return %s$x%s;})()%s", box, end, waits ? ")[0]" : "");
  } else if (is(n, "IfExp")) {
    emit(p, "($bool(");
    expr(p, field(n, "test"));
    emit(p, ")?");
    expr(p, field(n, "body"));
    emit(p, ":");
    expr(p, field(n, "orelse"));
    emit(p, ")");
  } else if (is(n, "NamedExpr")) {
    emit(p, "(");
    target(p, field(n, "target"));
    emit(p, "=");
    expr(p, value);
    emit(p, ")");
  } else if (is(n, "Call")) {
    call(p, n);
  } else if (is(n, "Attribute")) {
    /* A saved C callback can reach this scope through a parameter, even when
       the calling module is the only one that imports its provider. */
    const char *attr = text(n, "attr"), *types = method_receivers(p, attr);
    if (super_call(p, value, "$superGet")) {
      emit(p, ",'%s')", attr);
    } else if (is(value, "Name") &&
               listed(" type int str float dict list tuple set ", text(value, "id")) &&
               attr[0] == '_' && attr[1] == '_' && strcmp(attr, "__name__") &&
               strcmp(attr, "__qualname__") && strcmp(attr, "__doc__") &&
               strcmp(attr, "__module__") &&
               (p->scope->class_name || !type_method_known(p, n))) {
      emit(p, "$zxAttribute(");
      class_base(p, value);
      emit(p, ",'%s')", attr);
    } else if (type_method(p, n)) {
    } else if (builtin_name(p, value, attr)) {
      emit(p, "'%s'", builtin_name(p, value, attr));
    } else if (listed(" real imag numerator denominator ", attr)) {
      emit(p, "$numberAttribute(");
      expr(p, value);
      emit(p, ",'%s')", attr);
    } else if (!p->uses_tk && listed(" send throw close ", attr)) {
      emit(p, "$generatorValue(");
      expr(p, value);
      emit(p, ",'%s')", attr);
    } else if (types) {
      emit(p, "$readAttribute(");
      expr(p, value);
      emit(p, ",'%s','%s',%s%s)", attr, types, method_helper(attr),
           p->uses_tk ? ",$tkAttribute" : "");
    } else {
      emit(p, p->uses_tk ? "$tkAttribute(" : "$zxAttribute(");
      expr(p, value);
      emit(p, ",\"%s\")", attr);
    }
  } else if (is(n, "Subscript")) {
    Tree *index = field(n, "slice");
    const char *id = is(value, "Name") ? text(value, "id") : "";
    int generic =
        (!strcmp(id, "list") || !strcmp(id, "dict") || !strcmp(id, "set") ||
         !strcmp(id, "tuple") || !strcmp(id, "frozenset") || !strcmp(id, "type")) &&
        !name_bound(p, id);
    emit(p, generic ? "$genericAlias(" : is(index, "Slice") ? "$slice(" : "$get(");
    expr(p, value);
    emit(p, ",");
    if (is(index, "Slice")) {
      expr(p, field(index, "lower"));
      emit(p, ",");
      expr(p, field(index, "upper"));
      emit(p, ",");
      expr(p, field(index, "step"));
    } else {
      expr(p, index);
    }
    emit(p, ")");
  } else if (is(n, "Slice")) {
    emit(p, "$py_slice(");
    expr(p, field(n, "lower"));
    emit(p, ",");
    expr(p, field(n, "upper"));
    emit(p, ",");
    expr(p, field(n, "step"));
    emit(p, ")");
  } else if (is(n, "List") || is(n, "Tuple") || is(n, "Set")) {
    emit(p, is(n, "Set") ? "$set([" : is(n, "Tuple") ? "$tuple([" : "[");
    list(p, field(n, "elts"));
    emit(p, is(n, "List") ? "]" : "])");
  } else if (is(n, "Starred")) {
    emit(p, "...$iter(");
    expr(p, value);
    emit(p, ")");
  } else if (is(n, "Dict")) {
    /* CPython 3.13.5 builds bounded groups of up to 17 pairs before
       merging them. Small groups evaluate all pairs before hashing. */
    const char *start = !suspends(p, n) ? "((()=>{"
                        : resumable(p)  ? "(yield* (function*(){"
                                        : "(await (async()=>{";
    emit(p, "%slet $literal=null;", start);
    Tree *k = field(n, "keys"), *v = field(n, "values");
    while (k) {
      if (is(k, "NoneType")) {
        emit(p, "if($literal===null)$literal=$dict();$dictUnpack($literal,");
        expr(p, v);
        emit(p, ");");
        k = more(k);
        v = more(v);
        continue;
      }
      int count = 0;
      for (Tree *part = k; part && !is(part, "NoneType") && count < 17;
           part = more(part)) {
        count++;
      }
      emit(p, "{const $chunk=");
      if (count <= 15) {
        emit(p, "$dict([");
      } else {
        emit(p, "%sconst $chunk=$dict();", start);
      }
      for (int i = 0; i < count; i++, k = more(k), v = more(v)) {
        if (count <= 15) {
          if (i) {
            emit(p, ",");
          }
          emit(p, "[");
        } else {
          emit(p, "$put($chunk,");
        }
        expr(p, k);
        emit(p, ",");
        expr(p, v);
        emit(p, count <= 15 ? "]" : ");");
      }
      emit(p, count <= 15 ? "]);" : "return $chunk;})());");
      emit(p, "if($literal===null)$literal=$chunk;else $dictUnpack($literal,$chunk);}");
    }
    emit(p, "return $literal===null?$dict():$literal;})())");
  } else if (comprehension(n)) {
    comp(p, n, NULL);
  } else if (is(n, "Lambda")) {
    define(p, n, 0);
  } else if (is(n, "Await") || is(n, "Yield") || is(n, "YieldFrom")) {
    int cancellable = is(n, "Await") && p->async_entry;
    p->awaits_cancellable |= cancellable;
    int tracked = is(n, "Await") && p->in_coroutine;
    if (is(n, "Await") && p->in_async_generator) {
      emit(p, cancellable ? "(await $agWait($cancellable(" : "(await $agWait(");
      expr(p, value);
      emit(p, cancellable ? ")))" : "))");
      return;
    }
    if (is(n, "Await") && resumable(p)) {
      emit(p, cancellable ? "(yield $cancellable($cr.at(%u," : "(yield $cr.at(%u,",
           line_at(p->source, n->offset));
      expr(p, value);
      emit(p, cancellable ? ")))" : "))");
      return;
    }
    if (!tracked && is(n, "Await") && await_generator_method(p, value, cancellable)) {
      return;
    }
    if (tracked) {
      emit(p, "$cr.at(%u,", line_at(p->source, n->offset));
    }
    emit(p, cancellable          ? "(await $cancellable("
            : is(n, "Await")     ? "(await "
            : is(n, "Yield")     ? "((yield "
            : p->generator_state ? "(yield* $generatorState.delegate("
                                 : "(yield* $yieldFrom(");
    int position = p->generator_frames && !is(n, "Await") && !p->module->library;
    if (tracked) {
      emit(p, "$cr.wait(%u,", line_at(p->source, n->offset));
    }
    if (position) {
      emit(p, "$generatorFrames.at(%u,", line_at(p->source, n->offset));
    }
    expr(p, value);
    if (position || tracked) {
      emit(p, ")");
    }
    emit(p, is(n, "Yield")                      ? ")??null)"
            : cancellable || is(n, "YieldFrom") ? "))"
                                                : ")");
    if (tracked) {
      emit(p, ")");
    }
  } else if (is(n, "JoinedStr")) {
    emit(p, "[ ");
    list(p, field(n, "values"));
    emit(p, "].join('')");
  } else if (is(n, "FormattedValue")) {
    /* Fields without a specification need no formatter. */
    Tree *spec = field(n, "format_spec");
    int conversion = atoi(text(n, "conversion"));
    emit(p, spec ? "$format(" : conversion < 0 ? "$formatPlain(" : "(");
    emit(p, conversion == 'r'   ? "$repr("
            : conversion == 's' ? "$str("
            : conversion == 'a' ? "$py_ascii("
                                : "(");
    expr(p, value);
    emit(p, ")");
    if (spec) {
      emit(p, ",");
      expr(p, spec);
    }
    emit(p, ")");
  } else {
    unsupported(p, n, "expression");
  }
}

enum {
  PLAIN_FUNCTION,
  INSTANCE_METHOD,
  STATIC_METHOD,
  CLASS_METHOD,
  PROPERTY_GET,
  PROPERTY_SET
};

/* Bind a class method to the class used for lookup, including subclasses.
   Leave locally shadowed decorator names to ordinary expression lowering. */
static int method_binding(Python *p, Tree *n) {
  Tree *dec = field(n, "decorator_list");
  if (is(dec, "Name") && !name_bound(p, text(dec, "id"))) {
    if (!strcmp(text(dec, "id"), "property")) {
      return PROPERTY_GET;
    }
    if (!strcmp(text(dec, "id"), "staticmethod")) {
      return STATIC_METHOD;
    }
    if (!strcmp(text(dec, "id"), "classmethod")) {
      return CLASS_METHOD;
    }
  }
  if (is(dec, "Attribute") && !more(dec) &&
      listed(" getter setter deleter ", text(dec, "attr")) &&
      is(field(dec, "value"), "Name") &&
      !strcmp(text(field(dec, "value"), "id"), text(n, "name"))) {
    return PROPERTY_SET;
  }
  return INSTANCE_METHOD;
}

static void annotation(Python *p, Tree *value) {
  if (is(value, "str")) {
    /* The grammar encoded a deferred annotation as a JSON string. */
    emit(p, "%s", value->text);
  } else {
    expr(p, value);
  }
}

static int has_annotations(Python *p, Tree *n) {
  if (p->drops_annotations) {
    return 0;
  }
  Tree *args = field(n, "args");
  int annotated = p->uses_annotations || field(n, "returns") != NULL;
  for (Tree *a = args->child; a; a = a->next) {
    if (is(a, "arg") && field(a, "annotation")) {
      annotated = 1;
    }
  }
  return annotated;
}

static void function_annotations(Python *p, Tree *n) {
  Tree *args = field(n, "args");
  emit(p, "new Map([");
  /* CPython 3.13 visits regular parameters before positional-only ones. */
  const char *groups[] = {"args", "posonlyargs", "vararg", "kwonlyargs", "kwarg"};
  for (size_t i = 0; i < sizeof groups / sizeof *groups; ++i) {
    for (Tree *a = field(args, groups[i]); a; a = more(a)) {
      if (field(a, "annotation")) {
        emit(p, "['%s',", text(a, "arg"));
        annotation(p, field(a, "annotation"));
        emit(p, "],");
      }
    }
  }
  if (field(n, "returns")) {
    emit(p, "['return',");
    annotation(p, field(n, "returns"));
    emit(p, "]");
  }
  emit(p, "])");
}

static void lazy_type_expression(Python *p, Tree *value) {
  int outer = p->lazy_type;
  p->lazy_type = 1;
  expr(p, value);
  p->lazy_type = outer;
}

/* Type parameters have a lexical annotation scope. Bounds and defaults are
 * closures over that scope, including later definitions in the module. */
static void type_parameters(Python *p, Tree *params, ScopePy *scope) {
  scope->parent = p->scope;
  p->scope = scope;
  for (Tree *a = params; a; a = more(a)) {
    bind_name(p, text(a, "name"), 0);
  }
  for (Tree *a = params; a; a = more(a)) {
    const char *name = text(a, "name");
    Tree *bound = field(a, "bound"), *value = field(a, "default_value");
    emit(p, "const $v_%s=$lib__typing.$parameter($lib__typing.%s,'%s',", name, a->kind,
         name);
    if (bound) {
      emit(p, is(bound, "Tuple") ? "null,()=>" : "()=>");
      lazy_type_expression(p, bound);
      emit(p, is(bound, "Tuple") ? "," : ",null,");
    } else {
      emit(p, "null,null,");
    }
    if (value) {
      emit(p, "()=>");
      lazy_type_expression(p, value);
    } else {
      emit(p, "null");
    }
    emit(p, ",'infer');");
  }
  emit(p, "const $params=$tuple([");
  for (Tree *a = params; a; a = more(a)) {
    emit(p, "$v_%s,", text(a, "name"));
  }
  emit(p, "]);");
}

static void function_defaults(Python *p, int positional, Tree *defaults, Tree *kw) {
  emit(p, "[");
  for (int i = 0; i < positional - count(defaults); i++) {
    emit(p, "undefined,");
  }
  list(p, defaults);
  if (defaults && kw) {
    emit(p, ",");
  }
  for (; kw; kw = more(kw)) {
    if (is(kw, "NoneType")) {
      emit(p, "undefined");
    } else {
      expr(p, kw);
    }
    emit(p, ",");
  }
  emit(p, "]");
}

/* The name that Python gives a function, such as counter.<locals>.<lambda>. */
static void plain_qualified(Python *p, Tree *n) {
  Tree *definitions[64];
  int depth = 0;
  for (ScopePy *scope = p->scope; scope; scope = scope->parent) {
    if (scope->definition && scope->definition != n && depth < 64) {
      definitions[depth++] = scope->definition;
    }
  }
  while (depth--) {
    emit(p, "%s.<locals>.",
         is(definitions[depth], "Lambda") ? "<lambda>"
                                          : text(definitions[depth], "name"));
  }
  emit(p, "%s()", is(n, "Lambda") ? "<lambda>" : text(n, "name"));
}

/* A package can call the function with any number of values. Python's own errors. */
static void plain_arguments(Python *p, Tree *n) {
  Tree *args = field(field(n, "args"), "args");
  int wanted = count(args), given = 0;
  for (Tree *first = args; first; first = more(first), given++) {
    int missing = wanted - given, at = 0;
    emit(p, "if(arguments.length===%d)$misfit(\"", given);
    plain_qualified(p, n);
    emit(p, " missing %d required positional argument%s: ", missing,
         missing > 1 ? "s" : "");
    for (Tree *a = first; a; a = more(a), at++) {
      emit(p, "%s%s'%s'", at && missing > 2 ? "," : "",
           !at        ? ""
           : !more(a) ? " and "
                      : " ",
           text(a, "arg"));
    }
    emit(p, "\");");
  }
  emit(p, "if(arguments.length!==%d)$misfit(\"", wanted);
  plain_qualified(p, n);
  emit(p,
       " takes %d positional argument%s but \",arguments.length,"
       "arguments.length===1?\" was given\":\" were given\");",
       wanted, wanted == 1 ? "" : "s");
}

/* A function of a plain view. The view itself gives it exactly its parameters. */
/* The name of a function in error traces. JavaScript keeps some for itself,
 * and its own functions, such as Array, start with a capital. */
static void traced_name(Python *p, Tree *n) {
  /* Linked modules share an image. Preserve the defining module and source
   * offset even when two functions share a line, name or file basename. */
  if (p->uses_code && !p->module->library) {
    emit(p, " $pyCode%u_%zu", p->module->id, n->offset);
    return;
  }
  static const char *const reserved[] = {
      "arguments", "case",     "catch",   "const",      "debugger",  "default",
      "delete",    "do",       "enum",    "eval",       "export",    "extends",
      "false",     "function", "let",     "instanceof", "interface", "new",
      "null",      "package",  "private", "protected",  "public",    "static",
      "super",     "switch",   "this",    "throw",      "true",      "typeof",
      "undefined", "var",      "void",    "implements"};
  const char *name = is(n, "Lambda") ? "lambda" : text(n, "name");
  int taken = *name >= 'A' && *name <= 'Z';
  for (size_t i = 0; i < sizeof reserved / sizeof *reserved; i++) {
    taken |= !strcmp(name, reserved[i]);
  }
  emit(p, " %s%s", name, taken ? "_" : "");
}

static void define_plain(Python *p, Tree *n) {
  ScopePy local = {.parent = p->scope, .definition = n};
  p->scope = &local;
  emit(p, "function");
  traced_name(p, n);
  emit(p, "(");
  for (Tree *a = field(field(n, "args"), "args"); a; a = more(a)) {
    const char *name = text(a, "arg");
    bind_name(p, name, 1);
    lookup(p->scope, name)->parameter = 1;
    emit(p, "$v_%s,", name);
  }
  emit(p, "){");
  if (plain_marked(p, n) == CALLED) {
    plain_arguments(p, n);
  }
  if (is(n, "Lambda")) {
    emit(p, "return ");
    expr(p, field(n, "body"));
    emit(p, ";}");
  } else {
    declarations(p, field(n, "body"));
    block(p, field(n, "body"));
    emit(p, "return null;}");
  }
  p->scope = local.parent;
}

/* The qualified NAME of something made here, followed by END. */
static const char *qualified(Python *p, const char *name, const char *end) {
  const char *outer = p->outer_name ? p->outer_name : "";
  size_t size = strlen(outer) + strlen(name) + strlen(end) + 1;
  char *result = source_alloc(p->arena, size);
  snprintf(result, size, "%s%s%s", outer, name, end);
  return result;
}

/* The text at the start of a function or class, which only __doc__ reads. */
static Tree *documentation(Python *p, Tree *n) {
  Tree *body = field(n, "body"), *value = field(body, "value");
  return p->names_special && is(body, "Expr") && is(value, "Constant") &&
                 is(field(value, "value"), "str")
             ? value
             : NULL;
}

/* The next line break in a quoted text, or NULL. */
static const char *line_end(const char *at) {
  while (*at && strncmp(at, "\\n", 2)) {
    at += *at == '\\' ? 2 : 1;
  }
  return *at ? at : NULL;
}

/* CPython takes the indentation that the later lines share out of a text. */
static void documentation_text(Python *p, Tree *n) {
  Tree *value = documentation(p, n);
  if (!value) {
    emit(p, "null");
    return;
  }
  const char *text = field(value, "value")->text;
  size_t margin = SIZE_MAX;
  for (const char *at = line_end(text); at; at = line_end(at)) {
    size_t spaces = strspn(at += 2, " ");
    if (strncmp(at + spaces, "\\n", 2) && at[spaces] != '"' && spaces < margin) {
      margin = spaces;
    }
  }
  emit(p, "\"");
  const char *at = text + 1 + strspn(text + 1, " ");
  for (const char *end; (end = line_end(at));) {
    emit(p, "%.*s", (int)(end + 2 - at), at);
    size_t spaces = strspn(end + 2, " ");
    at = end + 2 + (spaces < margin ? spaces : margin);
  }
  emit(p, "%s", at);
}

/* The grammar compiler supplies the exact order of closure slots, including
 * variables passed through an intermediate function which never reads them. */
static Tree *closure_names(Python *p, Tree *n, const char *kind) {
  if (p->uses_cells && !p->module->library) {
    for (Tree *item = p->module->closures; item; item = more(item)) {
      if (item->offset == n->offset) {
        return field(item, kind);
      }
    }
  }
  return NULL;
}

static void function_text(Python *p, Tree *n) {
  /* Separately compiled libraries do not carry the application's code table.
   * Preserve the coroutine bit on the callable itself across that boundary. */
  if ((!p->uses_code || p->module->library) && is(n, "AsyncFunctionDef") &&
      !yields(field(n, "body"))) {
    emit(p, "$fn.$pythonCoroutine=true;");
  }
  if (p->uses_code && !p->module->library) {
    emit(p, "$fn.__code__=$codes%u.get(%zu);", p->module->id, n->offset);
    if (p->uses_cells) {
      emit(p, "Object.defineProperty($fn,'__closure__',{value:");
      Tree *names = closure_names(p, n, "free");
      if (names) {
        emit(p, "$tuple([");
        for (Tree *name = names; name; name = more(name)) {
          emit(p, "$cell_%s,", name->text);
        }
        emit(p, "])");
      } else {
        emit(p, "null");
      }
      emit(p, "});");
    }
  }
  if (documentation(p, n)) {
    emit(p, "$fn.__doc__=");
    documentation_text(p, n);
    emit(p, ";");
  }
}

static void define(Python *p, Tree *n, int method) {
  if (p->plain_view) {
    define_plain(p, n);
    return;
  }
  Tree *args = field(n, "args"), *body = field(n, "body");
  int lambda = is(n, "Lambda"), generator = yields(body),
      async = is(n, "AsyncFunctionDef");
  AsyncName *runner = async_name(p->async_names, text(n, "name"), ASYNC_FUNCTION);
  int boxed = runner && runner->definition == n, outer_box = p->boxed;
  Tree *groups[] = {field(args, "posonlyargs"), field(args, "args"),
                    field(args, "kwonlyargs")};
  int positional = count(groups[0]) + count(groups[1]);
  Tree *defaults = field(args, "defaults"), *kw = field(args, "kw_defaults");
  Tree *decorators = field(n, "decorator_list");
  if (method != PLAIN_FUNCTION && method != INSTANCE_METHOD) {
    decorators = more(decorators);
  }
  for (Tree *dec = decorators; dec; dec = more(dec)) {
    expr(p, dec);
    emit(p, "(");
  }
  const char *own_name = lambda ? "<lambda>" : text(n, "name");
  const char *outer_name = p->outer_name;
  if (p->uses_names) {
    emit(p, "(($fn)=>{$fn.$pythonFunction=true;");
    function_text(p, n);
    emit(p, "return $named($fn,'%s','%s'", own_name, qualified(p, own_name, ""));
    emit(p, *p->module->name ? ",'%s');})(" : ");})(", p->module->name);
  } else {
    emit(p, "(($fn)=>{$fn.$pythonFunction=true;");
    function_text(p, n);
    emit(p, "return $fn;})(");
  }
  Tree *params = field(n, "type_params");
  ScopePy parameters = {0};
  if (params) {
    /* Default arguments evaluate in the surrounding scope, before the
     * annotation scope introduces names that may shadow outer bindings. */
    emit(p, "(($outerDefaults)=>{");
    type_parameters(p, params, &parameters);
    emit(p, "const $generic=");
  } else if (p->uses_type_params) {
    emit(p, "(($fn)=>{$fn.__type_params__=$tuple([]);return $fn;})(");
  }
  int annotated = has_annotations(p, n);
  if (annotated) {
    /* Defaults are evaluated before annotations. Decorators see the finished
     * function, including its mutable annotation dictionary. */
    emit(p, "(($fn,$annotations)=>{$fn.__annotations__=$annotations;return $fn;})(");
  }
  if (generator && async) {
    emit(p, "(($gen)=>(...$params)=>$asyncGenerator($gen,$params))(");
  } else if (generator) {
    emit(p, "(($gen)=>(");
    if (p->names_traces && p->uses_code && !p->module->library) {
      Tree *first = field(n, "decorator_list");
      emit(p, "$generatorLines[%u]='$pyCode%u_%zu',",
           line_at(p->source, first ? first->offset : n->offset), p->module->id,
           n->offset);
    } else if (p->names_traces) {
      emit(p, "$generatorLines[%u]='%s',", line_at(p->source, n->offset),
           lambda ? "<lambda>" : text(n, "name"));
    }
    emit(p, "(...$params)=>%s.mark($gen(...$params)",
         p->generator_state ? "$generatorState" : "$generatorTypes");
    if (p->uses_code && !p->module->library) {
      emit(p, ",$codes%u.get(%zu)", p->module->id, n->offset);
    }
    emit(p, ")))(");
  }
  emit(p, "(($defaults)=>%sfunction%s", boxed || (async && generator) ? "async " : "",
       generator ? "*" : "");
  /* Only the deferred body owns a Python frame. The factory itself must
   * stay invisible even when the caller has the very same code object. */
  if (async && !generator && p->coroutine_info && !p->module->library) {
    emit(p, " $pyMakeCoroutine");
  } else {
    traced_name(p, n);
  }
  emit(p, async && generator ? "($agWait,...$args){" : "(...$args){");
  if (async && !generator) {
    if (p->coroutine_info && !p->module->library) {
      emit(p, "return $coroutineInfo($codes%u.get(%zu),%s", p->module->id, n->offset,
           p->coroutine_methods ? "function*" : "async function");
      traced_name(p, n);
      emit(p, "($cr){try{");
    } else {
      emit(p, "return $awaiting.coroutine(async()=>{");
    }
  }
  /* Count synchronous Python invocations, including methods and lambdas.
   * A suspended generator leaves the stack at each yield. Its resume wrapper
   * below the frontend owns the guard instead of the generator body. */
  int guarded = p->checks_recursion && !p->module->library && !generator && !async;
  if (guarded) {
    emit(p, "$recursion.enter();try{");
  }
  size_t class_id = p->class_id;
  if (p->scope->class_name) {
    /* The members' name ends in the number of the class: $ns12. */
    p->class_id = strtoul(p->scope->class_name + 3, NULL, 10) + 1;
    if (uses_super(body)) {
      emit(p, "const $me%zu=$args[0];", p->class_id - 1);
    }
  }
  emit(p, "const $values=$bind($args,[");
  for (int j = 0; j < 3; j++) {
    for (Tree *a = groups[j]; a; a = more(a)) {
      emit(p, "'%s',", text(a, "arg"));
    }
  }
  emit(p, "],%d,%d,$defaults,%d,%s,'%s');", count(groups[0]), positional,
       field(args, "vararg") != NULL, field(args, "kwarg") ? "$keywordMap" : "0",
       qualified(p, own_name, ""));
  ScopePy local = {.parent = p->scope};
  p->scope = &local;
  unsigned loop = p->loop;
  p->loop = 0;
  int outer_coroutine = p->in_coroutine;
  int outer_async_generator = p->in_async_generator;
  p->in_async_generator = async && generator;
  p->in_coroutine = async && !generator && p->coroutine_info && !p->module->library;
  if (async && !generator && !p->in_coroutine &&
      (listed(p->members->buffer, "asend") || listed(p->members->buffer, "aclose") ||
       listed(p->members->buffer, "__anext__"))) {
    emit(p, "let $agStep;");
  }
  p->boxed = boxed;
  p->outer_name = qualified(p, own_name, ".<locals>.");
  int index = 0;
  for (Tree *a = args->child; a; a = a->next) {
    if (!is(a, "arg")) {
      continue;
    }
    const char *name = text(a, "arg");
    bind_name(p, name, 1);
    lookup(p->scope, name)->parameter = 1;
    if (a == field(args, "vararg")) {
      emit(p, "let $v_%s=$values.rest;", name);
    } else if (a == field(args, "kwarg")) {
      emit(p, "let $v_%s=$values.kw;", name);
    } else {
      emit(p, "let $v_%s=$values[%d];", name, index++);
    }
  }
  declarations(p, body);
  /* Each invocation owns one cell per captured binding. Its accessors operate
   * on the lexical variable used by ordinary reads and nonlocal assignments. */
  for (Tree *name = closure_names(p, n, "cell"); name; name = more(name)) {
    Binding *b = lookup(&local, name->text);
    if (b && (!b->outer || b->parameter)) {
      b->cell = 1;
      emit(p, "const $cell_%s=$linkedCell(()=>$v_%s,$x=>$v_%s=$x);", name->text,
           name->text, name->text);
    }
  }
  if (lambda) {
    emit(p, "return ");
    expr(p, body);
    emit(p, ";");
  } else {
    block(p, body);
    if (!generator) {
      emit(p, boxed ? "return {$value:null};" : "return null;");
    }
  }
  if (guarded) {
    emit(p, "}finally{$recursion.depth--;}");
  }
  if (p->in_coroutine) {
    emit(p, "}finally{$cr.finish();}");
  }
  if (async && !generator) {
    emit(p, resumable(p) ? "},$coroutineControl);" : "});");
  }
  p->in_coroutine = outer_coroutine;
  p->in_async_generator = outer_async_generator;
  p->boxed = outer_box;
  p->class_id = class_id;
  p->outer_name = outer_name;
  p->scope = local.parent;
  p->loop = loop;
  emit(p, "})(");
  if (params) {
    emit(p, "$outerDefaults");
  } else {
    function_defaults(p, positional, defaults, kw);
  }
  emit(p, generator ? "))" : ")");
  if (annotated) {
    emit(p, ",");
    function_annotations(p, n);
    emit(p, ")");
  }
  if (params) {
    p->scope = parameters.parent;
    emit(p, ";$generic.__type_params__=$params;return $generic;})(");
    function_defaults(p, positional, defaults, kw);
    emit(p, ")");
  } else if (p->uses_type_params) {
    emit(p, ")");
  }
  emit(p, ")");
  for (Tree *dec = decorators; dec; dec = more(dec)) {
    emit(p, ")");
  }
}

static void assign(Python *p, Tree *t, unsigned id) {
  if (is(t, "List") || is(t, "Tuple")) {
    Tree *items = field(t, "elts");
    int star = -1, index = 0;
    for (Tree *a = items; a; a = more(a), index++) {
      if (is(a, "Starred")) {
        star = index;
      }
    }
    unsigned unpack = ++p->serial;
    /* A plain view takes only useState apart, which gives two values. */
    emit(p,
         p->plain_view ? "const $unpack%u=$tmp%u;"
                       : "const $unpack%u=$unpack($tmp%u,%d,%d);",
         unpack, id, index, star);
    /* All values are taken before the first one is stored. */
    unsigned first = p->serial + 1;
    p->serial += (unsigned)index;
    index = 0;
    for (Tree *a = items; a; a = more(a), index++) {
      emit(p, "const $tmp%u=$unpack%u[%d];", first + (unsigned)index, unpack, index);
    }
    for (Tree *a = items; a; a = more(a)) {
      assign(p, is(a, "Starred") ? field(a, "value") : a, first++);
    }
  } else if (is(t, "Subscript")) {
    Tree *index = field(t, "slice");
    emit(p, is(index, "Slice") ? "$assignSlice(" : "$put(");
    expr(p, field(t, "value"));
    emit(p, ",");
    if (is(index, "Slice")) {
      expr(p, field(index, "lower"));
      emit(p, ",");
      expr(p, field(index, "upper"));
      emit(p, ",");
      expr(p, field(index, "step"));
    } else {
      expr(p, index);
    }
    emit(p, ",$tmp%u);", id);
  } else if (is(t, "Attribute")) {
    const char *name = text(t, "attr");
    int whole = !strcmp(name, "__class__") || !strcmp(name, "__dict__");
    emit(p, whole ? "$writeWhole(" : "$writeAttr(");
    expr(p, field(t, "value"));
    emit(p, ",'%s',$tmp%u);", text(t, "attr"), id);
  } else {
    emit(p, "(");
    target(p, t);
    emit(p, "=$tmp%u);", id);
  }
}

/* A fresh, fixed-width tuple or list used only for unpacking has no
   observable identity. Finish every RHS expression before the first target
   store, then visit targets in source order, including repeated names and
   subscriptions whose addresses can depend on an earlier assignment. */
static int unpack_literal(Python *p, Tree *target, Tree *value) {
  if (more(target) || (!is(target, "Tuple") && !is(target, "List")) ||
      (!is(value, "Tuple") && !is(value, "List"))) {
    return 0;
  }
  Tree *targets = field(target, "elts"), *values = field(value, "elts");
  Tree *a = targets, *b = values;
  unsigned size = 0;
  while (a && b) {
    if (is(a, "Starred") || is(b, "Starred")) {
      return 0;
    }
    size++;
    a = more(a);
    b = more(b);
  }
  if (a || b) {
    return 0;
  }
  unsigned first = p->serial + 1;
  p->serial += size;
  unsigned id = first;
  for (b = values; b; b = more(b)) {
    emit(p, "const $tmp%u=", id++);
    expr(p, b);
    emit(p, ";");
  }
  for (a = targets; a; a = more(a)) {
    assign(p, a, first++);
  }
  return 1;
}

static int counted_range(Python *p, Tree *n, unsigned id) {
  Tree *iter = field(n, "iter");
  if (!is(n, "For") || !range_call(p, iter)) {
    return 0;
  }
  Tree *args = field(iter, "args");
  int arity = range_arity(args);
  if (arity) {
    range_loop(p, args, arity, id, 0);
    return 1;
  }
  emit(p, "const $r%u=", id);
  expr(p, iter);
  emit(p, ";const $stop%u=$r%u.stop,$step%u=$r%u.step;", id, id, id, id);
  emit(p,
       "for(let "
       "$tmp%u=$r%u.start;$step%u>0?$tmp%u<$stop%u:$tmp%u>$stop%u;$tmp%u+=$step%u){",
       id, id, id, id, id, id, id, id, id);
  return 1;
}

static void loop_statement(Python *p, Tree *n, unsigned id) {
  unsigned saved = p->loop;
  p->loop = id;
  emit(p, "let $broke%u=false;", id);
  if (is(n, "While")) {
    Tree *test = field(n, "test");
    if (is(test, "Constant") && is(field(test, "value"), "bool")) {
      emit(p, "while(%s){", text(test, "value"));
    } else {
      emit(p, "while($bool(");
      expr(p, test);
      emit(p, ")){");
    }
  } else {
    if (is(n, "AsyncFor")) {
      emit(p, "const $ait%u=", id);
      expr(p, field(n, "iter"));
      emit(p, ".__aiter__();");
      int direct = !p->in_coroutine && !p->in_async_generator;
      if (direct) {
        emit(p, "const $frame%u=$asyncFrames.get($ait%u);", id, id);
      }
      emit(p, "while(true){let $tmp%u;", id);
      if (direct) {
        /* The iterator is fixed, but its method may change between items.
         * Only a normal end step terminates the loop without an exception. */
        emit(p,
             "if($frame%u&&$frame%u.__anext__===$ait%u.__anext__){"
             "const $next%u=$frame%u.resume('anext',null,true);"
             "if($next%u.done)break;$tmp%u=$next%u.value;}else ",
             id, id, id, id, id, id, id, id);
      }
      emit(p,
           "try{$tmp%u=%s$ait%u.__anext__();}catch($err){"
           "if($err.kind==='StopAsyncIteration')break;throw $err;}",
           id, wait_operator(p), id);
    } else if (!counted_range(p, n, id)) {
      emit(p, "for(const $tmp%u of $iter(", id);
      expr(p, field(n, "iter"));
      emit(p, ")){");
    }
    assign(p, field(n, "target"), id);
  }
  block(p, field(n, "body"));
  emit(p, "}");
  p->loop = saved;
  if (field(n, "orelse")) {
    emit(p, "if(!$broke%u){", id);
    block(p, field(n, "orelse"));
    emit(p, "}");
  }
}

/* A function in the body of a class. The built-in decorators need no call. */
static void class_function(Python *p, Tree *n) {
  int binding = method_binding(p, n);
  Tree *decorators = field(n, "decorator_list");
  int wrapped = binding == INSTANCE_METHOD && decorators;
  if (binding == PROPERTY_SET) {
    emit(p, "%s.%s(", slot(p, text(n, "name")), text(decorators, "attr"));
  } else if (binding != INSTANCE_METHOD) {
    emit(p, binding == PROPERTY_GET    ? "$prop("
            : binding == STATIC_METHOD ? "$describe('static',"
                                       : "$describe('class',");
  } else if (wrapped) {
    emit(p, "$decorated(");
  }
  define(p, n, binding);
  emit(p, binding == PROPERTY_GET                 ? ",null,null)"
          : binding != INSTANCE_METHOD || wrapped ? ")"
                                                  : "");
}

static int annotated_members(Tree *n) {
  for (; n; n = n->next) {
    if (is(n, "AnnAssign") ||
        (!function(n) && !is(n, "ClassDef") && annotated_members(n->child))) {
      return 1;
    }
  }
  return 0;
}

/* The class N becomes the value of VARIABLE. Its body is a block of statements that
 * store their names in $nsN. A class body inside a function sees the variables of the
 * function, and methods don't see the names of the body. */
static void class_def(Python *p, Tree *n, const char *variable) {
  const char *name = text(n, "name");
  Tree *bases = field(n, "bases"), *body = field(n, "body");
  Tree *option = field(n, "keywords"), *params = field(n, "type_params");
  /* Decorators are read first and applied last, from the inside out. */
  Tree *decorators = field(n, "decorator_list");
  for (Tree *dec = decorators; dec; dec = more(dec)) {
    emit(p, "const $decorator%zu=", dec->offset);
    expr(p, dec);
    emit(p, ";");
  }
  ScopePy parameters = {0};
  emit(p, "let $cls%zu;{", n->offset);
  if (p->uses_cells && !p->module->library) {
    emit(p, "const $cell___class__=$linkedCell(()=>$cls%zu,$x=>$cls%zu=$x);", n->offset,
         n->offset);
  }
  if (params) {
    type_parameters(p, params, &parameters);
  }
  int generic = params != NULL, several = 0;
  emit(p, "const $bases%zu=[", n->offset);
  for (Tree *base = bases; base; base = more(base)) {
    generic |= is(base, "Subscript");
    several |= base != bases || is(base, "Starred");
    class_base(p, base);
    emit(p, ",");
  }
  emit(p, "]");
  if (option) {
    emit(p, ",$options%zu={", n->offset);
    for (Tree *kw = option; kw; kw = more(kw)) {
      if (*text(kw, "arg")) {
        emit(p, "%s:", text(kw, "arg"));
      } else {
        emit(p, "...$object(");
      }
      class_base(p, field(kw, "value"));
      emit(p, *text(kw, "arg") ? "," : "),");
    }
    emit(p, "}");
  }
  if (p->prepares_classes && (bases || option)) {
    emit(p, ",$ns%zu=$classNamespace('%s',$bases%zu,", n->offset, name, n->offset);
    if (option) {
      emit(p, "$options%zu", n->offset);
    } else {
      emit(p, "{}");
    }
    emit(p, ");");
  } else {
    emit(p, ",$ns%zu=Object.create(null);", n->offset);
  }
  char members_name[32];
  snprintf(members_name, sizeof members_name, "$ns%zu.", n->offset);
  const char *outer_name = p->outer_name;
  if (p->uses_names || outer_name) {
    emit(p, "%s__qualname__='%s';", members_name, qualified(p, name, ""));
  }
  if (*p->module->name) {
    emit(p, "%s__module__='%s';", members_name, p->module->name);
  }
  if (p->names_special) {
    emit(p, "%s__doc__=", members_name);
    documentation_text(p, n);
    emit(p, ";");
  }
  if (p->uses_annotations || annotated_members(body)) {
    emit(p, "%s__annotations__=new Map();", members_name);
  }
  p->outer_name = qualified(p, name, ".");
  ScopePy members = {.parent = p->scope, .class_name = members_name};
  p->scope = &members;
  for (Tree *part = body; part; part = more(part)) {
    collect(p, part);
  }
  unsigned loop = p->loop;
  p->loop = 0;
  if (p->checks_recursion && !p->module->library) {
    emit(p, "$recursion.enter();try{");
  }
  block(p, body);
  if (p->checks_recursion && !p->module->library) {
    emit(p, "}finally{$recursion.depth--;}");
  }
  p->loop = loop;
  p->scope = members.parent;
  p->outer_name = outer_name;
  emit(p, "$cls%zu=", n->offset);
  if (generic) {
    emit(p, "$lib__typing.$generic(");
  }
  emit(p, "$makeClass('%s',$bases%zu%s,$ns%zu", name, n->offset,
       generic ? ".slice()" : "", n->offset);
  if (option) {
    emit(p, ",$options%zu", n->offset);
  } else if (several) {
    emit(p, ",undefined");
  }
  emit(p, several ? ",$mergeBases)" : ")");
  if (generic) {
    emit(p, ",$bases%zu,%s)", n->offset, params ? "$params" : "$tuple([])");
  }
  emit(p, ";}");
  if (params) {
    p->scope = parameters.parent;
  }
  emit(p, "%s=", variable);
  for (Tree *dec = decorators; dec; dec = more(dec)) {
    emit(p, "$decorator%zu(", dec->offset);
  }
  emit(p, "$cls%zu", n->offset);
  for (Tree *dec = decorators; dec; dec = more(dec)) {
    emit(p, ")");
  }
  emit(p, ";");
}

static void with_statement(Python *p, Tree *n, Tree *item) {
  if (!item) {
    block(p, field(n, "body"));
    return;
  }
  unsigned id = ++p->serial;
  int async = is(n, "AsyncWith");
  const char *wait = async ? wait_operator(p) : "";
  /* Resolve both methods before entering. An entry failure must not invoke
   * this manager's exit, and rebinding it in the body must have no effect. */
  emit(p, "{const $ctx%u=$contextMethods(", id);
  expr(p, field(item, "context_expr"));
  emit(p, ",%s);const $tmp%u=%s$ctx%u.enter();let $normal%u=true;try{",
       async ? "true" : "false", id, wait, id, id);
  if (field(item, "optional_vars")) {
    assign(p, field(item, "optional_vars"), id);
  }
  with_statement(p, n, more(item));
  emit(p,
       "}catch($withError%u){$normal%u=false;const $saved%u=$errors.handled;"
       "$errors.handled=$withError%u=$chain($withError%u);"
       "try{if(!$bool(%s$ctx%u.exit($pythonType($"
       "withError%u),"
       "$withError%u,$withError%u.__traceback__??null)))throw "
       "$withError%u;}catch($exitError%u){"
       "throw $chain($exitError%u);}finally{$errors.handled=$saved%u;}}"
       "finally{if($normal%u)%s$ctx%u.exit(null,null,null);}}",
       id, id, id, id, id, wait, id, id, id, id, id, id, id, id, id, wait, id);
}

/* The linked exception registry is shared by Python modules. Save its dynamic
 * handler state across nested calls and restore it on every control transfer.
 * Generator lowering lifts catch bindings into its frame, so each synthetic
 * binding needs a distinct name even when its source scopes do not overlap. */
static void try_statement(Python *p, Tree *n, unsigned id) {
  Tree *handlers = field(n, "handlers"), *final = field(n, "finalbody");
  Tree *otherwise = field(n, "orelse");
  int star = is(n, "TryStar");
  if (final) {
    emit(p, "{const $before%u=$errors.handled;try{", id);
  }
  if (handlers) {
    if (otherwise) {
      emit(p, "let $ok%u=false;", id);
    }
    emit(p, "try{");
    p->trying++;
  }
  block(p, field(n, "body"));
  p->trying -= handlers != NULL;
  if (handlers) {
    if (otherwise) {
      emit(p, "$ok%u=true;", id);
    }
    emit(p,
         "}catch($error%u){const $saved%u=$errors.handled;"
         "$errors.handled=$error%u=$chain($error%u);try{",
         id, id, id, id);
    if (star) {
      emit(p, "let $pending=$error%u.exceptions||[$error%u];", id, id);
    }
    for (Tree *h = handlers; h; h = more(h)) {
      if (star) {
        emit(p, "{const $part=$pending.filter($e=>$matches($e,");
      } else {
        emit(p, "if($matches($error%u,", id);
      }
      expr(p, field(h, "type"));
      if (star) {
        emit(p,
             "));$pending=$pending.filter($e=>!$part.includes($e));if($part.length){"
             "$errors.handled=$ExceptionGroup($error%u.message,$part);",
             id);
      } else {
        emit(p, ")){");
      }
      if (field(h, "name")) {
        emit(p, "%s=$errors.handled;", slot(p, text(h, "name")));
      }
      block(p, field(h, "body"));
      if (field(h, "name")) {
        emit(p, "%s=undefined;", slot(p, text(h, "name")));
      }
      emit(p, star ? "}}" : "}else ");
    }
    emit(p,
         star ? "if($pending.length)throw $ExceptionGroup($error%u.message,$pending);"
              : "throw $error%u;",
         id);
    emit(p,
         "}catch($handlerRaised%u){throw "
         "$chain($handlerRaised%u);}finally{$errors.handled=$saved%u;}}",
         id, id, id);
    if (otherwise) {
      emit(p, "if($ok%u){", id);
      block(p, otherwise);
      emit(p, "}");
    }
  }
  if (final) {
    emit(p,
         "}catch($escaping%u){$errors.handled=$chain($escaping%u);throw $escaping%u;}"
         "finally{try{",
         id, id, id);
    block(p, final);
    emit(p,
         "}catch($finalRaised%u){throw "
         "$chain($finalRaised%u);}finally{$errors.handled=$before%u;}}}",
         id, id, id);
  }
}

static void pattern(Python *p, Tree *n, const char *subject) {
  if (is(n, "MatchSingleton") || is(n, "MatchValue")) {
    emit(p, "$compare('==',%s,", subject);
    expr(p, is(n, "MatchSingleton") ? n : field(n, "value"));
    emit(p, ")");
  } else if (is(n, "MatchAs") || is(n, "MatchStar")) {
    emit(p, "(");
    if (field(n, "pattern")) {
      pattern(p, field(n, "pattern"), subject);
      emit(p, "&&");
    }
    if (field(n, "name")) {
      emit(p, "((%s=%s),true)", slot(p, text(n, "name")), subject);
    } else {
      emit(p, "true");
    }
    emit(p, ")");
  } else if (is(n, "MatchOr")) {
    emit(p, "(");
    for (Tree *a = field(n, "patterns"); a; a = more(a)) {
      pattern(p, a, subject);
      if (more(a)) {
        emit(p, "||");
      }
    }
    emit(p, ")");
  } else if (is(n, "MatchClass")) {
    Tree *parts = field(n, "patterns"), *keywords = field(n, "kwd_patterns");
    emit(p, "(($s)=>{const $values=$classPattern($s,");
    expr(p, field(n, "cls"));
    emit(p, ",%d,[", count(parts));
    for (Tree *attr = field(n, "kwd_attrs"); attr; attr = more(attr)) {
      emit(p, "'%s',", attr->text);
    }
    emit(p, "]);if(!$values)return false;");
    int index = 0;
    for (int group = 0; group < 2; group++) {
      for (Tree *v = group ? keywords : parts; v; v = more(v)) {
        emit(p, "{const $part=$values[%d];if(!", index++);
        pattern(p, v, "$part");
        emit(p, ")return false;}");
      }
    }
    emit(p, "return true;})(%s)", subject);
  } else if (is(n, "MatchSequence") || is(n, "MatchMapping")) {
    Tree *parts = field(n, "patterns"), *keys = field(n, "keys"),
         *rest = field(n, "rest");
    int total = count(parts), star = 0;
    for (Tree *v = parts; v; v = more(v)) {
      if (is(v, "MatchStar")) {
        star = 1;
      }
    }
    emit(p, "(($s)=>{");
    if (is(n, "MatchSequence")) {
      emit(p, "if(!Array.isArray($s)||$s.length%s%d)return false;",
           star ? "<" : "!==", total - star);
    }
    if (is(n, "MatchMapping")) {
      emit(p, "if(!($s instanceof Map))return false;");
      if (rest) {
        emit(p, "const $rest=$method($s,'copy');");
      }
    }
    int index = 0, after = 0;
    for (Tree *v = parts; v; v = more(v), index++) {
      emit(p, "{");
      if (keys) {
        emit(p, "const $k=");
        expr(p, keys);
        emit(p,
             ";const $missing={};const "
             "$part=$method($s,'get',$k,$missing);if($part===$missing)return false;");
        if (rest) {
          emit(p, "$remove($rest,$k);");
        }
        keys = more(keys);
      } else if (is(v, "MatchStar")) {
        emit(p, "const $part=$s.slice(%d,$s.length-%d);", index, total - index - 1);
        after = 1;
      } else if (after) {
        emit(p, "const $part=$s[$s.length-%d];", total - index);
      } else {
        emit(p, "const $part=$s[%d];", index);
      }
      emit(p, "if(!");
      pattern(p, v, "$part");
      emit(p, ")return false;}");
    }
    if (rest) {
      emit(p, "%s=$rest;", slot(p, text(n, "rest")));
    }
    emit(p, "return true;})(%s)", subject);
  } else {
    unsupported(p, n, "match pattern");
  }
}

static const char *stdlib_module(const char *module) {
  static const struct {
    const char *name, *file;
  } entries[] = {
      {"asyncio", "python/asyncio.c"},
      {"_asyncio", "python/asyncio.c"},
      {"queue", "python-collections/queue.c"},
      {"_queue", "python-collections/simple_queue.c"},
      {"codecs", "python-codecs/codecs.c"},
      {"_codecs", "python-codecs/codecs.c"},
      {"encodings", "python-codecs/encodings.c"},
      {"contextvars", "python-contextvars/contextvars.c"},
      {"_contextvars", "python-contextvars/contextvars.c"},
      {"io", "python-io/io.c"},
      {"_io", "python-io/io.c"},
      {"_pyio", "python-io/pyio.c"},
      {"_stat", "python-pathlib/stat.c"},
      {"calendar", "python-datetime/calendar.c"},
      {"stat", "python-pathlib/stat.c"},
      {"html", "python-html/html.c"},
      {"_compat_pickle", "python/compat_pickle.c"},
      {"_opcode_metadata", "python/opcode_metadata.c"},
      {"_opcode", "python/opcode.c"},
      {"keyword", "python-keyword/keyword.c"},
      {"colorsys", "python-colorsys/colorsys.c"},
      {"fnmatch", "python-pathlib/fnmatch.c"},
      {"shlex", "python-shlex/shlex.c"},
      {"_string", "python-string/formatter.c"},
      {"_json", "python/json_strings.c"},
      {"textwrap", "python-string/textwrap.c"},
      {"genericpath", "python-pathlib/genericpath.c"},
      {"_bisect", "python-collections/bisect.c"},
      {"_csv", "python-csv/csv.c"},
      {"_datetime", "python-datetime/datetime.c"},
      {"_functools", "python-itertools/functools.c"},
      {"_heapq", "python-collections/heapq.c"},
      {"_pydatetime", "python-datetime/datetime.c"},
      {"_random", "python-random/random.c"},
      {"_struct", "python-struct/struct.c"},
      {"csv", "python-csv/csv.c"},
      {"zlib", "python-compression/zlib.c"},
      {"gzip", "python-compression/gzip.c"},
      {"_archive_fs", "python/builtin_io.c"},
      {"_bz_core", "python-compression/bzip.c"},
      {"_lz_core", "python-compression/lzma.c"},
      {"binascii", "python-binascii/binascii.c"},
      {"PIL", "pillow/pil.c"},
      {"yaml", "pyyaml/yaml.c"},
      {"pathlib", "python-pathlib/pathlib.c"},
      {"os.path", "python-pathlib/os_path.c"},
      {"posixpath", "python-pathlib/os_path.c"},
      {"heapq", "python-collections/heapq.c"},
      {"bisect", "python-collections/bisect.c"},
      {"datetime", "python-datetime/datetime.c"},
      {"dateutil", "python-datetime/datetime.c"},
      {"dateutil.relativedelta", "python-datetime/datetime.c"},
      {"dateutil.parser", "python-datetime/datetime.c"},
      {"dateutil.easter", "python-datetime/datetime.c"},
      {"dateutil.tz", "python-datetime/datetime.c"},
      {"dateutil.rrule", "python-datetime/datetime.c"},
      {"dateutil.utils", "python-datetime/datetime.c"},
      {"dateutil.zoneinfo", "python-datetime/datetime.c"},
      {"pendulum", "python-datetime/datetime.c"},
      {"zoneinfo", "python-datetime/zoneinfo.c"},
      {"_zoneinfo", "python-datetime/zoneinfo.c"},
      {"struct", "python-struct/struct.c"},
      {"base64", "python-binascii/base64.c"},
      {"random", "python-random/random.c"},
      {"statistics", "python-statistics/statistics.c"},
      {"requests", "requests/requests.c"},
      {"_urllib_parse", "python-urllib/urllib_parse.c"},
      {"numpy", "numpy/numpy.c"},
      {"numpy.linalg", "numpy/numpy_linalg.c"},
      {"itertools", "python-itertools/itertools.c"},
      {"functools", "python-itertools/functools.c"},
      {"argparse", "python-argparse/argparse.c"},
      {"tkinter", "tkinter/tkinter.c"},
      {"tkinter.ttk", "tkinter/tkinter_ttk.c"},
      {"tkinter.messagebox", "tkinter/tkinter_messagebox.c"},
      {"hashlib", "python/hashlib.c"},
      {"_sha3", "python/sha3.c"},
      {"mimetypes", "python/mimetypes.c"},
      {"_blake2", "python/blake2.c"},
      {"hmac", "python/hmac.c"},
      {"secrets", "python-random/secrets.c"},
      {"os", "python/os.c"},
  };

  for (size_t i = 0; i < sizeof entries / sizeof *entries; i++) {
    if (!strcmp(module, entries[i].name)) {
      return entries[i].file;
    }
  }
  return NULL;
}

/* The file path of a dotted module name. */
static const char *module_path(Python *p, const char *module) {
  char *path = source_text(p->arena, module, strlen(module));
  for (char *c = path; *c; c++) {
    if (*c == '.') {
      *c = '/';
    }
  }
  return path;
}

/* A local module may be a Python source or a portable C99 entry. Resolve
 * the suffix before linking, so an error in a Python file always belongs
 * to that file and cannot redirect the import to a different language. */
static const char *local_module_suffix(Python *p, const char *module) {
  const char *path = p->source->path;
  const char *slash = strrchr(path, '/');
  size_t prefix = slash ? (size_t)(slash + 1 - path) : 0;
  size_t length = strlen(module);
  char *candidate = source_alloc(p->arena, prefix + length + 4);
  memcpy(candidate, path, prefix);
  memcpy(candidate + prefix, module, length);
  char *suffix = candidate + prefix + length;
  HostFileInfo info;
  strcpy(suffix, ".py");
  if (!host_stat(candidate, 1, &info)) {
    return ".py";
  }
  strcpy(suffix, ".c");
  return !host_stat(candidate, 1, &info) && info.kind == HOST_FILE ? ".c" : ".py";
}

static void token_constants(Python *p, const char *const *names) {
  /* The order of exact operators is observable when iterating the dict. */
  static const struct {
    const char *op, *name;
  } exact[] = {
      {"!", "EXCLAMATION"},
      {"!=", "NOTEQUAL"},
      {"%", "PERCENT"},
      {"%=", "PERCENTEQUAL"},
      {"&", "AMPER"},
      {"&=", "AMPEREQUAL"},
      {"(", "LPAR"},
      {")", "RPAR"},
      {"*", "STAR"},
      {"**", "DOUBLESTAR"},
      {"**=", "DOUBLESTAREQUAL"},
      {"*=", "STAREQUAL"},
      {"+", "PLUS"},
      {"+=", "PLUSEQUAL"},
      {",", "COMMA"},
      {"-", "MINUS"},
      {"-=", "MINEQUAL"},
      {"->", "RARROW"},
      {".", "DOT"},
      {"...", "ELLIPSIS"},
      {"/", "SLASH"},
      {"//", "DOUBLESLASH"},
      {"//=", "DOUBLESLASHEQUAL"},
      {"/=", "SLASHEQUAL"},
      {":", "COLON"},
      {":=", "COLONEQUAL"},
      {";", "SEMI"},
      {"<", "LESS"},
      {"<<", "LEFTSHIFT"},
      {"<<=", "LEFTSHIFTEQUAL"},
      {"<=", "LESSEQUAL"},
      {"=", "EQUAL"},
      {"==", "EQEQUAL"},
      {">", "GREATER"},
      {">=", "GREATEREQUAL"},
      {">>", "RIGHTSHIFT"},
      {">>=", "RIGHTSHIFTEQUAL"},
      {"@", "AT"},
      {"@=", "ATEQUAL"},
      {"[", "LSQB"},
      {"]", "RSQB"},
      {"^", "CIRCUMFLEX"},
      {"^=", "CIRCUMFLEXEQUAL"},
      {"{", "LBRACE"},
      {"|", "VBAR"},
      {"|=", "VBAREQUAL"},
      {"}", "RBRACE"},
      {"~", "TILDE"},
  };

  int number = 0;
  while (*names && strcmp(*names, "ENDMARKER")) {
    names++;
  }
  for (; *names; names++, number++) {
    int code = !strcmp(*names, "NT_OFFSET") ? 256 : number;
    emit(p, "$lib_token.%s=%d;$lib_token.tok_name.set(%d,'%s');\n", *names, code, code,
         *names);
  }
  for (size_t i = 0; i < sizeof exact / sizeof *exact; i++) {
    emit(p, "$lib_token.EXACT_TOKEN_TYPES.set('%s',$lib_token.%s);\n", exact[i].op,
         exact[i].name);
  }
}

static void module_metadata(Python *p, const char *module, const char *const *names) {
  /* These modules export their public names implicitly, without __all__. */
  if (!strcmp(module, "errno")) {
    emit(p, "$lib_errno.__name__='errno';\n");
    for (size_t i = 0; i < sizeof errno_values / sizeof *errno_values; i++) {
      const char *name = names[i + 1];
      int value = errno_values[i];
      emit(p, "$lib_errno.%s=%d;$lib_errno.errorcode.set(%d,'%s');\n", name, value,
           value, name);
    }
    return;
  }
  if (!strcmp(module, "stat") || !strcmp(module, "_stat") ||
      !strcmp(module, "_elementtree") || !strcmp(module, "pyexpat") ||
      !strcmp(module, "_md5") || !strcmp(module, "_sha1") || !strcmp(module, "_sha2") ||
      !strcmp(module, "_hashlib") || !strcmp(module, "_sha3") ||
      !strcmp(module, "_blake2") || !strcmp(module, "hmac") ||
      !strcmp(module, "uuid") || !strcmp(module, "_tokenize") ||
      !strcmp(module, "_pickle") || !strcmp(module, "decimal") ||
      !strcmp(module, "_decimal") || !strcmp(module, "time") ||
      !strcmp(module, "_strptime") || !strcmp(module, "array") ||
      !strcmp(module, "cmath") || !strcmp(module, "nturl2path") ||
      !strcmp(module, "abc") || !strcmp(module, "ipaddress") ||
      !strcmp(module, "_abc") || !strcmp(module, "_py_abc") ||
      !strcmp(module, "_statistics") || !strcmp(module, "_typing") ||
      !strcmp(module, "_opcode") || !strcmp(module, "sys") ||
      !strcmp(module, "_warnings") || !strcmp(module, "importlib")) {
    emit(p, "$lib_%s.__name__='%s';\n", module, module);
    return;
  }
  const char *public_name =
      !strcmp(module, "_collections_abc") ? "collections.abc" : module;
  emit(p, "$lib_%s.__name__='%s';$lib_%s.__all__=[", module, public_name, module);
  for (size_t i = 0; names[i]; i++) {
    emit(p, "%s'%s'", i ? "," : "", names[i]);
  }
  emit(p, "];\n");
  if (!strcmp(module, "hashlib") || !strcmp(module, "configparser") ||
      !strcmp(module, "tomllib")) {
    emit(p, "$lib_%s.__all__.$tuple=true;\n", module);
  }
  if (!strcmp(module, "token")) {
    token_constants(p, names);
  }
}

/* The helper that adapts a C library to Python: some take the class of Python's floats,
 * itertools takes Python's `+`. All others already have their final form (NULL). */
static const char *library_adapter(const char *file) {
  return !strcmp(file, "python-datetime/datetime.c") ||
                 !strcmp(file, "python-random/random.c") ||
                 !strcmp(file, "python-random/secrets.c") ||
                 !strcmp(file, "python-statistics/statistics.c") ||
                 !strcmp(file, "python-struct/struct.c")
             ? "$numericModule"
         : !strcmp(file, "python-csv/csv.c") || !strcmp(file, "python/os.c") ||
                 !strcmp(file, "python-datetime/zoneinfo.c")
             ? "$floatModule"
         : !strcmp(file, "python-codecs/codecs.c")       ? "$codecsModule"
         : !strcmp(file, "python-itertools/itertools.c") ? "$plusModule"
         : !strcmp(file, "python-itertools/functools.c") ? "$functoolsModule"
         : !strcmp(file, "numpy/numpy.c") || !strcmp(file, "numpy/numpy_linalg.c")
             ? "$arrayModule"
             : NULL;
}

/* Keep a single Python namespace per linked C library. All import forms
 * share the exported functions and the mutable public name list. */
static void link_library(Python *p, const char *module, const char *file,
                         const char *const *names) {
  for (Binding *b = p->libraries; b; b = b->next) {
    if (!strcmp(b->name, module)) {
      return;
    }
  }
  const char *root =
      p->compiler_root && *p->compiler_root ? p->compiler_root : getenv("ZIRAN_ROOT");
  if (!root || !*root) {
    source_error(p->source, 0, "Python stdlib import requires ZIRAN_ROOT: %s", module);
  }
  Binding *b = source_alloc(p->arena, sizeof *b);
  b->name = module;
  b->next = p->libraries;
  p->libraries = b;
  if (!strcmp(module, "_zoneinfo")) {
    // Both import paths expose one constructor with one Python zone cache.
    link_library(p, "zoneinfo", file, NULL);
    emit(p->imports,
         "const "
         "$lib__zoneinfo={ZoneInfo:$lib_zoneinfo.ZoneInfo,__name__:'_zoneinfo'};\n");
    return;
  }
  emit(p->imports, "import * as $c_%s from '%s/modules/%s';\n", module, root, file);
  if (!strcmp(module, "_stat")) {
    /* The shared entry includes stat.py constants absent from the accelerator. */
    emit(p->imports, "const $lib_%s={", module);
    for (size_t i = 0; names[i]; i++) {
      emit(p->imports, "%s:$c_%s.%s,", names[i], module, names[i]);
    }
    emit(p->imports, "};\n");
    module_metadata(p->imports, module, names);
    return;
  }
  const char *adapter = library_adapter(file);
  emit(p->imports, "const $lib_%s={...%s($c_%s)", module, adapter ? adapter : "",
       module);
  if (!strcmp(module, "os")) {
    emit(p->imports, ",path:$lib_posixpath");
  }
  if (!strcmp(module, "functools")) {
    emit(p->imports, ",get partial(){return $functools_partial;}");
  }
  if (!strcmp(module, "hashlib") || !strcmp(module, "hmac")) {
    emit(p->imports, ",new:$c_%s.create", module);
  }
  if (!strcmp(module, "colorsys")) {
    emit(p->imports, ",ONE_THIRD:1/3,ONE_SIXTH:1/6,TWO_THIRD:2/3");
  }
  emit(p->imports, "};\n");
  if (!strcmp(module, "os")) {
    emit(p->imports, "$osRecords($lib_os);$lib_os.supports_bytes_environ=true;\n");
    if (p->all_members || listed(p->members->buffer, "environ") ||
        listed(p->members->buffer, "environb")) {
      p->uses_environment = 1;
      emit(p->imports, "import {valueService as $processService} from 'ziran';\n");
    }
  }
  if (names) {
    module_metadata(p->imports, module, names);
  } else {
    emit(p->imports, "$lib_%s.__name__='%s';\n", module, module);
  }
  if (!strcmp(module, "mimetypes")) {
    emit(p->imports, "$lib_mimetypes._attach($lib_mimetypes);\n");
  }
}

/* Read only the requested interpreter metadata, independently of cached syntax. */
static void link_startup(Python *p, Tree *profile, const char *name) {
  if (strcmp(name, "flags")) {
    Tree *item = field(profile, name);
    if (item) {
      emit(p->imports, "%s:%s,", name, item->text);
    }
    return;
  }
  emit(p->imports, "flags:$sys_flags({");
  for (Tree *item = profile->child; item; item = item->next) {
    if (!strncmp(item->field, "flag_", 5) && strcmp(item->field, "flag_gil")) {
      emit(p->imports, "%s:%s,", item->field + 5, item->text);
    }
  }
  Tree *gil = field(profile, "flag_gil");
  emit(p->imports, "},%s),", gil ? gil->text : "undefined");
}

/* Makes a module of the members that the program names. */
static void link_members(Python *p, const char *module, const char *const *names) {
  for (Binding *b = p->libraries; b; b = b->next) {
    if (!strcmp(b->name, module)) {
      return;
    }
  }
  Binding *b = source_alloc(p->arena, sizeof *b);
  b->name = module;
  b->next = p->libraries;
  p->libraries = b;
  int is_sys = !strcmp(module, "sys"), is_collections = strstr(module, "coll") != NULL;
  int is_typing = !strcmp(module, "typing"), is_types = !strcmp(module, "types");
  Tree *startup = NULL, *module_names = NULL;
  emit(p->imports, "const $lib_%s={", module);
  for (size_t i = 0; names[i]; i++) {
    char special[32];
    size_t length = strcspn(names[i], "_");
    snprintf(special, sizeof special, "__%.*s__", (int)length, names[i]);
    int plain = p->all_members || (is_sys && (p->public_imports & IMPORT_SYS_OWNERS)) ||
                listed(p->members->buffer, names[i]);
    if (is_sys && plain &&
        listed(" abiflags api_version dont_write_bytecode flags platlibdir "
               "pycache_prefix ",
               names[i])) {
      if (!startup) {
        startup = parse_request(p, PY_STARTUP);
      }
      link_startup(p, startup, names[i]);
    } else if (is_sys && plain &&
               listed(" builtin_module_names stdlib_module_names ", names[i])) {
      /* The isolated grammar interpreter supplies the versioned name inventory.
       * Do not load it for ordinary startup fields or count it as linked code. */
      if (!module_names) {
        module_names = parse_request(p, PY_MODULE_NAMES);
      }
      const char *values = field(module_names, names[i])->text;
      if (!strcmp(names[i], "builtin_module_names")) {
        emit(p->imports, "builtin_module_names:$tuple(%s),", values);
      } else {
        /* Frozensets need the dictionary adapter, initialized after imports. */
        emit(p->imports,
             "get stdlib_module_names(){"
             "if($stdlibNames===undefined)$stdlibNames=$frozenset(%s);"
             "return $stdlibNames;},"
             "set stdlib_module_names(value){$stdlibNames=value;},",
             values);
      }
    } else if (is_sys && plain && !strcmp(names[i], "stdout")) {
      emit(p->imports, "get stdout(){return $sys_stdout();},"
                       "set stdout(stream){$sys_stdout.set(stream);},");
    } else if (is_sys && plain && !strcmp(names[i], "__stdin__")) {
      emit(p->imports, "get __stdin__(){return $sys___stdin__();},");
    } else if (is_sys && plain && !strcmp(names[i], "stdin")) {
      emit(p->imports, "get stdin(){return $sys_stdin();},"
                       "set stdin(stream){$sys_stdin.$redirect=stream;},");
    } else if (is_sys && plain && !strcmp(names[i], "stderr")) {
      emit(p->imports, "get stderr(){return $sys_stderr();},"
                       "set stderr(stream){$sys_stderr.$redirect=stream;},");
    } else if (is_sys && plain && !strcmp(names[i], "argv")) {
      emit(p->imports, "argv:['%s'],", short_path(p, p->modules->path));
    } else if (is_sys && plain && !strcmp(names[i], "modules")) {
      emit(p->imports, "get modules(){return $sys_modules();},");
    } else if (plain) {
      emit(p->imports,
           is_sys           ? "%s:$sys_%s(),"
           : is_collections ? "get %s(){return $collections_%s;},"
           : is_typing      ? "get %s(){return $typing_%s;},"
           : is_types       ? "get %s(){return $types_%s;},"
                            : "%s:$operator_%s,",
           names[i], names[i]);
    }
    if (!is_sys && !is_collections && !is_typing && !is_types &&
        (p->all_members || listed(p->members->buffer, special))) {
      emit(p->imports, "%s:$operator_%s,", special, names[i]);
    }
  }
  if (is_collections && listed(p->members->buffer, "abc")) {
    emit(p->imports, "get abc(){return $collections_abc;},");
  }
  emit(p->imports, "};\n");
  if (module_names) {
    emit(p->imports, "let $stdlibNames;\n");
  }
  module_metadata(p->imports, module, names);
}

/* Attach dependencies once, before the first module body executes. The same
 * linked objects back direct imports, from-imports and reads through the owner. */
static void link_public_imports(Python *p) {
  unsigned owners = p->public_imports;
  PyModule *archive = find_module(p, "_shutil_archive");
  if (archive && archive->library) {
    owners |= IMPORT_SHUTIL;
  }
  /* sys is present at startup. A dynamic import can request it even when
   * there is no import statement to link its namespace. */
  if (p->finds_modules) {
    read_dotted(p, "sys");
    p->imports_sys = 1;
  }
  if ((owners & IMPORT_SYS_OWNERS) || p->finds_modules) {
    link_members(p, "sys", library_exports("sys"));
  }
  if (owners & IMPORT_ENCODINGS) {
    link_library(p, "encodings", stdlib_module("encodings"), NULL);
    link_library(p, "codecs", stdlib_module("codecs"), NULL);
    emit(p, "$lib_encodings.codecs=$lib_codecs;$lib_encodings.sys=$lib_sys;\n");
  }
  if (owners & IMPORT_IPADDRESS) {
    link_library(p, "functools", stdlib_module("functools"), NULL);
    emit(p, "$lib_ipaddress.functools=$lib_functools;\n");
  }
  if (owners & (IMPORT_UUID | IMPORT_SHUTIL | IMPORT_TARFILE)) {
    link_library(p, "posixpath", stdlib_module("posixpath"), NULL);
    link_library(p, "os", stdlib_module("os"), NULL);
  }
  if (owners & IMPORT_SHUTIL) {
    module_metadata(p, "errno", library_exports("errno"));
    emit(p, "$lib_shutil.os=$lib_os;$lib_shutil.errno=$lib_errno;\n");
    /* Import once, in the caller's module graph. The registries, warnings,
     * audit hooks and tar filters must be shared with ordinary imports. */
    if (archive && archive->library) {
      static const char *const members[] = {"make_archive",
                                            "get_archive_formats",
                                            "register_archive_format",
                                            "unregister_archive_format",
                                            "get_unpack_formats",
                                            "register_unpack_format",
                                            "unregister_unpack_format",
                                            "unpack_archive",
                                            "ReadError",
                                            "RegistryError",
                                            NULL};
      emit(p,
           "let $shutilReady=false;function $shutilModule(){if(!$shutilReady){"
           "const a=$import($module%u);",
           archive->id);
      for (size_t i = 0; members[i]; i++) {
        emit(p, "$lib_shutil.%s=a.%s;a.%s.__module__='shutil';", members[i], members[i],
             members[i]);
      }
      emit(p, "$shutilReady=true;}return $lib_shutil;}\n");
    }
  }
  if (owners & IMPORT_UUID) {
    emit(p, "$lib_uuid.os=$lib_os;$lib_uuid.sys=$lib_sys;\n");
  }
  if (owners & (IMPORT_XML | IMPORT_XMLRPC)) {
    emit(p, "$expatModule.sys=$lib_sys;\n");
  }
  if (owners & IMPORT_XMLRPC) {
    link_library(p, "base64", stdlib_module("base64"), NULL);
    emit(p, "$lib_xmlrpc.client.base64=$lib_base64;"
            "$lib_xmlrpc.client.errno=$lib_errno;"
            "$lib_xmlrpc.client.expat=$expatModule;"
            "$lib_xmlrpc.client.sys=$lib_sys;"
            "$lib_xmlrpc.client.time=$lib_time;\n");
  }
}

/* Direct calls on an unaliased module cannot need instance descriptors. Stop
 * at any escape, rebinding, second import or scope with separate bindings. */
static int module_uses(Python *p, Tree *n, Tree *parent, Tree *outer, Tree *import,
                       const char *root, const char *part, Binding **members,
                       int mark) {
  for (; n; n = n->next) {
    if (n == import) {
      continue;
    }
    if (function(n) || is(n, "ClassDef") || is(n, "Lambda") || is(n, "Import") ||
        is(n, "ImportFrom") || is(n, "ExceptHandler") || is(n, "Match") ||
        is(n, "comprehension")) {
      return 0;
    }
    if (is(n, "Name")) {
      const char *name = text(n, "id");
      if (listed(" globals locals vars eval exec __import__ ", name)) {
        return 0;
      }
      if (!strcmp(name, root)) {
        if (!is(parent, "Attribute") || field(parent, "value") != n) {
          return 0;
        }
        Tree *member = parent;
        if (part) {
          if (strcmp(text(parent, "attr"), part) || !is(outer, "Attribute") ||
              field(outer, "value") != parent) {
            return 0;
          }
          member = outer;
        }
        if (!is(field(member, "ctx"), "Load")) {
          return 0;
        }
        const char *attr = text(member, "attr");
        if (attr[0] == '_' || !strcmp(attr, "constructor")) {
          return 0;
        }
        if (mark) {
          if (!part && is(outer, "Call") && field(outer, "func") == member) {
            member->module_call = 1;
          }
        } else {
          Binding *b = *members;
          while (b && strcmp(b->name, attr)) {
            b = b->next;
          }
          if (!b) {
            b = source_alloc(p->arena, sizeof *b);
            b->name = attr;
            b->next = *members;
            *members = b;
          }
        }
      }
    }
    if (!module_uses(p, n->child, n, parent, import, root, part, members, mark)) {
      return 0;
    }
  }
  return 1;
}

static Binding *static_members(Python *p, Tree *n, const char *name) {
  if (!p->directory || p->modules->next || p->module->body != n ||
      more(field(n, "names")) || p->finds_modules || p->uses_namespace) {
    return NULL;
  }
  const char *dot = strchr(name, '.');
  const char *root = dot ? source_text(p->arena, name, (size_t)(dot - name)) : name;
  const char *part = dot ? dot + 1 : NULL;
  Binding *members = NULL;
  if (!module_uses(p, n, NULL, NULL, n, root, part, &members, 0)) {
    return NULL;
  }
  module_uses(p, n, NULL, NULL, n, root, part, &members, 1);
  return members;
}

/* The predicate must see the same inspect marker and functools.partial type
 * as the calling program. Link the selector and policy code separately so a
 * predicate alone does not pull in socket or descriptor handling. */
static PyModule *asyncio_support(Python *p, const char *name) {
  PyModule *module = read_module(p, name);
  if (!module || !module->library) {
    source_error(p->source, 0, "Python: cannot load %s", name);
  }
  for (PyModule *m = module; m; m = m->next) {
    declare_module(p, m);
  }
  return module;
}

static void link_asyncio(Python *p) {
  PyModule *events = p->asyncio_events ? asyncio_support(p, "_asyncio_events") : NULL;
  PyModule *checks =
      p->asyncio_predicates ? asyncio_support(p, "_asyncio_coroutines") : NULL;
  link_library(p, "asyncio",
               p->asyncio_sync ? "python/asyncio_sync.py" : "python/asyncio.c", NULL);
  emit(p, "let $asyncio;function $asyncioModule(){if(!$asyncio){");
  if (events) {
    emit(p, "const e=$import($module%u);", events->id);
  }
  if (checks) {
    emit(p, "const c=$import($module%u);", checks->id);
  }
  emit(p, "$asyncio={...$lib_asyncio");
  if (events) {
    emit(p, ",get_running_loop:e.get_running_loop");
    for (size_t i = 0; loop_exports[i]; i++) {
      emit(p, ",%s:e.%s", loop_exports[i], loop_exports[i]);
    }
  }
  if (checks) {
    emit(p, ",coroutines:c,iscoroutinefunction:c.iscoroutinefunction");
  }
  emit(p, "};}return $asyncio;}\n");
}

static void import_module(Python *p, Tree *n, unsigned id) {
  int from = is(n, "ImportFrom");
  if (from && program_import(p, n, text(n, "module"))) {
    import_program(p, n, NULL);
    return;
  }
  for (Tree *a = field(n, "names"); a; a = more(a)) {
    const char *module = from ? text(n, "module") : text(a, "name");
    const char *asname = field(a, "asname") ? text(a, "asname") : NULL;
    const char *name = asname ? asname : text(a, "name");
    if (!from && program_import(p, n, module)) {
      import_program(p, n, a);
      continue;
    }
    if (only_annotates(p, n, module, name)) {
      continue;
    }
    if (from && !strcmp(module, "xml") && !strcmp(text(a, "name"), "sax") &&
        p->directory) {
      PyModule *sax = run_modules(p, n, "xml.sax");
      if (sax) {
        emit(p, "%s=$module%u;", slot(p, name), sax->id);
      }
      continue;
    }
    if (p->directory && !strcmp(module, "shutil") &&
        (!from || a == field(n, "names"))) {
      emit(p, "$shutilModule();");
    }
    /* The XML-RPC client exposes the same package objects as ordinary imports.
     * Initialize them at the first import, after the program modules exist. */
    if (p->directory && listed(" xmlrpc xmlrpc.client ", module) &&
        (!from || a == field(n, "names"))) {
      emit(p, "if ($lib_xmlrpc.client.http === undefined) {");
      PyModule *http = run_modules(p, n, "http");
      PyModule *parse = run_modules(p, n, "urllib.parse");
      if (http && parse) {
        emit(p,
             "$lib_xmlrpc.client.http=$module%u;$lib_xmlrpc.client.urllib=$module%u;",
             http->id, find_module(p, "urllib")->id);
        /* The transport itself imports the packet codec. Publish package
         * references first so this nested import sees the same client. */
        PyModule *transport = run_modules(p, n, "_xmlrpc_transport");
        if (transport) {
          emit(p,
               "$lib_xmlrpc.client.Transport=$module%u.Transport;"
               "$lib_xmlrpc.client.SafeTransport=$module%u.SafeTransport;"
               "$lib_xmlrpc.client.Server=$lib_xmlrpc.client.ServerProxy="
               "$module%u.ServerProxy;",
               transport->id, transport->id, transport->id);
        }
      }
      emit(p, "}");
    }
    /* Loading the Python module installs its filter registry on _warnings.
     * While warnings itself imports the location helpers, do not recurse. */
    if (!strcmp(module, "_warnings") && strcmp(p->module->name, "warnings")) {
      PyModule *warnings = find_module(p, "warnings");
      if (warnings && warnings->library) {
        emit(p, "$import($module%u);", warnings->id);
      }
    }
    if ((p->asyncio_events || p->asyncio_predicates) && !strcmp(module, "asyncio")) {
      emit(p, "%s=%s", slot(p, name),
           !strcmp(p->module->name, "_asyncio_events") ? "$lib_asyncio"
                                                       : "$asyncioModule()");
      if (from) {
        emit(p, ".%s", text(a, "name"));
      }
      emit(p, ";");
      continue;
    }
    if (!strcmp(module, "__future__") && strcmp(name, "*")) {
      emit(p, "%s=$future", slot(p, name));
      if (from) {
        emit(p, ".%s", text(a, "name"));
      }
      emit(p, ";");
      continue;
    }
    if (!strcmp(module, "builtins") && !strcmp(name, "*")) {
      import_all_builtins(p, 1);
      continue;
    }
    if (!strcmp(module, "builtins")) {
      emit(p, "%s=$builtins", slot(p, name));
      if (from) {
        emit(p, ".%s", text(a, "name"));
      }
      emit(p, ";");
      continue;
    }
    /* A bare dotted import binds its package. Aliases and from-imports
       select the requested submodule inside that same package object. */
    const char *dot = strchr(module, '.');
    if (!from && !asname && dot && strcmp(module, "collections.abc") &&
        library_exports(module)) {
      module = name = source_text(p->arena, module, (size_t)(dot - module));
    }
    /* CPython publishes _collections_abc as collections.abc. A dotted
       import without an alias binds the package itself. */
    if (!strcmp(module, "collections.abc")) {
      if (!from && !asname) {
        module = name = "collections";
      } else {
        module = "_collections_abc";
      }
    }
    const char *const *exports = library_exports(module);
    if (!strcmp(module, "dataclasses")) {
      link_library(p, "keyword", stdlib_module("keyword"), library_exports("keyword"));
    }
    if (exports && by_member(module) && !(p->plain_view && !strcmp(module, "types"))) {
      link_members(p, module, exports);
    }
    const char *library = exports ? stdlib_module(module) : NULL;
    if (library) {
      if (!from) {
        static_members(p, n, name);
      }
      link_library(p, module, library, exports);
    }
    if (exports && !strcmp(name, "*")) {
      for (size_t i = 0; exports[i]; i++) {
        emit(p, "%s=$lib_%s.%s;", slot(p, exports[i]), module, exports[i]);
      }
      continue;
    }
    if ((exports || !strcmp(module, "json") || !strcmp(module, "contextlib")) &&
        strcmp(name, "*")) {
      if (from && !strcmp(module, "types") &&
          !strcmp(text(a, "name"), "SimpleNamespace")) {
        emit(p, "%s=%s;", slot(p, name),
             p->plain_view ? "$fields" : "$types_SimpleNamespace");
        continue;
      }
      const char *member = from ? text(a, "name") : "";
      int known = !from || !exports;
      for (size_t i = 0; !known && exports[i]; i++) {
        known = !strcmp(member, exports[i]);
      }
      emit(p, known ? "%s=$lib_%s" : "%s=$imported($lib_%s", slot(p, name), module);
      emit(p, from ? ".%s" : "", member);
      emit(p, known ? ";" : ",'%s','%s');", member, module);
      continue;
    }
    const char *suffix = tk_module(module);
    if (suffix) {
      if (!strcmp(name, "*")) {
        const char *const *names = tk_names(suffix);
        if (!names) {
          unsupported(p, n, "wildcard Tk import");
        }
        for (size_t i = 0; names[i]; ++i) {
          emit(p, "%s=$tkinter%s.%s;", slot(p, names[i]), suffix, names[i]);
        }
      } else {
        if (!from && !asname) {
          name = "tkinter";
        }
        emit(p, "%s=$tkinter%s", slot(p, name), from || asname ? suffix : "");
        if (from) {
          emit(p, ".%s", text(a, "name"));
        }
        emit(p, ";");
      }
      continue;
    }
    if (!strcmp(module, "zoneinfo") && strcmp(name, "*")) {
      link_library(p, module, stdlib_module(module), NULL);
      if (from) {
        const char *member = text(a, "name");
        emit(p, "%s=$imported($lib_zoneinfo.%s,'%s','zoneinfo');", slot(p, name),
             member, member);
      } else {
        emit(p, "%s=$lib_zoneinfo;", slot(p, name));
      }
      continue;
    }
    /* Importing a submodule from its package binds the module itself. */
    if ((!strcmp(module, "os") || !strcmp(module, "posixpath") ||
         !strcmp(module, "os.path")) &&
        strcmp(name, "*")) {
      /* All three import forms must share the path module, even when one
       * import uses only a subset of its methods. */
      link_library(p, "posixpath", stdlib_module("posixpath"), NULL);
      if (!strcmp(module, "os.path")) {
        if (!from && !asname) {
          module = name = "os";
        } else {
          module = "posixpath";
        }
      }
      if (!strcmp(module, "os")) {
        link_library(p, "os", stdlib_module("os"), NULL);
      }
      if (from) {
        const char *member = text(a, "name");
        emit(p, "%s=$imported($lib_%s.%s,'%s','%s');", slot(p, name), module, member,
             member, module);
      } else {
        emit(p, "%s=$lib_%s;", slot(p, name), module);
      }
      continue;
    }
    if (p->public_imports && *module &&
        listed(" base64 codecs encodings functools ", module) && strcmp(name, "*")) {
      Binding *b = p->libraries;
      while (b && strcmp(b->name, module)) {
        b = b->next;
      }
      if (b) {
        emit(p, "%s=$lib_%s", slot(p, name), module);
        if (from) {
          emit(p, ".%s", text(a, "name"));
        }
        emit(p, ";");
        continue;
      }
    }
    const char *stdlib =
        p->asyncio_sync && !strcmp(module, "asyncio")
            ? "python/asyncio_sync.py"
            : stdlib_module(!strcmp(module, "urllib.parse") ? "_urllib_parse" : module);
    int package = from && !strncmp(module, "ziran.", 6);
    /* A bare dotted import binds the package, which has no local module. */
    int bare = !from && !asname;
    if (!strcmp(name, "*") || (!package && !stdlib && strchr(module, '.') && bare) ||
        !*module || atoi(text(n, "level")) > 1) {
      unsupported(p, n, "import path");
    }
    if (!strcmp(module, "math")) {
      emit(p, from ? "%s=$imported($%s" : "%s=$%s", slot(p, name), module);
      if (from) {
        emit(p, ".%s,'%s','math')", text(a, "name"), text(a, "name"));
      }
    } else {
      if (stdlib) {
        const char *root = p->compiler_root && *p->compiler_root ? p->compiler_root
                                                                 : getenv("ZIRAN_ROOT");
        if (!root || !*root) {
          source_error(p->source, n->offset,
                       "Python stdlib import requires ZIRAN_ROOT: %s", module);
        }
        const char *adapter = library_adapter(stdlib);
        int reexport = !strcmp(module, "pendulum") || !strcmp(module, "dateutil") ||
                       !strncmp(module, "dateutil.", 9);
        const char *suffix = strrchr(stdlib, '.');
        Binding *members = !from && !reexport && suffix && !strcmp(suffix, ".c")
                               ? static_members(p, n, name)
                               : NULL;
        int narrow = members && (!adapter || !strcmp(adapter, "$arrayModule") ||
                                 !strcmp(adapter, "$numericModule") ||
                                 !strcmp(adapter, "$floatModule"));
        emit(p->imports, "import * as $module%u%s from '%s/modules/%s';\n", id,
             adapter || narrow ? "_native" : "", root, stdlib);
        if (narrow) {
          p->projection = members;
          p->projection_id = id;
          if (adapter) {
            Binding *hook = source_alloc(p->arena, sizeof *hook);
            hook->name = "_python_numeric";
            hook->next = members;
            p->projection = hook;
          }
          emit(p->imports, "const $module%u=%s($module%u_native);\n", id,
               adapter ? adapter : "", id);
        } else if (reexport) {
          emit(p->imports, "const $module%u=$module%u_native._%s;\n", id, id, module);
        } else if (adapter) {
          int partial = strstr(stdlib, "functools") &&
                        (p->all_members || listed(p->members->buffer, "partial"));
          emit(p->imports,
               partial ? "const $module%u={...%s($module%u_native),"
                         "get partial(){return $functools_partial;}};\n"
                       : "const $module%u=%s($module%u_native);\n",
               id, adapter, id);
        }
        const char *dot = !from && !asname ? strchr(module, '.') : NULL;
        if (dot) {
          const char *top =
              slot(p, source_text(p->arena, module, (size_t)(dot - module)));
          emit(p, "%s={...(%s||{}),%s:$module%u}", top, top, dot + 1, id);
        } else {
          emit(p, "%s=$module%u", slot(p, name), id);
          if (from) {
            emit(p, ".%s", text(a, "name"));
          }
        }
      } else if (package) {
        const char *path = module_path(p, module);
        emit(p->imports, "import {%s as $export%u} from '%s';\n", text(a, "name"), id,
             path);
        emit(p, p->plain_view ? "%s=$export%u" : "%s=$foreign.receive($export%u)",
             slot(p, name), id);
      } else {
        const char *path = module_path(p, module);
        const char *extension = local_module_suffix(p, path);
        int foreign = !strcmp(extension, ".c");
        emit(p->imports, "import * as $module%u from './%s%s';\n", id, path, extension);
        emit(p, "%s=", slot(p, name));
        emit(p, foreign ? "$foreign.receive($module%u" : "$module%u", id);
        if (from) {
          emit(p, ".%s", text(a, "name"));
        }
        if (foreign) {
          emit(p, ")");
        }
      }
    }
    emit(p, ";");
    id = ++p->serial;
  }
}

static void block(Python *p, Tree *body) {
  p->nesting++;
  for (Tree *n = body; n; n = more(n)) {
    /* Applying a decorator starts the definition at the decorator expression,
     * before the assignment of the resulting function or class. */
    Tree *decorator = field(n, "decorator_list");
    mark(p, decorator ? decorator : n);
    /* The first statement in an exception handler also resumes a coroutine. */
    if (p->in_coroutine) {
      emit(p, "$cr.at(%u);", line_at(p->source, n->offset));
    }
    unsigned id = ++p->serial;
    Tree *v = field(n, "value"), *t = field(n, "target");
    if (is(n, "Pass") || is(n, "Global") || is(n, "Nonlocal")) {
      continue;
    }
    if (is(n, "Expr") && is(v, "Yield") && !p->generator_frames) {
      emit(p, "yield ");
      expr(p, field(v, "value"));
      emit(p, ";");
    } else if (is(n, "Expr")) {
      expr(p, v);
      emit(p, ";");
    } else if (is(n, "Assign") || is(n, "AnnAssign")) {
      Tree *only = t ? t : field(n, "targets");
      if (v && is(only, "Name") && !more(only)) {
        /* Nothing else may hold the value: the next assignment frees it. */
        target(p, only);
        emit(p, "=");
        expr(p, v);
        emit(p, ";");
      } else if (v) {
        /* The values taken on the way end with this block. */
        emit(p, p->plain_view ? "" : "{");
        if (!unpack_literal(p, only, v)) {
          emit(p, "const $tmp%u=", id);
          expr(p, v);
          emit(p, ";");
          for (Tree *a = only; a; a = more(a)) {
            assign(p, a, id);
          }
        }
        emit(p, p->plain_view ? "" : "}");
      }
      /* Function-local annotations are neither evaluated nor published. */
      if ((!p->scope->parent || p->scope->class_name) && is(n, "AnnAssign") &&
          atoi(text(n, "simple"))) {
        emit(p, "%s__annotations__.set('%s',",
             p->scope->class_name ? p->scope->class_name : variables(p->scope),
             text(t, "id"));
        annotation(p, field(n, "annotation"));
        emit(p, ");");
      }
    } else if (is(n, "AugAssign")) {
      if (is(field(n, "op"), "Mod")) {
        p->uses_percent = 1;
      }
      const char *op = operator_name(p, field(n, "op"));
      const char *apply = "$inplace";
      if (is(t, "Subscript")) {
        emit(p, "{const $obj=");
        expr(p, field(t, "value"));
        emit(p, ",$key=");
        expr(p, field(t, "slice"));
        emit(p, ";$put($obj,$key,");
        operator_call(p, op, apply);
        emit(p, "$get($obj,$key),");
        expr(p, v);
        emit(p, "));}");
      } else if (is(t, "Attribute")) {
        emit(p, "{const $obj=");
        expr(p, field(t, "value"));
        emit(p, ";$writeAttr($obj,'%s',", text(t, "attr"));
        operator_call(p, op, apply);
        emit(p, "($obj?.%s??$zxAttribute($obj,'%s')),", text(t, "attr"),
             text(t, "attr"));
        expr(p, v);
        emit(p, "));}");
      } else {
        target(p, t);
        emit(p, "=");
        operator_call(p, op, apply);
        expr(p, t);
        emit(p, ",");
        expr(p, v);
        emit(p, ");");
      }
    } else if (is(n, "Delete")) {
      for (Tree *a = field(n, "targets"); a; a = more(a)) {
        if (is(a, "Subscript")) {
          Tree *key = field(a, "slice");
          emit(p, is(key, "Slice") ? "$deleteSlice(" : "$remove(");
          expr(p, field(a, "value"));
          emit(p, ",");
          if (is(key, "Slice")) {
            expr(p, field(key, "lower"));
            emit(p, ",");
            expr(p, field(key, "upper"));
            emit(p, ",");
            expr(p, field(key, "step"));
          } else {
            expr(p, key);
          }
          emit(p, ");");
        } else if (is(a, "Name")) {
          ScopePy *scope = name_scope(p, text(a, "id"));
          if (scope && !p->scope->class_name && unset_read(p, a, scope)) {
            name_ref(p, a);
            emit(p, ";");
          }
          target(p, a);
          emit(p, "=undefined;");
        } else {
          emit(p, "$deleteAttr(");
          expr(p, field(a, "value"));
          emit(p, ",'%s');", text(a, "attr"));
        }
      }
    } else if (is(n, "If") && never_runs(field(n, "test"))) {
      block(p, field(n, "orelse"));
    } else if (is(n, "If")) {
      if (p->plain_view) {
        emit(p, "if(");
        plain_tested(p, n, field(n, "test"));
        emit(p, "){");
      } else {
        emit(p, "if($bool(");
        expr(p, field(n, "test"));
        emit(p, ")){");
      }
      block(p, field(n, "body"));
      emit(p, "}else{");
      block(p, field(n, "orelse"));
      emit(p, "}");
    } else if (is(n, "For") || is(n, "While") || is(n, "AsyncFor")) {
      if (p->plain_view) {
        plain_loop_statement(p, n);
      } else {
        loop_statement(p, n, id);
      }
    } else if (is(n, "Break")) {
      if (!p->plain_view) {
        emit(p, "$broke%u=true;", p->loop);
      }
      emit(p, "break;");
    } else if (is(n, "Continue")) {
      emit(p, "continue;");
    } else if (is(n, "Return")) {
      emit(p, p->boxed ? "return {$value:" : "return ");
      expr(p, v);
      emit(p, p->boxed ? "};" : ";");
    } else if (function(n)) {
      emit(p, "%s=", slot(p, text(n, "name")));
      if (p->scope->class_name) {
        class_function(p, n);
      } else {
        define(p, n, 0);
      }
      emit(p, ";");
    } else if (is(n, "ClassDef")) {
      class_def(p, n, slot(p, text(n, "name")));
    } else if (is(n, "Assert")) {
      emit(p, "if(!$bool(");
      expr(p, field(n, "test"));
      emit(p, "))throw $AssertionError(");
      expr(p, field(n, "msg"));
      emit(p, ");");
    } else if (is(n, "Raise")) {
      if (!field(n, "exc")) {
        emit(p, "throw $reraise();");
      } else {
        emit(p, "throw $exception(");
        expr(p, field(n, "exc"));
        if (field(n, "cause")) {
          emit(p, ",");
          expr(p, field(n, "cause"));
        }
        emit(p, ");");
      }
    } else if (is(n, "Try") || is(n, "TryStar")) {
      try_statement(p, n, id);
    } else if (is(n, "With") || is(n, "AsyncWith")) {
      with_statement(p, n, field(n, "items"));
    } else if (is(n, "Import") || is(n, "ImportFrom")) {
      import_module(p, n, id);
    } else if (is(n, "TypeAlias")) {
      Tree *alias = field(n, "name");
      Tree *params = field(n, "type_params");
      ScopePy parameters = {0};
      target(p, alias);
      emit(p, "=(()=>{");
      type_parameters(p, params, &parameters);
      emit(p, "return $lib__typing.$alias('%s',$params,()=>", text(alias, "id"));
      lazy_type_expression(p, v);
      emit(p, ");})();");
      p->scope = parameters.parent;
    } else if (is(n, "Match")) {
      emit(p, "{const $subject=");
      expr(p, field(n, "subject"));
      emit(p, ";");
      for (Tree *c = field(n, "cases"); c; c = more(c)) {
        emit(p, "if(");
        pattern(p, field(c, "pattern"), "$subject");
        if (field(c, "guard")) {
          emit(p, "&&$bool(");
          expr(p, field(c, "guard"));
          emit(p, ")");
        }
        emit(p, "){");
        block(p, field(c, "body"));
        emit(p, "}else ");
      }
      emit(p, "{}}");
    } else {
      unsupported(p, n, "statement");
    }
    emit(p, "\n");
  }
  p->nesting--;
}

/* Include just the language operations referenced by the module, and their
 * transitive dependencies. User names have a separate $v_ prefix. */
static const struct {
  const char *reference, *file;
} python_dependencies[] = {{"$archivePaths", "python-pathlib/pathlib.c"},
                           {"$archiveStat", "python-pathlib/stat.c"},
                           {"$archiveBzip", "python/library/bz2.py"},
                           {"$archiveLzma", "python/library/lzma.py"},
                           {"$archiveZlib", "python-compression/zlib.c"},
                           {"$awaiting", "python/awaiting.c"},
                           {"$buffers", "python/buffers.c"},
                           {"$builtin_io", "python/builtin_io.c"},
                           {"$clockHost", "time/clock.c"},
                           {"$codecs", "python-codecs/codecs.c"},
                           {"$dates", "python-datetime/datetime.c"},
                           {"$dictionaryAPI", "python/dictionary.c"},
                           {"$errors", "python/exception_registry.c"},
                           {"$frames", "python/frames.c"},
                           {"$edge", "python/edge.c"},
                           {"$encodingNames", "python-codecs/encodings.c"},
                           {"$fiGzip", "python-compression/gzip.c"},
                           {"$fiIo", "python-io/io.c"},
                           {"$floatRepr", "python/floats.c"},
                           {"$specialMath", "python/special_math.c"},
                           {"$formatAPI", "python/format.c"},
                           {"$stringRegex", "python-re/re.c"},
                           {"$formatter", "python-string/formatter.c"},
                           {"$hashAPI", "python/hashlib.c"},
                           {"$macAPI", "python/hmac.c"},
                           {"$randomAPI", "python-random/random.c"},
                           {"$json_strings", "python/json_strings.c"},
                           {"$jsonErrors", "python/json_errors.c"},
                           {"$jsonReader", "json/reader.c"},
                           {"$pathOps", "python-pathlib/os_path.c"},
                           {"$xmlBase64", "python-binascii/base64.c"},
                           {"$patterns", "python-pathlib/fnmatch.c"},
                           {"$schedHeap", "python-collections/heapq.c"},
                           {"$printable", "python/printable.c"},
                           {"$sliceAPI", "python/slices.c"},
                           {"$stringAPI", "python/strings.c"},
                           {"$textAPI", "python/string_methods.c"},
                           {"$textCase", "text/casing.c"},
                           {"$typedImport", "python/typed_import.c"},
                           {"$binaryStruct", "python-struct/struct.c"},
                           {"$stats", "python-statistics/statistics.c"},
                           {"$system", "python/system.c"},
                           {"$urlparse", "python-urllib/urllib_parse.c"}};

/* What makes `$when('EVENT', $name)` in a template link $name: a Map that the
 * program can reach, an exception whose text is not a plain string, a
 * SimpleNamespace made from a mapping, or a read of the named method. */
static const char *const link_events[] = {
    "Map",      "raise",       "positional", "__dict__",   "__repr__",
    "__eq__",   "__delattr__", "special",    "member",     "__getattribute__",
    "extended", "metaclass",   "IntEnum",    "StrEnum",    "Flag",
    "operator", "conversion",  "traceback",  "global_enum"};

enum {
  EVENT_MAP = 1,
  EVENT_RAISE = 2,
  EVENT_POSITIONAL = 4,
  EVENT_DICT = 8,
  EVENT_ALL = (1 << 7) - 1,
  /* These follow from the program itself, and from the types that its classes extend.
   */
  EVENT_SPECIAL = 1 << 7,
  EVENT_MEMBER = 1 << 8,
  EVENT_GETATTRIBUTE = 1 << 9,
  EVENT_EXTENDED = 1 << 10,
  EVENT_METACLASS = 1 << 11,
  EVENT_INT_ENUM = 1 << 12,
  EVENT_STR_ENUM = 1 << 13,
  EVENT_FLAG = 1 << 14,
  EVENT_OPERATOR = 1 << 15,
  EVENT_CONVERSION = 1 << 16,
  EVENT_TRACEBACK = 1 << 17,
  EVENT_GLOBAL_ENUM = 1 << 18
};

static unsigned link_event(const char *name) {
  for (size_t i = 0; name && i < sizeof link_events / sizeof *link_events; i++) {
    if (!strcmp(name, link_events[i])) {
      return 1u << i;
    }
  }
  return 0;
}

typedef struct {
  unsigned char used[sizeof intrinsics / sizeof *intrinsics];
  /* The events that link each template, and those seen so far. */
  unsigned when[sizeof intrinsics / sizeof *intrinsics];
  unsigned events;
  int throws;
  unsigned char native[sizeof python_dependencies / sizeof *python_dependencies];
  /* Classes that code only compares or tags a value with, and never calls. */
  unsigned char named[sizeof intrinsics / sizeof *intrinsics];
  int extra, slice, class_pattern;
  size_t pending[sizeof intrinsics / sizeof *intrinsics], count;
  /* Everything read so far, each source parsed once. A branch for an operator that
   * the program cannot reach is taken out of it. */
  Arena *arena;

  struct PreludeTree {
    const char *code;
    Node *nodes;
    int read;
  } *trees;

  size_t tree_count, tree_capacity;
} Prelude;

/* Walk parsed references so comments, strings, regexp literals and property
 * names cannot accidentally select a template. Queue each template once so cycles
 * terminate and temporary syntax trees can be released between templates. Only the
 * entry itself needs an exception boundary. */
static int require_intrinsics(Python *, Prelude *, const char *);

static size_t find_intrinsic(const char *name, size_t length) {
  size_t i = 0;
  while (i < sizeof intrinsics / sizeof *intrinsics &&
         (strncmp(intrinsics[i].name, name, length) || intrinsics[i].name[length])) {
    i++;
  }
  if (i == sizeof intrinsics / sizeof *intrinsics) {
    zx_error("unknown Python intrinsic %.*s", (int)length, name);
  }
  return i;
}

/* Code whose Python values, errors and reads the templates cannot see: another
 * module, or a library that is written in C. */
static int opaque_native(const char *name) {
  static const char *const plain[] = {
      "$dictionaryAPI", "$edge",     "$errors",    "$floatRepr",   "$frames",
      "$formatAPI",     "$sliceAPI", "$stringAPI", "$textAPI",     "$jsonErrors",
      "$printable",     "$system",   "$textCase",  "$typedImport", NULL};
  for (size_t i = 0; plain[i]; i++) {
    if (!strcmp(name, plain[i])) {
      return 0;
    }
  }
  return 1;
}

static void prelude_references(Python *p, Prelude *links, const Node *nodes,
                               int *raises) {
  for (const Node *n = nodes; n; n = n->next) {
    const char *callee =
        n->kind == N_CALL && n->a && n->a->kind == N_NAME ? n->a->text : NULL;
    if (callee && (!strcmp(callee, "$weak") || !strcmp(callee, "$private"))) {
      continue;
    }
    if (callee && !strcmp(callee, "$class")) {
      const char *name = n->items->text;
      links->named[find_intrinsic(name, strlen(name))] = 1;
      continue;
    }
    if (callee && !strcmp(callee, "$when")) {
      const char *name = n->items->next->text;
      links->when[find_intrinsic(name, strlen(name))] |= link_event(n->items->text);
      continue;
    }
    if (callee && n->flags & F_CONSTRUCT && !strcmp(callee, "Map")) {
      links->events |= EVENT_MAP;
    }
    links->throws |= n->kind == N_THROW;
    if (n->kind == N_GET || n->kind == N_STRING) {
      unsigned event = link_event(n->text);
      links->events |= event >= EVENT_DICT && event <= EVENT_ALL ? event : 0;
      links->events |= event == EVENT_DICT ? EVENT_MAP : 0;
    }
    if (n->kind == N_THROW || n->kind == N_AWAIT || n->kind == N_GET ||
        n->kind == N_INDEX || n->kind == N_FOR_OF ||
        (n->kind == N_CALL &&
         !(n->a && n->a->kind == N_NAME && !strcmp(n->a->text, "$line")))) {
      *raises = 1;
    }
    const Node *children[] = {n->a, n->b, n->c, n->d, n->items};
    for (size_t k = 0; k < sizeof children / sizeof *children; k++) {
      if (children[k]) {
        prelude_references(p, links, children[k], raises);
      }
    }
    if (n->kind != N_NAME || !n->text || n->text[0] != '$') {
      continue;
    }
    const char *name = n->text;
    if (!strcmp(name, "$builtinClass")) {
      links->events |= EVENT_EXTENDED;
    } else if (!strcmp(name, "$typeClass")) {
      links->events |= EVENT_METACLASS;
    } else if (!strcmp(name, "$KeyError")) {
      links->events |= EVENT_RAISE;
    } else if (!strcmp(name, "$foreign")) {
      links->events |= p->frontend->python_maps ? EVENT_MAP : 0;
      p->frontend->python_without_maps |= !p->frontend->python_maps;
    } else if (!strcmp(name, "$py_getattr") ||
               (!strncmp(name, "$lib_", 5) && strcmp(name, "$lib_types"))) {
      links->events |= EVENT_ALL;
    }
    if (!strcmp(name, "$classPattern")) {
      links->class_pattern = 1;
    }
    if (!links->slice &&
        (!strcmp(name, "$assignSlice") || !strcmp(name, "$deleteSlice"))) {
      links->slice = 1;
      require_intrinsics(p, links, slice_source);
      require_intrinsics(p, links, "$py_slice");
    }
    size_t found = 0;
    while (found < sizeof links->used && strcmp(name, intrinsics[found].name)) {
      found++;
    }
    if (found < sizeof links->used) {
      if (!links->used[found]) {
        links->used[found] = 1;
        links->pending[links->count++] = found;
      }
    } else if (!links->extra && !strncmp(name, "$py_", 4)) {
      links->extra = 1;
      require_intrinsics(p, links, extra_source);
    }
    for (size_t d = 0; d < sizeof links->native; d++) {
      if (!links->native[d] && !strcmp(name, python_dependencies[d].reference)) {
        links->native[d] = 1;
        if (opaque_native(name)) {
          links->events |= EVENT_ALL;
        }
        const char *adapter = library_adapter(python_dependencies[d].file);
        if (adapter) {
          require_intrinsics(p, links, adapter);
        }
        break;
      }
    }
  }
}

/* Writes a template. `$weak($name)` and `$when('EVENT', $name)` stand for the name
 * when it is linked, or for undefined. `$private(value)` is just the value: a Map or
 * name that the program never sees. */
static void emit_intrinsic(Python *p, const Prelude *links, const char *body) {
  for (const char *at; (at = strchr(body, '$')); body = at) {
    emit(p, "%.*s", (int)(at - body), body);
    if (!strncmp(at, "$private(", 9)) {
      at += 8;
    } else if (!strncmp(at, "$class(", 7)) {
      at += 6;
    } else if (!strncmp(at, "$weak(", 6) || !strncmp(at, "$when(", 6)) {
      const char *name = strchr(at + 6, '$');
      size_t length = strcspn(name, ")");
      int used = links->used[find_intrinsic(name, length)];
      emit(p, "%.*s", used ? (int)length : 9, used ? name : "undefined");
      at = name + length + 1;
    } else {
      emit(p, "$");
      at++;
    }
  }
  emit(p, "%s", body);
}

static int require_intrinsics(Python *p, Prelude *links, const char *code) {
  size_t i = 0;
  while (i < links->tree_count && links->trees[i].code != code) {
    i++;
  }
  if (i == links->tree_count) {
    if (i == links->tree_capacity) {
      links->tree_capacity = i ? i * 2 : 64;
      links->trees = realloc(links->trees, links->tree_capacity * sizeof *links->trees);
      if (!links->trees) {
        abort();
      }
    }
    Source *source = source_alloc(links->arena, sizeof *source);
    *source = (Source){p->source->path, code, strlen(code), links->arena};
    links->trees[links->tree_count++] =
        (struct PreludeTree){code, source_parse(source, 0), 0};
  }
  links->trees[i].read = 1;
  int raises = 0;
  prelude_references(p, links, links->trees[i].nodes, &raises);
  return raises;
}

/* Counts the uses of NAME, less those that call it with keywords only. */
static int other_uses(const Node *nodes, const char *name) {
  int count = 0;
  for (const Node *n = nodes; n; n = n->next) {
    if (n->kind == N_NAME && n->text && !strcmp(n->text, name)) {
      count++;
    }
    if (n->kind == N_CALL && n->a && n->a->kind == N_NAME &&
        !strcmp(n->a->text, name) &&
        (!n->items ||
         (!n->items->next && n->items->kind == N_OBJECT && n->items->items &&
          !n->items->items->next && !strcmp(n->items->items->text, "$keywords")))) {
      count--;
    }
    const Node *children[] = {n->a, n->b, n->c, n->d, n->items};
    for (size_t i = 0; i < sizeof children / sizeof *children; i++) {
      count += other_uses(children[i], name);
    }
  }
  return count;
}

/* Whether BODY may make a SimpleNamespace from a mapping: it uses the class other
 * than in calls of the imported name with keywords only. */
static int namespace_positional(Python *p, const char *body) {
  static const char value[] = "=$types_SimpleNamespace;";
  int positional = 0;
  Arena arena = {0};
  Source source = {p->source->path, body, strlen(body), &arena};
  const Node *nodes = strstr(body, value) ? source_parse(&source, 0) : NULL;
  for (const char *at = body; nodes && (at = strstr(at, value));
       at += sizeof value - 1) {
    const char *start = at;
    while (start > body && !strchr(";{}\n ", start[-1])) {
      start--;
    }
    /* The declaration and the import itself remain. */
    positional |=
        other_uses(nodes, source_text(&arena, start, (size_t)(at - start))) != 2;
  }
  source_free(&arena);
  return positional;
}

/* Links what BODY can reach, reading the templates as they are now. */
static void close_links(Python *p, Prelude *links, const char *body,
                        size_t entry_start) {
  memset(links, 0, offsetof(Prelude, arena));
  for (size_t i = 0; i < links->tree_count; i++) {
    links->trees[i].read = 0;
  }
  require_intrinsics(p, links, body);
  if (links->throws) {
    links->events |= EVENT_RAISE;
  }
  if (!entry_start || strstr(p->imports->buffer, "$module") ||
      strstr(p->imports->buffer, "$c_") || p->uses_tk) {
    links->events = EVENT_ALL;
  }
  /* A class of another module of the program can extend anything. */
  if (strstr(p->imports->buffer, " from './")) {
    links->events |= EVENT_EXTENDED | EVENT_GETATTRIBUTE | EVENT_METACLASS;
  }
  links->events |= p->names_special || p->names_member ? EVENT_SPECIAL : 0;
  links->events |= p->names_member ? EVENT_MEMBER : 0;
  links->events |= p->names_getattribute ? EVENT_GETATTRIBUTE : 0;
  links->events |= p->names_enums * EVENT_INT_ENUM;
  links->events |= p->finds_modules ? EVENT_GLOBAL_ENUM : 0;
  links->events |= p->names_traces ? EVENT_TRACEBACK : 0;
  links->events |= p->converts ? EVENT_CONVERSION : 0;
  links->events |= p->names_operators ? EVENT_OPERATOR : 0;
  if (namespace_positional(p, body)) {
    links->events |= EVENT_POSITIONAL;
  }
  require_intrinsics(p, links, p->imports->buffer);
  if (p->uses_environment) {
    require_intrinsics(p, links, "$osEnvironment");
  }
  if (p->floats) {
    require_intrinsics(p, links, "$floatBox");
  }
  if (p->uses_tk) {
    require_intrinsics(p, links, tk_source);
  }
  if (p->uses_percent) {
    require_intrinsics(p, links, "$percentFormat");
  }
  /* getattr itself is an intrinsic, so check after the program's own names. */
  size_t getattr = 0;
  while (strcmp(intrinsics[getattr].name, "$py_getattr")) {
    getattr++;
  }
  if (p->all_members || listed(p->members->buffer, "cast") || links->used[getattr]) {
    require_intrinsics(p, links, "$castView");
  }
  if (links->used[getattr]) {
    require_intrinsics(p, links, p->names_text ? "$namedText" : "");
    require_intrinsics(p, links, p->names_format ? "$namedFormat" : "");
    require_intrinsics(p, links, p->names_factory ? "$namedFactory" : "");
    require_intrinsics(p, links, p->names_number ? "$namedNumber" : "");
  }
  do {
    while (links->count) {
      size_t i = links->pending[--links->count];
      /* RegexFlag is constructed even when another library imports re on
       * behalf of a program that never names re or IntFlag itself. */
      if (!strcmp(intrinsics[i].name, "$lib_re")) {
        links->events |= EVENT_INT_ENUM | EVENT_FLAG;
      }
      require_intrinsics(p, links, intrinsics[i].body);
    }
    for (size_t i = 0; i < sizeof links->used; i++) {
      if (!links->used[i] && links->when[i] & links->events) {
        links->used[i] = 1;
        links->pending[links->count++] = i;
      }
    }
  } while (links->count);
}

static size_t linked_count(const Prelude *links) {
  size_t count = 0;
  for (size_t i = 0; i < sizeof links->used; i++) {
    count += links->used[i];
  }
  return count;
}

/* Takes the branches of a dispatcher that no code read so far selects out of it. */
static void prune_templates(Prelude *links, const char *function, const char *parameter,
                            unsigned argument) {
  PythonSelectors set = selector_set(function, parameter, argument);
  unsigned count;
  do {
    count = set.count;
    for (size_t i = 0; i < links->tree_count; i++) {
      if (links->trees[i].read && links->trees[i].nodes &&
          !selector_calls(&set, links->trees[i].nodes, 0, 0)) {
        return;
      }
    }
  } while (set.count != count);
  for (size_t i = 0; count && i < links->tree_count; i++) {
    if (links->trees[i].read && links->trees[i].nodes) {
      prune_selectors(&set, links->trees[i].nodes);
    }
  }
}

/* The runner reports what nothing catches, in the words of this function. */
#define DESCRIBE "$system.describe($exceptionText);"

static size_t link_intrinsics(Python *p, size_t entry_start) {
  Arena arena = {0};
  Prelude links = {.arena = &arena};
  if (entry_start && !p->plain_view && require_intrinsics(p, &links, p->buffer)) {
    /* The reserved space keeps all source positions valid. */
    memcpy(p->buffer + entry_start, DESCRIBE, sizeof DESCRIBE - 1);
    links.tree_count = 0;
  }
  char *body = p->buffer;
  close_links(p, &links, body, entry_start);
  /* A template can be linked only for operators that the program never uses. */
  for (size_t before = 0; before != linked_count(&links);) {
    before = linked_count(&links);
    prune_templates(&links, "$method", "name", 1);
    prune_templates(&links, "$compare", "op", 0);
    prune_templates(&links, "$binary", "op", 0);
    close_links(p, &links, body, entry_start);
  }
  source_free(&arena);
  free(links.trees);
  p->buffer = NULL;
  p->capacity = 0;
  p->generated->length = 0;
  emit(p, "%s", p->imports->buffer);
  for (size_t d = 0; d < sizeof links.native; d++) {
    if (!links.native[d]) {
      continue;
    }
    const char *ref = python_dependencies[d].reference;
    const char *root =
        p->compiler_root && *p->compiler_root ? p->compiler_root : getenv("ZIRAN_ROOT");
    if (!root || !*root) {
      source_error(p->source, 0, "Python library imports require ZIRAN_ROOT");
    }
    if (!strcmp(ref, "$errors")) {
      emit(p, "import {registry as %s} from '%s/modules/%s';\n", ref, root,
           python_dependencies[d].file);
    } else if (!library_adapter(python_dependencies[d].file)) {
      emit(p, "import * as %s from '%s/modules/%s';\n", ref, root,
           python_dependencies[d].file);
    } else {
      emit(p, "import * as %s_native from '%s/modules/%s';\n", ref, root,
           python_dependencies[d].file);
      emit(p, "const %s=%s(%s_native);\n", ref,
           library_adapter(python_dependencies[d].file), ref);
    }
  }
  for (size_t i = 0; i < sizeof intrinsics / sizeof *intrinsics; i++) {
    if (links.named[i] && !links.used[i]) {
      const char *name = intrinsics[i].name;
      emit(p, "function %s(){}\n%s.__name__='%s';\n", name, name, name + 1);
    }
    if (links.used[i]) {
      emit_intrinsic(p, &links, intrinsics[i].body);
      const char *name = intrinsics[i].name;
      /* Only tag linked builtins. A class pattern must not pull in the
         buffer module merely to check whether a subject is a bytearray. */
      if (links.class_pattern) {
        static const char *const self_patterns[] = {
            "$bool", "$bytearray", "$bytes", "$dict", "$float", "$frozenset",
            "$int",  "$list",      "$set",   "$str",  "$tuple", NULL};
        for (int k = 0; self_patterns[k]; k++) {
          if (!strcmp(name, self_patterns[k])) {
            emit(p, "%s.$matchSelf=true;\n", name);
            break;
          }
        }
      }
      if (!strncmp(name, "$lib_", 5)) {
        const char *const *exports = library_exports(name + 5);
        if (exports) {
          module_metadata(p, name + 5, exports);
        }
      }
    }
  }
  /* _Environ subclasses MutableMapping, initialized in the prelude above. */
  if (p->uses_environment) {
    emit(p, "$osEnvironment($lib_os);\n");
  }
  if (links.extra) {
    emit(p, "%s", extra_source);
  }
  if (links.slice) {
    emit(p, "%s", slice_source);
  }
  if (p->uses_tk) {
    emit(p, "%s", tk_source);
  }
  for (FloatConstant *constant = p->floats; constant; constant = constant->next) {
    emit(p, "const $floatConst%u=$floatBox(%s%s);\n", constant->id,
         constant->negative ? "-" : "", constant->text);
  }
  for (SourcePosition *pos = p->arena->positions; pos && pos->generated == p->generated;
       pos = pos->previous) {
    pos->offset += p->generated->length;
  }
  size_t prefix = p->generated->length;
  emit(p, "%s", body);
  return prefix;
}

#include "plain_view.h"
#include "scalar.h"

/* A top-level zx_view() makes the program a window, as in C. */
static Tree *view_entry(Python *p, Tree *body) {
  Tree *view = NULL;
  for (Tree *n = body; n; n = more(n)) {
    if (function(n) && !strcmp(text(n, "name"), "zx_view")) {
      if (is(n, "AsyncFunctionDef")) {
        unsupported(p, n, "async zx_view");
      }
      view = n;
    }
  }
  return view;
}

/* Preserve the source text needed for warning diagnostics in saved images.
 * Keep the registered call sites separate from the portable stack metadata. */
static void diagnostic_text(Python *p, const char *s, size_t n) {
  emit(p, "'");
  for (size_t i = 0; i < n; i++) {
    unsigned char c = s[i];
    if (c == '\'' || c == '\\' || c < 32) {
      emit(p, "\\x%02x", c);
    } else {
      emit(p, "%c", c);
    }
  }
  emit(p, "'");
}

static void diagnostic_calls(Tree *n, unsigned char *calls, size_t size) {
  for (; n; n = n->next) {
    if ((is(n, "Call") || (n->field && part_of(n, "decorator_list"))) &&
        n->offset < size) {
      calls[n->offset] = 1;
    }
    diagnostic_calls(n->child, calls, size);
  }
}

static void warning_locations(Python *p, PyModule *main, PyModule *warnings) {
  const Source *source = main->source;
  unsigned char *calls = source_alloc(p->arena, source->length + 1);
  diagnostic_calls(main->body, calls, source->length);
  emit(p, "$errors.$deprecated=$lib__warnings.$deprecated;\n");
  emit(p, "$lib__warnings.$load=()=>$import($module%u);\n", warnings->id);
  emit(p, "$lib__warnings.$filename=");
  diagnostic_text(p, main->path, strlen(main->path));
  emit(p, ";\n$lib__warnings.$lines=new Map();\n");
  unsigned line = 1;
  size_t start = 0;
  int used = 0;
  for (size_t i = 0; i <= source->length; i++) {
    used |= calls[i];
    if (i == source->length || source->text[i] == '\n') {
      if (used) {
        emit(p, "$lib__warnings.$lines.set(%u,", line);
        diagnostic_text(p, source->text + start, i - start);
        emit(p, ");\n");
      }
      line++;
      start = i + 1;
      used = 0;
    }
  }
}

static Node *python_parse(Frontend *frontend, Source *source, const char **files,
                          size_t count, int entry) {
  (void)files, (void)count;
  Python state = {.arena = source->arena,
                  .source = source,
                  .frontend = frontend,
                  .compiler_root = frontend->compiler_root,
                  .generated = source_alloc(source->arena, sizeof(Source))};
  Python *p = &state;
  *p->generated = (Source){source->path, NULL, 0, p->arena};
  Tree *body = field(parse_tree(p), "body");
  Tree *view = entry ? view_entry(p, body) : NULL;
  SourcePosition *positions = p->arena->positions;
  if (entry && !view &&
      (scalar_entry(frontend, p, body) || binding_entry(frontend, p, body))) {
    p->generated->text = p->buffer;
    Node *root = source_parse(p->generated, 0);
    root->neutral_output = 1;
    return root;
  }
  p->arena->positions = positions;
  p->generated->length = 0;
  p->plain_view = view && plain_view(p, body);
  Source prefix = {0};
  Python imports = {.generated = &prefix, .source = source, .arena = p->arena};
  p->imports = &imports;
  Source member_names = {0};
  Python members = {.generated = &member_names, .source = source, .arena = p->arena};
  p->members = &members;
  emit(p->members, " ");
  emit(&imports, "import {print as $line,native as $native} from 'ziran';\n");
  const char *base = strrchr(source->path, '/');
  base = base ? base + 1 : source->path;
  PyModule *main = source_alloc(p->arena, sizeof *main);
  *main = (PyModule){.name = "", .path = source->path, .source = source, .body = body};
  p->modules = p->module = main;
  p->scope = &main->scope;
  if (entry && !p->plain_view) {
    p->directory = source_text(p->arena, source->path, (size_t)(base - source->path));
    read_imports(p, body);
    if (p->site_builtins && !read_module(p, "_sitebuiltins")) {
      source_error(p->source, 0, "Python: missing _sitebuiltins module");
    }
  }
  if (!entry) {
    for (const char *c = base; *c; c++) {
      if (*c == '\'' || *c == '\\' || *c == '\n' || *c == '\r') {
        source_error(source, 0, "invalid Python module path");
      }
    }
    emit(p, "const $moduleName='%.*s';\n", (int)strlen(base) - 3, base);
  }

  Source read_names = {0};
  Python read = {.generated = &read_names, .source = source, .arena = p->arena};
  p->read = &read;
  emit(p->read, " ");
  p->drops_annotations = entry;
  for (PyModule *m = main; m; m = m->next) {
    enter_module(p, m);
    for (Tree *n = m->body; n && p->drops_annotations; n = more(n)) {
      p->drops_annotations = !reads_annotations(p, n);
    }
  }
  for (PyModule *m = main; m; m = m->next) {
    for (Tree *n = m->body; n && p->drops_annotations; n = more(n)) {
      collect_read(p, n);
    }
  }
  enter_module(p, main);
  async_functions(p, body, entry);
  if (entry) {
    /* Explicit event loops introduce Python imports even in a single file. */
    emit(p, "%s $moduleName='__main__';\n",
         main->next || p->asyncio_events || p->asyncio_predicates ? "let" : "const");
  }
  declarations(p, body);
  main->declared = 1;
  for (PyModule *m = main->next; m; m = m->next) {
    declare_module(p, m);
  }
  if (p->asyncio_events || p->asyncio_predicates) {
    link_asyncio(p);
  }
  link_public_imports(p);
  p->coroutine_info |= (p->has_coroutines && p->coroutine_methods) ||
                       listed(p->members->buffer, "CoroutineType");
  /* A wildcard import or a first-class sys module can reach both the setter
   * and the modules mapping without naming either attribute in the AST. */
  if (p->imports_sys && p->all_members) {
    p->checks_recursion = p->finds_modules = 1;
  }
  p->checks_recursion |= listed(p->members->buffer, "setrecursionlimit");
  p->generator_state |= p->checks_recursion;
  if (p->uses_cells) {
    p->uses_code = 1;
  }
  if (p->coroutine_info) {
    p->names_traces = p->uses_code = 1;
  }
  /* Only programs inspecting code need the grammar compiler's metadata. Keep
   * the path relative, like __file__, and never execute the byte strings. */
  if (p->generator_frames) {
    emit(p, "$generatorState.frames=$generatorFrames;\n");
  }
  if (p->uses_code) {
    for (PyModule *m = main; m; m = m->next) {
      if (m->library || !m->body) {
        continue;
      }
      Source description = *m->source;
      description.path = short_path(p, m->path);
      p->source = &description;
      Tree *data = parse_request(p, PY_CODE);
      p->source = main->source;
      emit(p, "const $codes%u=$codeInfo.add(%u,%s);\n", m->id, m->id,
           text(data, "metadata"));
      m->closures = field(data, "scope");
    }
  }
  for (PyModule *m = main->next; m; m = m->next) {
    define_module(p, m);
  }
  PyModule *warnings = find_module(p, "warnings");
  if (warnings && warnings->library) {
    warning_locations(p, main, warnings);
  }
  for (PyModule *m = main->next; m; m = m->next) {
    if (!m->library && warnings) {
      emit(p, "$lib__warnings.$files=true;\n");
      break;
    }
  }
  if (lookup(p->scope, "__annotations__")) {
    emit(p, "$v___annotations__=new Map();\n");
  }
  if (p->uses_builtins) {
    builtins_module(p);
    if (p->all_members || listed(p->members->buffer, "displayhook")) {
      emit(p, "$sys_displayhook.$builtins=$builtins;\n");
    }
  }
  if (p->uses_namespace || p->finds_modules) {
    module_object(p, main);
    emit(p, ");\n");
  }
  size_t entry_start = 0;
  if (entry) {
    if (view) {
      /* A window draws again after changes. Run the module body only once. */
      emit(p, "let $started=false;\nexport function zx_view(){"
              "if(!$started){$started=true;$start();}return $v_zx_view();}\n"
              "function $start(){\n");
    } else {
      emit(p, "export %sfunction main(){\n", p->async_entry ? "async " : "");
    }
    if (p->site_builtins) {
      install_site_builtins(p);
    }
    entry_start = p->generated->length;
    emit(p, "%*s\n", (int)sizeof DESCRIBE - 1, "");
  }
  block(p, body);
  if (entry) {
    emit(p, "}\n");
    if (p->finds_modules) {
      module_table(p);
    }
  } else {
    for (Binding *b = main->scope.bindings; b; b = b->next) {
      emit(p, "export {$v_%s as %s};\n", b->name, b->name);
    }
  }
  if (p->awaits_cancellable) {
    const char *root =
        p->compiler_root && *p->compiler_root ? p->compiler_root : getenv("ZIRAN_ROOT");
    emit(p->imports,
         "import {cancellable as $cancellable} from '%s/modules/python/asyncio.c';\n",
         root);
  }
  size_t helpers = link_intrinsics(p, entry_start);
  p->generated->text = p->buffer;
  Node *root = source_parse(p->generated, 0);
  if (root) {
    if (p->projection) {
      char name[64];
      snprintf(name, sizeof name, "$module%u_native", p->projection_id);
      for (Node *n = root->items; n; n = n->next) {
        if (n->kind != N_IMPORT || !n->items || strcmp(n->items->text, "*") ||
            strcmp(n->items->a->text, name)) {
          continue;
        }
        for (Binding *b = p->projection; b; b = b->next) {
          Node *key = source_node(p->generated, N_STRING, n->start);
          key->text = b->name;
          key->next = n->items->c;
          n->items->c = key;
        }
      }
    }
    python_prune_absent(root, helpers);
    python_selectors(root, "$method", "name", 1);
    python_selectors(root, "$compare", "op", 0);
    python_selectors(root, "$binary", "op", 0);
    python_prune_helpers(p->arena, root, helpers);
  }
  return root;
}

const Language python_language = {
    .parse = python_parse,
#if defined(__linux__) && !defined(ZIRAN_COMPILER_ZX)
    .finish = python_parser_finish,
    .wait = python_parser_wait,
#endif
};
