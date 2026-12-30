/* Link a finished ZX graph. Imports are resolved before tracing so shared
 * packages have one set of globals, including when several libraries use them. */
#include "../core/frontend.h"
#include "../core/methods.h"
#include "../core/regexp.h"
#include "../driver/packages/packages.h"
#include "../semantics/types/type_records.h"
#include "../frontends/c99/c99.h"
#include "../frontends/lua/lua.h"
#include "encode.h"
#include "parents.h"
#include "../../zx/ops01.h"
#include "../../zx/host_bindings.h"
#include "../../zx/image.h"
#include "../../zx/link_strings.h"
#include <stdlib.h>
#include <string.h>

#define EXTERNAL "@external/"

struct PackageBinding {
  uint32_t module;
  SourceModule *target;
  struct PackageBinding *next;
};

SourceModule **frontend_package_imports(Frontend *f, ZxRuntime *input) {
  ZxProgram *p = &input->program;
  SourceModule **targets = source_alloc(&f->arena, p->module_count * sizeof *targets);
  for (uint32_t i = 0; i < p->module_count; i++) {
    char *id = zx_to_utf8(input, p->strings[p->modules[i].id]);
    if (!strncmp(id, EXTERNAL, sizeof(EXTERNAL) - 1)) {
      const char *name = id + sizeof(EXTERNAL) - 1;
      if (i == p->root || !package_subpath(name)) {
        zx_error("invalid external package reference: %s", name);
      }
      targets[i] = frontend_load_path(f, package_resolve(f, name, PACKAGE_SOURCE), 1);
    }
    free(id);
  }
  return targets;
}

/* Whether MODULE is a file of another package inside a package's image. Two
 * packages can hold the same file, and an app merges their copies only when they
 * are equal: what such a file compiles to must not depend on the rest of its
 * image. */
int frontend_shared_file(const Frontend *f, uint32_t module) {
  static const char scheme[] = "package://";
  const ZxProgram *p = &f->runtime->program;
  const ZxHeap *id = p->strings[p->modules[module].id].heap;
  size_t i = 0;
  while (scheme[i] && i < id->length && id->text[i] == (unsigned char)scheme[i]) {
    i++;
  }
  return f->package_entry && !scheme[i];
}

/* The imported image that brought MODULE into the program. An image's own root
 * comes after the modules it holds. */
const char *frontend_image_of(Frontend *f, uint32_t module) {
  const SourceModule *image = NULL;
  for (const SourceModule *m = f->modules; m; m = m->next) {
    const char *extension = strrchr(m->path, '.');
    if (m->index >= (int64_t)module && extension && !strcmp(extension, ".zx") &&
        (!image || m->index < image->index)) {
      image = m;
    }
  }
  return image ? image->path : "another image";
}

void frontend_bind_package(Frontend *f, uint32_t module, SourceModule *target) {
  struct PackageBinding *binding = source_alloc(&f->arena, sizeof *binding);
  *binding = (struct PackageBinding){module, target, f->bindings};
  f->bindings = binding;
}

void frontend_link_strings(ZxInstruction op, uint32_t *map, uint32_t count,
                           int relocate) {
  zx_link_strings(op, map, count, relocate);
}

typedef struct LiteralInit {
  struct LiteralInit *next;
  uint32_t first, store;
} LiteralInit;

typedef struct {
  int local, effect, live, dirty, c, early_init, list;
  int adapter; /* Of the SDK, so its strings ask for nothing. */
  int library; /* Of the SDK and in C: it calls the methods of lists by their number. */
  int python;  /* Python's own code: its frontend knows which dictionaries it makes. */
  int image;   /* From an image that the program imports, not from source. */
  LiteralInit *literals;
  SourceInitializer *initializers;
  const char *package;
  uint32_t *target_slots, target;
  unsigned char *slots, *pairs, *callbacks;
  /* Start code that alone gives no reason to keep the module: it sets a variable that
   * may have no reader, or installs libraries for the module's other code. */
  unsigned char *needless;
} Module;

/* An import can require initialization without reading any exported slot. */
typedef struct Dependency {
  uint32_t module;
  struct Dependency *next;
} Dependency;

typedef struct {
  Frontend *frontend;
  ZxProgram *program;
  Module *modules;
  unsigned char *live, *services;
  unsigned char **omitted;
  Dependency **dependencies;
  uint32_t *queue, end;
  int external;
  /* The RegExp library, the parts of it that each string and each of its exports
   * asks for, and those that live code has asked for. */
  uint32_t regexp;
  uint16_t *regexp_strings, *regexp_slots;
  uint32_t text_method; /* toString. */
  uint32_t c_static;    /* Lazy C static storage accessor. */
  /* Which strings name methods of plain values, and the methods that live code outside
   * the language's own modules has named. */
  unsigned char *method_strings, named[SOURCE_METHOD_COUNT];
  uint32_t method_names[SOURCE_METHOD_COUNT];
  unsigned regexp_parts;
  uint32_t json_mark; /* The name $zx_json. */
  uint32_t own_list;  /* The method list of a library's image; 0 without one. */
  uint32_t start;     /* The file LIBRARY_START_ID; 0 without one. */
  unsigned char listed[SOURCE_TABLE_FILL]; /* By core number. */
  unsigned char parents[128];              /* Kinds of values whose parent is needed. */
  int needs_parents;          /* The library at parents_path has to be loaded. */
  unsigned char **part_calls; /* By instruction: the maker's part that it adds. */
  unsigned parts;             /* The parts that the image has. */
} Link;

/* Images carry no source-language types. A package stub matches its source
 * host by export name and, when the stub has one, its static slot tag. */
static int compatible_export(ZxExport old, ZxExport current) {
  return old.type == UINT8_MAX || old.type == current.type;
}

/* Parameters of the function that EXPORT publishes, or -1 when none has its name. */
static int64_t export_arity(const ZxProgram *p, uint32_t module, ZxExport export) {
  for (uint32_t i = 0; i < p->function_count; i++) {
    if (p->functions[i].module == module && p->functions[i].name == export.name) {
      return p->functions[i].arity;
    }
  }
  return -1;
}

/* An image can hold a copy of a file from another version of its package. */
static void stale_image(Link *link, struct PackageBinding *b, ZxExport export,
                        const char *problem) {
  Frontend *f = link->frontend;
  ZxProgram *p = link->program;
  zx_error("%s holds another version of %s, whose %s %s here; update the package",
           frontend_image_of(f, b->module),
           zx_to_utf8(f->runtime, p->strings[p->modules[b->module].id]),
           zx_to_utf8(f->runtime, p->strings[export.name]), problem);
}

static void resolve_packages(Link *link) {
  Frontend *f = link->frontend;
  ZxProgram *p = link->program;
  for (struct PackageBinding *b = f->bindings; b; b = b->next) {
    Module *m = &link->modules[b->module];
    m->target = b->target->index;
    ZxModule *stub = &p->modules[b->module], *host = &p->modules[m->target];
    m->target_slots =
        source_alloc(&f->arena, (stub->slots + (size_t)1) * sizeof(uint32_t));
    for (uint32_t i = 0; i < stub->export_count; i++) {
      ZxExport e = stub->exports[i];
      uint32_t j = 0;
      while (j < host->export_count && host->exports[j].name != e.name) {
        j++;
      }
      if (j == host->export_count) {
        stale_image(link, b, e, "does not exist");
      }
      if (!compatible_export(e, host->exports[j])) {
        stale_image(link, b, e, "has another type");
      }
      int64_t before = export_arity(p, b->module, e);
      int64_t now = export_arity(p, m->target, host->exports[j]);
      if (before != now && before >= 0 && now >= 0) {
        stale_image(link, b, e, "takes another number of arguments");
      }
      m->target_slots[e.slot] = host->exports[j].slot + 1;
    }
  }
  if (!f->bindings) {
    return;
  }
  for (uint32_t i = 0; i < p->function_count; i++) {
    ZxFunction *fn = &p->functions[i];
    if (link->modules[fn->module].target_slots) {
      continue; /* The replaced initializer and its private globals are discarded. */
    }
    for (uint32_t j = 0; j < fn->length; j++) {
      ZxInstruction op = fn->code[j];
      if (op.op != ZX_OP_GLOBAL_GET && op.op != ZX_OP_GLOBAL_SET) {
        continue;
      }
      uint32_t *a = op.args + (op.op == ZX_OP_GLOBAL_GET);
      if (a[0] >= p->module_count || a[1] >= p->modules[a[0]].slots) {
        zx_error("invalid global reference");
      }
      Module *m = &link->modules[a[0]];
      if (m->target_slots) {
        if (!m->target_slots[a[1]]) {
          zx_error("external reference to a private global");
        }
        a[0] = m->target;
        a[1] = m->target_slots[a[1]] - 1;
      }
    }
  }
}

/* Follow relative imports until a package boundary. Resource imports have no
 * SourceModule. They stay with the source file that owns the reference. */
static void local_imports(Link *link, SourceModule *source) {
  Module *current = &link->modules[source->index];
  if (current->local) {
    return;
  }
  current->local = 1;
  if (!source->tree) {
    return;
  }
  for (Node *n = source->tree->items; n; n = n->next) {
    if (n->kind != N_IMPORT || !n->a || (n->flags & F_TYPE_ONLY)) {
      continue;
    }
    Node *binding = n->items;
    while (binding && (binding->flags & F_TYPE_ONLY)) {
      binding = binding->next;
    }
    if (n->items && !binding) {
      continue;
    }
    for (SourceModule *dep = link->frontend->modules; dep; dep = dep->next) {
      if (dep->index < 0 || strcmp(dep->path, n->a->text)) {
        continue;
      }
      if (n->text[0] == '.' || n->text[0] == '/') {
        local_imports(link, dep);
      } else {
        Module *m = &link->modules[dep->index];
        Frontend *f = link->frontend;
        ZxValue imports = package_field(f->runtime, f->package_snapshot, "imports");
        ZxValue target = package_field(f->runtime, imports, n->text);
        m->package = target.type == ZX_STRING ? package_string(f->runtime, &f->arena,
                                                               target, "import target")
                                              : n->text;
        m->effect |= !n->items;
      }
      break;
    }
  }
}

static int pure_value(uint32_t op) {
  return op == ZX_OP_CLOSURE || op == ZX_OP_GLOBAL_GET || op == ZX_OP_STRING ||
         op == ZX_OP_RESOURCE || op == ZX_OP_BUILTIN || op == ZX_OP_NATIVE ||
         op == ZX_OP_SERVICE || op == ZX_OP_VALUE_SERVICE || op == ZX_OP_UNDEFINED ||
         op == ZX_OP_NUMBER || op == ZX_OP_BOOLEAN || op == ZX_OP_NULL;
}

/* An unused catalog can otherwise retain every imported picture and callback.
 * Walk backwards only through a closed, straight-line literal expression.
 * Its intermediates must have exactly one producer and one consumer. No calls,
 * property reads, spreads or writes to other objects are eligible. */
static void index_literals(Arena *arena, Module *m, const ZxFunction *fn,
                           uint32_t module, uint32_t slots, const uint32_t *uses,
                           const unsigned char *target) {
  uint32_t *wanted = NULL;
  for (uint32_t end = 1; end < fn->length; end++) {
    ZxInstruction set = fn->code[end];
    uint32_t kind = fn->code[end - 1].op;
    if (set.op != ZX_OP_GLOBAL_SET || set.args[0] != module || set.args[1] >= slots ||
        set.args[2] >= fn->registers || (kind != ZX_OP_ARRAY && kind != ZX_OP_OBJECT)) {
      continue;
    }
    if (!wanted) {
      wanted = source_alloc(arena, fn->registers * sizeof *wanted);
    }
    /* The store PC doubles as a unique marker, including after a rejected span. */
    wanted[set.args[2]] = end;
    uint32_t pending = 1, first = end;
    while (pending && first && !target[first]) {
      ZxInstruction op = fn->code[--first];
      int array = op.op == ZX_OP_ARRAY, object = op.op == ZX_OP_OBJECT;
      if ((!array && !object && !pure_value(op.op)) ||
          (op.op == ZX_OP_CLOSURE && op.count != 2)) {
        break;
      }
      uint32_t reg = op.args[0];
      if (reg >= fn->registers || wanted[reg] != end || uses[reg] != 2) {
        break;
      }
      wanted[reg] = 0;
      pending--;
      if (array || object) {
        uint32_t step = object ? 2 : 1;
        for (uint32_t i = step; i < op.count; i += step) {
          if (op.args[i] < fn->registers) {
            wanted[op.args[i]] = end;
          }
          pending++;
        }
      }
    }
    if (!pending) {
      LiteralInit *span = source_alloc(arena, sizeof *span);
      *span = (LiteralInit){m->literals, first, end};
      m->literals = span;
      memset(m->pairs + first, 2, end - first + 1);
    }
  }
}

/* Only omit a producer and its own global store if no other instruction
 * consumes the register and control cannot enter at the store. C's initializer
 * publishes its closures in a straight-line prefix before clearing temporaries. */
static void analyze_init(Link *link, uint32_t index, uint32_t c_init) {
  ZxProgram *p = link->program;
  Module *m = &link->modules[index];
  ZxFunction *fn = &p->functions[p->modules[index].init];
  Arena *arena = &link->frontend->arena;
  m->pairs = source_alloc(arena, fn->length);
  int c = fn->name == c_init;
  m->c = c;
  uint32_t *uses = source_alloc(arena, fn->registers * sizeof *uses);
  unsigned char *target = source_alloc(arena, fn->length);
  uint32_t declarations = UINT32_MAX;
  for (uint32_t i = 0; i < fn->length; i++) {
    ZxInstruction op = fn->code[i];
    if (op.op == ZX_OP_JUMP || op.op == ZX_OP_BRANCH) {
      if (c && declarations == UINT32_MAX && op.op == ZX_OP_BRANCH) {
        declarations = i + 1;
      }
      uint32_t dest = op.args[op.op == ZX_OP_BRANCH];
      if (dest >= fn->length) {
        zx_error("invalid initializer jump");
      }
      target[dest] = 1;
    }
    if (c) {
      continue;
    }
    uint32_t first = op.op == ZX_OP_GLOBAL_SET ? 2 : 0;
    uint32_t limit = pure_value(op.op) && op.op != ZX_OP_CLOSURE ? 1 : op.count;
    for (uint32_t k = first; k < limit; k++) {
      if ((op.op != ZX_OP_CLOSURE || k != 1) && (op.op != ZX_OP_OBJECT || !(k & 1)) &&
          op.args[k] < fn->registers) {
        uses[op.args[k]]++;
      }
    }
  }
  if (!c) {
    index_literals(arena, m, fn, index, p->modules[index].slots, uses, target);
  }
  int prefix = c;
  for (uint32_t i = 0; i < fn->length; i++) {
    /* The typed guard can take several instructions. Its branch starts the
     * generated declaration prefix; an instruction count is not an ABI. */
    if (c && i < declarations) {
      continue;
    }
    if (m->pairs[i]) {
      continue;
    }
    ZxInstruction op = fn->code[i];
    if (i + 1 < fn->length && pure_value(op.op) && !target[i + 1]) {
      ZxInstruction set = fn->code[i + 1];
      uint32_t reg = op.args[0];
      if (set.op == ZX_OP_GLOBAL_SET && set.args[0] == index &&
          set.args[1] < p->modules[index].slots && set.args[2] == reg &&
          reg < fn->registers &&
          ((prefix && op.op == ZX_OP_CLOSURE) || (!c && uses[reg] == 2))) {
        m->pairs[i] = 1;
        i++;
        continue;
      }
    }
    prefix = 0;
    if (m->needless && m->needless[i]) {
      continue;
    }
    if (!c && op.op != ZX_OP_UNDEFINED && op.op != ZX_OP_RETURN &&
        op.op != ZX_OP_LINE) {
      m->effect = 1;
    }
  }
}

static void mark_function(Link *link, uint32_t function) {
  if (function >= link->program->function_count) {
    zx_error("invalid linked function");
  }
  if (!link->live[function]) {
    link->live[function] = 1;
    link->modules[link->program->functions[function].module].dirty = 1;
    link->queue[link->end++] = function;
  }
}

static void mark_module(Link *link, uint32_t index) {
  Module *m = &link->modules[index];
  if (m->live) {
    return;
  }
  m->live = 1;
  if (m->package) {
    return;
  }
  if (link->external && !m->local) {
    zx_error("cannot externalize indirect private dependency %s",
             zx_to_utf8(link->frontend->runtime,
                        link->program->strings[link->program->modules[index].id]));
  }
  mark_function(link, link->program->modules[index].init);
  /* Only the table of parents names the functions that make them. */
  const ZxProgram *p = link->program;
  for (uint32_t i = 0; i < p->parent_count; i++) {
    uint32_t initializer = p->parents[i].initializer;
    if (initializer < p->function_count && p->functions[initializer].module == index) {
      mark_function(link, initializer);
    }
  }
}

/* A service provider can call its portable zx_<service>_* entry points by
 * name. These references are invisible to the instruction graph. Keep the
 * matching ABI only on reachable modules for services the app opens. */
static void mark_service(Link *link, uint32_t id) {
  ZxProgram *p = link->program;
  if (id >= p->string_count) {
    zx_error("invalid service name");
  }
  if (link->services[id]) {
    return;
  }
  link->services[id] = 1;
  ZxHeap *service = p->strings[id].heap;
  for (uint32_t i = 0; i < p->module_count; i++) {
    Module *m = &link->modules[i];
    if (m->target_slots || (link->external && !m->local)) {
      continue;
    }
    ZxModule *module = &p->modules[i];
    for (uint32_t j = 0; j < module->export_count; j++) {
      ZxExport e = module->exports[j];
      ZxHeap *name = p->strings[e.name].heap;
      const uint16_t *text = name->text;
      if (e.type != ZX_FUNCTION || name->length <= service->length + 4 ||
          text[0] != 'z' || text[1] != 'x' || text[2] != '_' ||
          text[service->length + 3] != '_') {
        continue;
      }
      size_t n = 0;
      while (n < service->length &&
             text[n + 3] == (service->text[n] == '-' ? '_' : service->text[n])) {
        n++;
      }
      if (n == service->length) {
        m->slots[e.slot] = 1;
        m->callbacks[j] = 1;
        m->dirty = 1;
      }
    }
  }
}

/* Start code that waits for a request can be in any module. */
static void look_again(Link *link) {
  for (uint32_t i = 0; i < link->program->module_count; i++) {
    link->modules[i].dirty |= link->modules[i].initializers != NULL;
  }
}

/* Adds PARTS of the RegExp class. */
static void ask_regexp(Link *link, unsigned parts) {
  if (parts & ~link->regexp_parts) {
    link->regexp_parts |= parts;
    look_again(link);
  }
}

static void ask_method(Link *link, uint32_t name) {
  link->method_strings[name] = 0;
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    link->named[i] |= link->method_names[i] == name;
  }
  look_again(link);
}

/* Whether a package can hand a dictionary to Python: it makes a Map, it marks a
 * function whose records become dictionaries, or a host can. */
static int gives_maps(const Link *link, ZxInstruction op) {
  return op.op == ZX_OP_NATIVE ||
         (op.op == ZX_OP_BUILTIN && op.args[1] == ZX_BUILTIN_MAP) ||
         (op.op == ZX_OP_STRING && op.args[1] == link->json_mark);
}

/* The standard C host operations in modules/host/clib.c consume arguments
 * and return values directly. None looks up program exports by name. Do not
 * extend this to the host namespace as a whole or to arbitrary providers. */
static int clib_binding(const ZxHeap *name) {
  static const char *const operations[] = {
      "stream",    "stream_info", "fopen",    "tmpfile",  "popen",
      "fclose",    "fflush",      "fwrite",   "fseek",    "setvbuf",
      "fread",     "fgets",       "fscanf",   "fpeek",    "remove",
      "rename",    "tmpnam",      "getenv",   "system",   "exit",
      "setlocale", "localtime",   "identity", "terminal", "interfaces"};
  for (size_t i = 0; i < sizeof operations / sizeof *operations; i++) {
    char full[32];
    snprintf(full, sizeof full, "host.%s", operations[i]);
    if (zx_name_is(name, full)) {
      return 1;
    }
  }
  return 0;
}

/* These two SDK time requests read numbers or a zone key and return data.
 * Neither clock_request nor zone_file looks up program exports. Keep other
 * providers conservative, including names that share the same prefix. */
static int time_data_binding(const ZxHeap *name) {
  return zx_name_is(name, "time.clock") || zx_name_is(name, "time.zoneFile");
}

/* Only these operations can introduce a dependency in trace_op. Function
 * positions come from the same list as the reader. A short arithmetic or
 * unary instruction has no function even though its opcode admits one. */
enum { TRACE_OTHER = 255 };

#define FUNCTION_POSITION(name, index) [ZX_OP_##name] = index,
static const unsigned char trace_operands[] = {
    ZX_FUNCTION_OPERANDS(FUNCTION_POSITION)[ZX_OP_GLOBAL_GET] = TRACE_OTHER,
    [ZX_OP_GLOBAL_SET] = TRACE_OTHER,
    [ZX_OP_NATIVE] = TRACE_OTHER,
    [ZX_OP_SERVICE] = TRACE_OTHER,
    [ZX_OP_VALUE_SERVICE] = TRACE_OTHER,
    [ZX_OP_STRING] = TRACE_OTHER,
    [ZX_OP_METHOD] = TRACE_OTHER,
    [ZX_OP_METHOD_SPREAD] = TRACE_OTHER,
    [ZX_OP_OBJECT] = TRACE_OTHER,
    [ZX_OP_BUILTIN] = TRACE_OTHER,
};
#undef FUNCTION_POSITION

static void trace_op(Link *link, uint32_t module, ZxInstruction op) {
  if (link->frontend->python_without_maps && !link->modules[module].python &&
      gives_maps(link, op)) {
    link->frontend->python_maps = 1;
  }
  uint32_t name = op.op == ZX_OP_STRING                                   ? op.args[1]
                  : op.op == ZX_OP_METHOD || op.op == ZX_OP_METHOD_SPREAD ? op.args[2]
                                                                          : UINT32_MAX;
  if (link->regexp_strings && name != UINT32_MAX && !link->modules[module].adapter) {
    ask_regexp(link, link->regexp_strings[name]);
  }
  if (link->method_strings && name != UINT32_MAX && link->method_strings[name] &&
      !link->modules[module].adapter) {
    ask_method(link, name);
  }
  /* The language's own code calls toString of values it knows nothing about, as the
   * console does to show a pattern. */
  if (link->regexp_strings && name == link->text_method &&
      (op.op == ZX_OP_METHOD || op.op == ZX_OP_METHOD_SPREAD)) {
    ask_regexp(link, REGEXP_TEXT);
  }
  /* The keys of a literal, as in { flags: {...} } for defineProperties. */
  if (link->regexp_strings && op.op == ZX_OP_OBJECT && !link->modules[module].adapter) {
    for (uint32_t i = 1; i + 1 < op.count; i += 2) {
      ask_regexp(link, link->regexp_strings[op.args[i]]);
    }
  }
  const uint32_t *function = zx_function_operand(op.op, op.args, op.count);
  if (op.op == ZX_OP_NATIVE) {
    const ZxHeap *binding = link->program->strings[op.args[1]].heap;
    if (clib_binding(binding) || time_data_binding(binding)) {
      return;
    }
    /* Arbitrary host code can look up exports by name through zx_export. The
     * JavaScript library serves compiled code only. */
    for (uint32_t i = 0; i < link->program->module_count; i++) {
      Module *m = &link->modules[i];
      ZxModule *module = &link->program->modules[i];
      if (!m->c || m->target_slots || m->adapter) {
        continue;
      }
      for (uint32_t j = 0; j < module->export_count; j++) {
        m->slots[module->exports[j].slot] = 1;
      }
      m->dirty = 1;
    }
  } else if (op.op == ZX_OP_SERVICE || op.op == ZX_OP_VALUE_SERVICE) {
    mark_service(link, op.args[1]);
  } else if (function) {
    uint32_t id = *function;
    mark_function(link, id);
    uint32_t owner = link->program->functions[id].module;
    if (link->modules[owner].c && link->program->modules[owner].init == id) {
      link->modules[owner].early_init = 1;
    }
  } else if (op.op == ZX_OP_GLOBAL_GET || op.op == ZX_OP_GLOBAL_SET) {
    uint32_t *a = op.args + (op.op == ZX_OP_GLOBAL_GET);
    if (a[0] >= link->program->module_count ||
        a[1] >= link->program->modules[a[0]].slots) {
      zx_error("invalid linked global");
    }
    mark_module(link, a[0]);
    Module *m = &link->modules[a[0]];
    if (link->regexp_slots && a[0] == link->regexp && module != a[0]) {
      ask_regexp(link, link->regexp_slots[a[1]]);
    }
    if (!m->slots[a[1]]) {
      m->slots[a[1]] = 1;
      m->dirty = 1;
    }
  }
}

static void find_adapters(Link *link) {
  static const char scheme[] = "package://ziran/javascript/";
  /* The boundary copies only the dictionaries that Python gives it, and its own
   * dictionaries come with the code for them. The parents of plain values are made
   * from a Map that nobody gets. */
  static const char *const own[] = {"package://ziran/python/typed_import.c",
                                    "package://ziran/python/dictionary.c",
                                    "package://ziran/javascript/parents.c"};
  const ZxProgram *p = link->program;
  for (uint32_t i = 0; i < p->module_count; i++) {
    const ZxHeap *id = p->strings[p->modules[i].id].heap;
    size_t length = 0;
    while (length < sizeof scheme - 1 && length < id->length &&
           id->text[length] == (unsigned char)scheme[length]) {
      length++;
    }
    link->modules[i].adapter = length == sizeof scheme - 1;
    link->modules[i].image = 1;
    char *name = zx_to_utf8(link->frontend->runtime, p->strings[p->modules[i].id]);
    size_t end = strlen(name);
    link->modules[i].library = !link->modules[i].adapter && end > 2 &&
                               !strncmp(name, "package://ziran/", 16) &&
                               !strcmp(name + end - 2, ".c");
    for (size_t at = 0; at < sizeof own / sizeof *own; at++) {
      link->modules[i].python |= !strcmp(name, own[at]);
    }
    free(name);
  }
  for (SourceModule *m = link->frontend->modules; m; m = m->next) {
    size_t end = strlen(m->path);
    if (m->index >= 0) {
      link->modules[m->index].python |= python_module(m);
      link->modules[m->index].image = end > 3 && !strcmp(m->path + end - 3, ".zx");
    }
  }
  link->json_mark = frontend_name(link->frontend, "$zx_json");
}

/* Prepares the choice of the RegExp class's parts. A library's image can be used
 * by code that is not known yet, so it keeps them all, as does reflection. */
static void regexp_demands(Link *link, int library) {
  Frontend *f = link->frontend;
  ZxProgram *p = link->program;
  if (!f->regexp) {
    return;
  }
  link->regexp = (uint32_t)f->regexp->index;
  if (link->modules[link->regexp].target_slots) {
    link->regexp = link->modules[link->regexp].target;
  }
  link->regexp_parts = f->regexp_parts | (library ? REGEXP_ALL : 0);
  uint32_t names[REGEXP_NAMES], exports[REGEXP_EXPORTS];
  for (size_t i = 0; i < REGEXP_NAMES; i++) {
    names[i] = frontend_name(f, regexp_names[i].name);
  }
  for (size_t i = 0; i < REGEXP_EXPORTS; i++) {
    exports[i] = frontend_name(f, regexp_exports[i].name);
  }
  link->text_method = frontend_name(f, "toString");
  link->regexp_strings =
      source_alloc(&f->arena, p->string_count * sizeof *link->regexp_strings);
  /* Python uses its own compile method and never asks a pattern for its class. */
  int python = 1;
  for (SourceModule *source = f->modules; source; source = source->next) {
    python &= !source->javascript_regexp || python_module(source);
  }
  for (size_t i = 0; i < REGEXP_NAMES; i++) {
    unsigned parts = regexp_names[i].parts;
    link->regexp_strings[names[i]] =
        (uint16_t)(python && (parts & (REGEXP_CONSTRUCTOR | REGEXP_TRANSLATOR))
                       ? 0
                       : parts);
  }
  const ZxModule *module = &p->modules[link->regexp];
  link->regexp_slots =
      source_alloc(&f->arena, module->slots * sizeof *link->regexp_slots);
  for (uint32_t i = 0; i < module->export_count; i++) {
    const ZxHeap *name = p->strings[module->exports[i].name].heap;
    int installs = name->length > 7;
    for (size_t j = 0; installs && j < 7; j++) {
      installs = name->text[j] == (unsigned char)"install"[j];
    }
    link->regexp_slots[module->exports[i].slot] = installs ? 0 : REGEXP_BASE;
    for (size_t j = 0; j < REGEXP_EXPORTS; j++) {
      if (module->exports[i].name == exports[j]) {
        link->regexp_slots[module->exports[i].slot] |=
            (uint16_t)regexp_exports[j].parts;
      }
    }
  }
  for (SourceModule *source = f->modules; source; source = source->next) {
    link->regexp_parts |= source->reflects_prototypes && !python_module(source)
                              ? REGEXP_ALL & ~REGEXP_OBJECTS
                              : 0;
  }
}

#include "value_parents.h"

/* Retain all initializers with effects. A pure declaration contributes its
 * references only after some live code (or the public ABI) reads its slot. */
static void trace(Link *link, int library) {
  const unsigned char *operands = trace_operands;
  ZxProgram *p = link->program;
  for (uint32_t i = 0; i < p->module_count; i++) {
    Module *m = &link->modules[i];
    if (m->target_slots || m->list || (link->external && !m->local && !m->package)) {
      continue;
    }
    if (i == p->root || library || m->effect) {
      mark_module(link, i);
    }
    if (i == p->root || library) {
      for (uint32_t j = 0; j < p->modules[i].export_count; j++) {
        m->slots[p->modules[i].exports[j].slot] = 1;
        m->dirty = 1;
      }
      /* The entry is no export when the program starts by waiting for a module. */
      int32_t start = p->entry >= 0 ? p->entry : p->view;
      if (i == p->root && start >= 0) {
        m->slots[start] = 1;
        m->dirty = 1;
      }
    }
  }
  uint32_t cursor = 0;
  int pending;
  do {
    while (cursor < link->end) {
      uint32_t id = link->queue[cursor++];
      ZxFunction *fn = &p->functions[id];
      mark_module(link, fn->module);
      for (Dependency *dep = link->dependencies[id]; dep; dep = dep->next) {
        mark_module(link, dep->module);
        link->modules[dep->module].dirty = 1;
      }
      Module *m = &link->modules[fn->module];
      int init = id == p->modules[fn->module].init;
      for (uint32_t j = 0; j < fn->length; j++) {
        if (link->omitted[id] && link->omitted[id][j]) {
          continue;
        }
        if (init && m->pairs[j]) {
          j += m->pairs[j] == 1;
        } else if (fn->code[j].op < sizeof trace_operands && operands[fn->code[j].op]) {
          trace_op(link, fn->module, fn->code[j]);
        }
      }
    }
    pending = 0;
    for (uint32_t i = 0; i < p->module_count; i++) {
      Module *m = &link->modules[i];
      if (!m->live || !m->dirty || m->package) {
        continue;
      }
      m->dirty = 0;
      pending = 1;
      for (SourceInitializer *span = m->initializers; span; span = span->next) {
        unsigned char *omitted = link->omitted[span->function];
        int demanded =
            span->slot != UINT32_MAX ? m->slots[span->slot]
            : span->regexp_parts
                ? (link->regexp_parts & span->regexp_parts) &&
                      (span->regexp_parts == REGEXP_BASE ||
                       !(~link->regexp_parts & (REGEXP_BASE | REGEXP_OBJECTS)))
            : span->method ? link->named[span->method - 1]
                           : span->demanded_function != UINT32_MAX &&
                                 link->live[span->demanded_function];
        if (link->live[span->function] && demanded && omitted[span->first]) {
          memset(omitted + span->first, 0, span->end - span->first);
          ZxFunction *body = &p->functions[span->function];
          for (uint32_t j = span->first; j < span->end; j++) {
            trace_op(link, body->module, body->code[j]);
          }
        }
      }
      ZxFunction *fn = &p->functions[p->modules[i].init];
      for (LiteralInit *span = m->literals; span; span = span->next) {
        if (m->pairs[span->first] && m->slots[fn->code[span->store].args[1]]) {
          memset(m->pairs + span->first, 0, span->store - span->first + 1);
          for (uint32_t j = span->first; j < span->store; j++) {
            trace_op(link, fn->module, fn->code[j]);
          }
        }
      }
      for (uint32_t j = 0; j < fn->length; j++) {
        if (m->pairs[j] == 1 && m->slots[fn->code[j + 1].args[1]]) {
          m->pairs[j] = 0;
          trace_op(link, fn->module, fn->code[j]);
        }
      }
    }
    if (!pending && cursor == link->end) {
      demand_parents(link);
    }
  } while (pending || cursor < link->end);
}

/* Tentatively remove private record fields before tracing slot demand. If
 * reachable reflection observes locals or captures, restore the full records
 * and trace the added loads. A dead reflection helper is not an observer. */
static int private_records(Link *link, int restore) {
  int changed = 0;
  Arena *arena = &link->frontend->arena;
  for (SourceModule *source = link->frontend->modules; source; source = source->next) {
    for (SourcePrivateRecord *record = source->private_records; record;
         record = record->next) {
      if (!record->used) {
        continue;
      }
      ZxFunction *fn = &link->program->functions[record->function];
      ZxInstruction *object = &fn->code[record->object];
      if (object->op != ZX_OP_OBJECT) {
        zx_error("invalid compiler private record");
      }
      if (!link->omitted[record->function]) {
        link->omitted[record->function] = source_alloc(arena, fn->length);
      }
      unsigned char *omitted = link->omitted[record->function];
      uint32_t count = 1;
      for (uint32_t i = 0; i < record->count; i++) {
        if (!record->used[i]) {
          changed = 1;
          omitted[record->loads[i]] = restore ? 0 : 2;
          if (!restore) {
            continue;
          }
          if (link->live[record->function]) {
            trace_op(link, fn->module, fn->code[record->loads[i]]);
          }
        }
        object->args[count++] = record->arguments[1 + i * 2];
        object->args[count++] = record->arguments[2 + i * 2];
      }
      object->count = count;
    }
  }
  return changed;
}

static int observes_private_records(const Link *link) {
  const ZxProgram *p = link->program;
  for (uint32_t i = 0; i < p->function_count; i++) {
    if (!link->live[i]) {
      continue;
    }
    const ZxFunction *fn = &p->functions[i];
    for (uint32_t j = 0; j < fn->length; j++) {
      const ZxInstruction *op = &fn->code[j];
      if ((!link->omitted[i] || !link->omitted[i][j]) && op->op == ZX_OP_BUILTIN &&
          (op->args[1] == ZX_BUILTIN_FRAME_LOCAL ||
           op->args[1] == ZX_BUILTIN_SET_FRAME_LOCAL ||
           op->args[1] == ZX_BUILTIN_CAPTURE ||
           op->args[1] == ZX_BUILTIN_SET_CAPTURE)) {
        return 1;
      }
    }
  }
  return 0;
}

static void trim_init(Arena *arena, ZxFunction *fn, const unsigned char *pairs) {
  uint32_t *pc = source_alloc(arena, fn->length * sizeof *pc);
  uint32_t n = 0;
  for (uint32_t i = 0; i < fn->length; i++) {
    pc[i] = n;
    if (pairs[i]) {
      uint32_t count = pairs[i] == 1 ? 2 : 1;
      zx_release_operands(fn, i, i + count);
      if (count == 2) {
        pc[++i] = n;
      }
    } else {
      if (fn->code_lines) {
        fn->code_lines[n] = fn->code_lines[i];
      }
      fn->code[n++] = fn->code[i];
    }
  }
  fn->length = n;
  for (uint32_t i = 0; i < n; i++) {
    ZxInstruction op = fn->code[i];
    if (op.op == ZX_OP_BRANCH || op.op == ZX_OP_JUMP) {
      uint32_t *dest = op.args + (op.op == ZX_OP_BRANCH);
      *dest = pc[*dest];
    }
  }
}

static void link_op(ZxFunction *fn, uint32_t op, uint32_t count, const uint32_t *args) {
  ZxInstruction *code = &fn->code[fn->length++];
  *code = (ZxInstruction){op, count, malloc((count ? count : 1) * sizeof *args)};
  if (!code->args) {
    zx_error("out of memory");
  }
  memcpy(code->args, args, count * sizeof *args);
}

/* A start function of two instructions; the first can name a string. */
static ZxFunction start_function(uint32_t module, uint32_t name, uint32_t first,
                                 uint32_t count, uint32_t last) {
  ZxFunction fn = {.module = module,
                   .name = name,
                   .result = ZX_VOID,
                   .registers = 1,
                   .code = calloc(2, sizeof(ZxInstruction)),
                   .parameters = calloc(1, 1)};
  if (!fn.code || !fn.parameters) {
    zx_error("out of memory");
  }
  link_op(&fn, first, count, (uint32_t[]){0, name});
  link_op(&fn, last, 1, (uint32_t[]){0});
  return fn;
}

/* An unlinked library must fail explicitly if started by an ordinary runner.
 * The host compiler consumes this contract and discards the entire stub. */
static void external_module(Link *link, uint32_t index) {
  Frontend *f = link->frontend;
  Module *m = &link->modules[index];
  ZxModule *module = &link->program->modules[index];
  char *name = source_alloc(&f->arena, sizeof(EXTERNAL) + strlen(m->package));
  strcpy(name, EXTERNAL);
  strcat(name, m->package);
  module->source = module->id = frontend_name(f, name);
  uint32_t n = 0;
  for (uint32_t i = 0; i < module->export_count; i++) {
    ZxExport e = module->exports[i];
    if (m->slots[e.slot]) {
      module->exports[n++] = e;
      m->slots[e.slot] = 2;
    }
  }
  for (uint32_t j = 0; j < module->slots; j++) {
    if (m->slots[j] == 1) {
      zx_error("cannot externalize private slot of %s", m->package);
    }
  }
  module->export_count = n;
  ZxFunction *fn = &link->program->functions[module->init];
  compiler_dispose_function(fn);
  *fn = start_function(index, module->id, ZX_OP_STRING, 2, ZX_OP_THROW);
  link->live[module->init] = 1;
}

/* Share identical named C helper bodies while retaining a separate closure
 * in each module. Direct callees must themselves have equivalent bodies:
 * comparing their unit-local IDs would retain every copy of a header helper.
 * A bounded proof conservatively leaves recursive or very deep chains alone.
 * Never coalesce initializers or closures. Explicit global accesses may share
 * only when their absolute module and slot operands are identical. */
typedef struct BodyPair {
  uint32_t left, right;
  struct BodyPair *next;
} BodyPair;

typedef struct {
  Link *link;
  BodyPair **buckets;
  uint32_t count;
} BodyProof;

static int same_body(BodyProof *proof, const ZxFunction *a, const ZxFunction *b,
                     unsigned depth) {
  const Link *link = proof->link;
  if (!depth || a->name != b->name) {
    return 0;
  }
  if (a->length != b->length || a->arity != b->arity || a->result != b->result ||
      a->locals != b->locals || a->registers != b->registers ||
      a->captures != b->captures || a->source_line != b->source_line ||
      (a->arity && memcmp(a->parameters, b->parameters, a->arity))) {
    return 0;
  }
  uint32_t left_id = (uint32_t)(a - link->program->functions);
  uint32_t right_id = (uint32_t)(b - link->program->functions);
  uint32_t bucket = (left_id * 16777619u ^ right_id) % proof->count;
  for (BodyPair *pair = proof->buckets[bucket]; pair; pair = pair->next) {
    if (pair->left == left_id && pair->right == right_id) {
      return 1;
    }
  }
  for (uint32_t i = 0; i < a->length; i++) {
    ZxInstruction x = a->code[i], y = b->code[i];
    if (x.op == ZX_OP_CLOSURE || x.op != y.op || x.count != y.count) {
      return 0;
    }
    for (uint32_t j = 0; j < x.count; j++) {
      if (x.args[j] == y.args[j]) {
        continue;
      }
      if (zx_function_operand(x.op, x.args, x.count) != x.args + j ||
          x.args[j] >= link->program->function_count ||
          y.args[j] >= link->program->function_count) {
        return 0;
      }
      const ZxFunction *left = &link->program->functions[x.args[j]];
      const ZxFunction *right = &link->program->functions[y.args[j]];
      if (!link->modules[left->module].c || !link->modules[right->module].c ||
          !same_body(proof, left, right, depth - 1)) {
        return 0;
      }
    }
  }
  /* Remember successful subproofs so a shared helper DAG is walked once,
   * rather than expanding every repeated direct-call path. */
  BodyPair *pair = source_alloc(&link->frontend->arena, sizeof *pair);
  *pair = (BodyPair){left_id, right_id, proof->buckets[bucket]};
  proof->buckets[bucket] = pair;
  return 1;
}

/* Resources are immutable. Independent packages may carry the same payload
 * under different paths. Relocate their live references to the first copy.
 * Sample the payload for indexing only. Equality always checks every byte. */
static void compact_resources(Arena *arena, ZxProgram *p, uint32_t *map) {
  uint32_t count = p->resource_count, kept = 0;
  if (!count) {
    return;
  }
  uint32_t *heads = source_alloc(arena, (size_t)count * sizeof *heads);
  uint32_t *next = source_alloc(arena, (size_t)count * sizeof *next);
  for (uint32_t i = 0; i < count; i++) {
    ZxResource item = p->resources[i];
    if (map[i]) {
      uint32_t hash = (uint32_t)item.length;
      for (size_t at = 0, step = item.length / 32 + 1; at < item.length; at += step) {
        hash = (hash ^ item.bytes[at]) * 16777619u;
      }
      uint32_t bucket = hash % count;
      uint32_t slot = heads[bucket];
      while (slot) {
        const ZxResource *other = &p->resources[slot - 1];
        if (other->length == item.length && !strcmp(other->mime, item.mime) &&
            (!item.length || !memcmp(other->bytes, item.bytes, item.length))) {
          break;
        }
        slot = next[slot - 1];
      }
      if (!slot) {
        next[kept] = heads[bucket];
        heads[bucket] = kept + 1;
        map[i] = kept;
        p->resources[kept++] = item;
        continue;
      }
      map[i] = slot - 1;
    }
    free(item.mime);
    free(item.bytes);
  }
  p->resource_count = kept;
}

typedef struct {
  uint32_t count, *items;
} IndexMap;

static IndexMap index_map(Arena *arena, uint32_t count) {
  uint32_t *items = source_alloc(arena, count * sizeof *items);
  memset(items, 0xff, count * sizeof *items);
  return (IndexMap){count, items};
}

static uint32_t linked_index(IndexMap map, uint32_t old) {
  if (old >= map.count || map.items[old] == UINT32_MAX) {
    zx_error("missing linked dependency");
  }
  return map.items[old];
}

/* Both normal linking and executable subsets must relocate exactly the same
 * operands. All indices in code and exports still refer to the original image. */
static void relocate(Arena *arena, ZxProgram *p, IndexMap modules, IndexMap functions) {
  /* Binary imports merge their descriptor tables during package resolution,
     after the frontend's own refresh, so the recorded positions must be
     rebuilt here to cover what linking appended. */
  type_records_refresh_string_refs(p);
  uint32_t *strings = source_alloc(arena, p->string_count * sizeof *strings);
  uint32_t *resources = source_alloc(arena, p->resource_count * sizeof *resources);
  uint32_t nm = p->module_count, nf = p->function_count, ns = 0;

  /* Function and module maps are complete. Only references to the two pools
     being compacted need another visit. Keep their locations in arena blocks
     so a large image never needs a contiguous list of all its instructions. */
  typedef struct PoolRefs {
    struct PoolRefs *next;
    uint32_t used;
    const ZxInstruction *items[128];
  } PoolRefs;

  PoolRefs *refs = NULL;
  const unsigned char *first = zx_link_string_first;
  const unsigned char *operands = trace_operands;
  for (uint32_t i = 0; i < nf; i++) {
    ZxFunction *fn = &p->functions[i];
    fn->module = linked_index(modules, fn->module);
    strings[fn->name] = 1;
    for (uint32_t j = 0; j < fn->length; j++) {
      const ZxInstruction *op = &fn->code[j];
      uint32_t *a = op->args;
      if (op->op == ZX_OP_RESOURCE) {
        if (a[1] >= p->resource_count) {
          zx_error("invalid linked resource");
        }
        resources[a[1]] = 1;
      } else if (op->op < sizeof zx_link_string_first && first[op->op]) {
        zx_link_strings(*op, strings, p->string_count, 0);
      } else {
        unsigned pos = op->op < sizeof trace_operands ? operands[op->op] : 0;
        if (pos && pos != TRACE_OTHER && pos < op->count) {
          a[pos] = linked_index(functions, a[pos]);
        } else if (op->op == ZX_OP_GLOBAL_GET) {
          a[1] = linked_index(modules, a[1]);
        } else if (op->op == ZX_OP_GLOBAL_SET) {
          a[0] = linked_index(modules, a[0]);
        }
        continue;
      }
      if (!refs || refs->used == sizeof refs->items / sizeof *refs->items) {
        PoolRefs *block = source_alloc(arena, sizeof *block);
        block->next = refs;
        refs = block;
      }
      refs->items[refs->used++] = op;
    }
    zx_link_debug_strings(fn, strings, p->string_count, 0);
  }
  for (uint32_t i = 0; i < nm; i++) {
    ZxModule *m = &p->modules[i];
    m->init = linked_index(functions, m->init);
    strings[m->source] = strings[m->id] = 1;
    for (uint32_t j = 0; j < m->export_count; j++) {
      strings[m->exports[j].name] = 1;
    }
  }
  /* Descriptor names ride the same compaction: the recorded word positions
     carry string indices, except an anonymous record's UINT32_MAX slot. */
  for (uint32_t w = 0; w < p->descriptor_string_count; w++) {
    uint32_t pos = p->descriptor_strings[w];
    if (p->descriptors[pos] != UINT32_MAX) {
      strings[p->descriptors[pos]] = 1;
    }
  }
  parents_texts(p, strings);
  compact_resources(arena, p, resources);
  for (uint32_t i = 0; i < p->string_count; i++) {
    if (strings[i]) {
      strings[i] = ns;
      p->strings[ns++] = p->strings[i];
    }
  }
  parents_relocate(p, functions.items, functions.count, strings);
  for (uint32_t i = 0; i < nm; i++) {
    ZxModule *m = &p->modules[i];
    m->source = strings[m->source];
    m->id = strings[m->id];
    for (uint32_t j = 0; j < m->export_count; j++) {
      m->exports[j].name = strings[m->exports[j].name];
    }
  }
  for (uint32_t w = 0; w < p->descriptor_string_count; w++) {
    uint32_t pos = p->descriptor_strings[w];
    if (p->descriptors[pos] != UINT32_MAX) {
      p->descriptors[pos] = strings[p->descriptors[pos]];
    }
  }
  for (uint32_t i = 0; i < nf; i++) {
    ZxFunction *fn = &p->functions[i];
    fn->name = strings[fn->name];
    zx_link_debug_strings(fn, strings, p->string_count, 1);
  }
  for (; refs; refs = refs->next) {
    for (uint32_t i = 0; i < refs->used; i++) {
      const ZxInstruction *op = refs->items[i];
      if (op->op == ZX_OP_RESOURCE) {
        op->args[1] = resources[op->args[1]];
      } else {
        zx_link_strings(*op, strings, p->string_count, 1);
      }
    }
  }
  p->string_count = ns;
}

/* A C unit may need another unit's static storage before its normal turn.
   The callable body returns the published block and guards initialization.
   ZX01 reserves () -> void module entries for the loader, so give those units
   a distinct entry after static liveness and relocation have completed. */
static void split_c_entries(Link *link, IndexMap modules) {
  ZxProgram *p = link->program;
  uint32_t count = 0;
  for (uint32_t i = 0; i < modules.count; ++i) {
    count += link->modules[i].live && link->modules[i].early_init;
  }
  if (!count) {
    return;
  }
  if (count > SIZE_MAX / sizeof(ZxFunction) - p->function_count ||
      count > UINT32_MAX - p->function_count) {
    zx_error("too many initializers");
  }
  ZxFunction *all = realloc(p->functions, (p->function_count + count) * sizeof *all);
  if (!all) {
    zx_error("out of memory");
  }
  p->functions = all;
  for (uint32_t i = 0; i < modules.count; ++i) {
    if (!link->modules[i].live || !link->modules[i].early_init) {
      continue;
    }
    uint32_t owner = linked_index(modules, i);
    ZxModule *module = &p->modules[owner];
    uint32_t body = module->init;
    module->init = p->function_count++;
    ZxFunction *entry = &all[module->init];
    *entry = (ZxFunction){.module = owner,
                          .name = all[body].name,
                          .result = ZX_VOID,
                          .registers = 3,
                          .length = 4,
                          .code = calloc(4, sizeof(ZxInstruction))};
    if (!entry->code) {
      zx_error("out of memory");
    }
    const uint32_t ops[] = {ZX_OP_CLOSURE, ZX_OP_CALL, ZX_OP_UNDEFINED, ZX_OP_RETURN};
    const uint32_t args[][2] = {{0, body}, {1, 0}, {2, 0}, {2, 0}};
    for (unsigned j = 0; j < 4; ++j) {
      uint32_t n = j < 2 ? 2 : 1;
      entry->code[j] = (ZxInstruction){ops[j], n, malloc(n * sizeof(uint32_t))};
      if (!entry->code[j].args) {
        zx_error("out of memory");
      }
      memcpy(entry->code[j].args, args[j], n * sizeof(uint32_t));
    }
  }
}

typedef struct {
  uint32_t count, *items;
  unsigned char *visited;
} ModuleOrder;

/* A module follows every module its code reaches. */
static void order_target(const Link *link, ModuleOrder *order, uint32_t module) {
  const ZxProgram *p = link->program;
  if (order->visited[module]) {
    return;
  }
  order->visited[module] = 1;
  const unsigned char *operands = trace_operands;
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxFunction *fn = &p->functions[i];
    if (fn->module != module || !link->live[i]) {
      continue;
    }
    for (Dependency *dep = link->dependencies[i]; dep; dep = dep->next) {
      order_target(link, order, dep->module);
    }
    for (uint32_t j = 0; j < fn->length; j++) {
      const ZxInstruction *op = &fn->code[j];
      unsigned pos = op->op < sizeof trace_operands ? operands[op->op] : 0;
      if (pos && pos != TRACE_OTHER && pos < op->count) {
        const ZxFunction *callee = &p->functions[op->args[pos]];
        /* __c_static initializes its owner on first access. Following that
         * edge eagerly can run an application initializer before the value
         * parents it uses, just because a parent method calls free() and
         * the application owns the shared allocation table. */
        if (link->modules[callee->module].c && callee->name == link->c_static) {
          continue;
        }
        order_target(link, order, callee->module);
      } else if (op->op == ZX_OP_GLOBAL_GET) {
        order_target(link, order, op->args[1]);
      } else if (op->op == ZX_OP_GLOBAL_SET) {
        order_target(link, order, op->args[0]);
      }
    }
  }
  order->items[order->count++] = module;
}

/* Modules initialize in this order. A module that replaces a copy inside an
 * image was loaded after that image, yet the image's other modules need it. */
static const uint32_t *initialization_order(const Link *link) {
  uint32_t count = link->program->module_count;
  Arena *arena = &link->frontend->arena;
  ModuleOrder order = {.items = source_alloc(arena, count * sizeof(uint32_t)),
                       .visited = source_alloc(arena, count)};
  if (link->own_list) {
    order_target(link, &order, link->own_list);
  }
  /* Start code of any module can need a parent. */
  if (link->frontend->value_parents) {
    order_target(link, &order, (uint32_t)link->frontend->value_parents->index);
  }
  if (link->start) {
    order_target(link, &order, link->start);
  }
  for (uint32_t i = 0; i < count; i++) {
    if (link->modules[i].target_slots) {
      order_target(link, &order, link->modules[i].target);
    }
    if (!order.visited[i]) {
      order.visited[i] = 1;
      order.items[order.count++] = i;
    }
  }
  return order.items;
}

/* Which methods of plain values live code can reach: those it names, all of a kind
 * whose prototype or computed names the source uses, and the two that convert a
 * wrapped value when it can create one. */
static void reached_methods(Link *link, unsigned char *reached) {
  const ZxProgram *p = link->program;
  Frontend *f = link->frontend;
  uint32_t names[SOURCE_METHOD_COUNT];
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    names[i] = frontend_name(f, source_methods[i].name);
  }
  int wraps = 0;
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxFunction *fn = &p->functions[i];
    /* What gives a parent its methods only defines them. */
    if (parent_part(f, fn)) {
      continue;
    }
    for (uint32_t j = 0; j < fn->length; j++) {
      const ZxInstruction *op = &fn->code[j];
      uint32_t name;
      switch (op->op) {
      case ZX_OP_BUILTIN:
        wraps |= op->args[1] == ZX_BUILTIN_OBJECT ||
                 op->args[1] == ZX_BUILTIN_CONSTRUCT ||
                 op->args[1] == ZX_BUILTIN_FUNCTION_WRAP;
        continue;
      case ZX_OP_METHOD:
      case ZX_OP_METHOD_SPREAD:
        name = op->args[2];
        break;
      case ZX_OP_STRING:
        name = op->args[1];
        break;
      default:
        continue;
      }
      for (size_t k = 0; name != UINT32_MAX && k < SOURCE_METHOD_COUNT; k++) {
        reached[k] |= name == names[k];
      }
    }
  }
  for (size_t k = 0; k < SOURCE_METHOD_COUNT; k++) {
    reached[k] |=
        link->listed[source_methods[k].core] ||
        (f->dynamic_methods >> (source_methods[k].core / SOURCE_METHOD_KIND) & 1) ||
        (wraps && (!strcmp(source_methods[k].name, "valueOf") ||
                   !strcmp(source_methods[k].name, "toString")));
  }
}

/* Keeps the start code of METHOD in M for the body FUNCTION or for any code that names
 * it. */
static void keep_method(Frontend *f, SourceModule *m, uint32_t method,
                        uint32_t function) {
  if (!m->method_ranges[method].end) {
    return;
  }
  SourceInitializer *span = source_alloc(&f->arena, sizeof *span);
  *span = (SourceInitializer){.function = f->runtime->program.modules[m->index].init,
                              .first = m->method_ranges[method].first,
                              .end = m->method_ranges[method].end,
                              .slot = UINT32_MAX,
                              .demanded_function = function,
                              .method = function == UINT32_MAX ? method + 1 : 0,
                              .next = m->initializers};
  m->initializers = span;
}

/* Any array or view may then need the language's function of a method, so each one that
 * the program names keeps it. */
static void demand_named_methods(Frontend *f) {
  for (SourceModule *m = f->modules; m; m = m->next) {
    for (size_t i = 0; m->method_ranges && i < SOURCE_METHOD_COUNT; i++) {
      unsigned kind = source_methods[i].core / SOURCE_METHOD_KIND;
      if (kind == SOURCE_VIEW_METHOD ||
          (kind == SOURCE_ARRAY_METHOD && f->unusual_arrays)) {
        keep_method(f, m, i, UINT32_MAX);
      }
    }
  }
}

/* Prepares the search for those names. Code that is not known yet can use a library's
 * image, so that keeps them all. */
static void note_methods(Link *link, int library) {
  Frontend *f = link->frontend;
  if (library) {
    memset(link->named, 1, sizeof link->named);
    return;
  }
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    link->method_names[i] = frontend_name(f, source_methods[i].name);
    link->named[i] =
        f->dynamic_methods >> (source_methods[i].core / SOURCE_METHOD_KIND) & 1;
  }
  link->method_strings =
      source_alloc(&f->arena, link->program->string_count * sizeof(unsigned char));
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    link->method_strings[link->method_names[i]] = 1;
  }
}

/* A module that calls a view's method need not be the one that names views and so
 * has the library. */
static void demand_view_methods(Link *link) {
  Frontend *f = link->frontend;
  SourceModule *m = f->modules;
  while (m &&
         !(m->method_ranges && m->index >= 0 && !link->modules[m->index].target_slots &&
           m->javascript_methods[SOURCE_VIEW_METHOD])) {
    m = m->next;
  }
  for (SourceViewDemand *demand = f->view_demands; m && demand; demand = demand->next) {
    keep_method(f, m, demand->method, demand->function);
  }
}

/* The classes of keyed tables that the program or an image it takes in can make or
 * whose prototypes it reads by name. */
static unsigned table_classes(const Link *link) {
  static const struct {
    const char *name;
    unsigned classes;
  } tables[] = {
      {"Map", SOURCE_TABLES},         {"Set", SOURCE_TABLES},
      {"WeakMap", SOURCE_TABLES},     {"WeakSet", SOURCE_TABLES},
      {"WeakRef", SOURCE_REFERENCES}, {"FinalizationRegistry", SOURCE_REGISTRIES}};

  const ZxProgram *p = link->program;
  uint32_t names[6];
  unsigned classes = 0, named = 0, prototypes = 0;
  for (unsigned i = 0; i < 6; i++) {
    names[i] = frontend_name(link->frontend, tables[i].name);
  }
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxFunction *fn = &p->functions[i];
    for (uint32_t j = 0; j < fn->length; j++) {
      uint32_t value = fn->code[j].count > 1 ? fn->code[j].args[1] : 0;
      if (fn->code[j].op == ZX_OP_BUILTIN) {
        prototypes |= value == ZX_BUILTIN_PROTOTYPE;
        if (value >= ZX_BUILTIN_MAP && value <= ZX_BUILTIN_FINALIZATION_REGISTRY) {
          classes |= tables[value - ZX_BUILTIN_MAP].classes;
        }
      }
      for (unsigned k = 0; fn->code[j].op == ZX_OP_STRING && k < 6; k++) {
        named |= names[k] == value ? tables[k].classes : 0;
      }
    }
  }
  classes |= prototypes ? named : 0;
  for (size_t i = 0; i < SOURCE_TABLE_METHODS; i++) {
    if (link->listed[SOURCE_TABLE_METHOD + i]) {
      classes |= source_table_methods[i].classes;
    }
  }
  return classes;
}

static char *list_method(char *end, const char *name, unsigned core, unsigned length) {
  const unsigned units[] = {core, length};
  end += sprintf(end, "%s", name);
  for (int i = 0; i < 2; i++) {
    /* UTF-8 of the number plus 256. */
    *end++ = (char)(0xc4 + (units[i] >> 6));
    *end++ = (char)(0x80 + (units[i] & 63));
  }
  return end;
}

/* The first initializer registers the core operation of every method that the
 * program can reach, before any other code runs. One text lists them: a name, and
 * then its core number and length as units from 256 up. */
static void register_methods(Link *link, ZxFunction *fn) {
  enum { ADDED = 3 };

  unsigned char reached[SOURCE_METHOD_COUNT] = {0};
  char list[(SOURCE_METHOD_COUNT + SOURCE_TABLE_METHODS) * 24], *end = list;
  reached_methods(link, reached);
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    /* The engine gives views the operations of the arrays that the image lists. */
    if (reached[i] &&
        (source_methods[i].core < SOURCE_VIEW_METHOD * SOURCE_METHOD_KIND ||
         source_methods[i].core >= SOURCE_VIEW_ONLY)) {
      end = list_method(end, source_methods[i].name, source_methods[i].core,
                        source_methods[i].length);
    }
  }
  unsigned classes = table_classes(link);
  for (unsigned i = 0; i < SOURCE_TABLE_METHODS; i++) {
    if (source_table_methods[i].classes & classes) {
      end = list_method(end, source_table_methods[i].name, SOURCE_TABLE_METHOD + i,
                        source_table_methods[i].length);
    }
  }
  if (end == list) {
    return;
  }
  *end = 0;
  uint32_t length = fn->length, base = fn->registers;
  ZxInstruction *old = fn->code;
  fn->code = calloc((size_t)length + ADDED, sizeof *fn->code);
  if (!fn->code) {
    zx_error("out of memory");
  }
  fn->length = 0;
  fn->registers += ADDED;
  link_op(fn, ZX_OP_BUILTIN, 2, (uint32_t[]){base, ZX_BUILTIN_METHOD_DEFINE});
  link_op(fn, ZX_OP_STRING, 2,
          (uint32_t[]){base + 1, frontend_name(link->frontend, list)});
  link_op(fn, ZX_OP_CALL, 3, (uint32_t[]){base + 2, base, base + 1});
  if (fn->code_lines) {
    uint32_t *lines = calloc((size_t)length + ADDED, sizeof *lines);
    if (!lines) {
      zx_error("out of memory");
    }
    memcpy(lines + ADDED, fn->code_lines, length * sizeof *lines);
    free(fn->code_lines);
    fn->code_lines = lines;
  }
  /* A decoded function's operands can share the allocation of its code. */
  for (uint32_t i = 0; i < length; i++) {
    link_op(fn, old[i].op, old[i].count, old[i].args);
    if (old[i].op == ZX_OP_BRANCH || old[i].op == ZX_OP_JUMP) {
      fn->code[fn->length - 1].args[old[i].op == ZX_OP_BRANCH] += ADDED;
    }
    if (!fn->packed_operands) {
      free(old[i].args);
    }
  }
  free(old);
  free(fn->types);
  fn->types = NULL;
  fn->packed_operands = fn->decoded = 0;
}

static void compact(Link *link, int library) {
  ZxProgram *p = link->program;
  Arena *arena = &link->frontend->arena;
  IndexMap modules = index_map(arena, p->module_count);
  IndexMap functions = index_map(arena, p->function_count);
  /* Prove sharing before compaction overwrites original function IDs. */
  uint32_t *shared = source_alloc(arena, p->function_count * sizeof *shared);
  uint32_t *bodies = source_alloc(arena, p->string_count * sizeof *bodies);
  uint32_t *next_body = source_alloc(arena, p->function_count * sizeof *next_body);
  BodyProof proof = {link,
                     source_alloc(arena, p->function_count * sizeof *proof.buckets),
                     p->function_count};
  for (uint32_t i = 0; i < p->function_count; i++) {
    ZxFunction *fn = &p->functions[i];
    shared[i] = i;
    if (!link->live[i] || library || link->external || !link->modules[fn->module].c ||
        p->modules[fn->module].init == i) {
      continue;
    }
    uint32_t body = bodies[fn->name];
    while (body && !same_body(&proof, &p->functions[body - 1], fn, 32)) {
      body = next_body[body - 1];
    }
    if (body) {
      shared[i] = body - 1;
    } else {
      next_body[i] = bodies[fn->name];
      bodies[fn->name] = i + 1;
    }
  }
  uint32_t nm = 0, nf = 0;
  const uint32_t *order = initialization_order(link);
  ZxModule *ordered = source_alloc(arena, p->module_count * sizeof *ordered);
  for (uint32_t n = 0; n < p->module_count; n++) {
    uint32_t i = order[n];
    Module *m = &link->modules[i];
    ZxModule *module = &p->modules[i];
    if (!m->live) {
      free(module->exports);
      free(module->globals);
      free(module->types);
      continue;
    }
    if (m->package) {
      external_module(link, i);
    } else {
      /* Both maps use the original PCs. Merge private-data ranges before
       * removing closure declarations, then trim this initializer once. */
      unsigned char *omitted = link->omitted[module->init];
      if (omitted) {
        ZxFunction *init = &p->functions[module->init];
        for (uint32_t pc = 0; pc < init->length; pc++) {
          if (omitted[pc]) {
            m->pairs[pc] = omitted[pc];
          }
        }
        link->omitted[module->init] = NULL;
      }
      trim_init(arena, &p->functions[module->init], m->pairs);
      if (!library && i != p->root) {
        uint32_t kept = 0;
        for (uint32_t j = 0; j < module->export_count; j++) {
          if (m->callbacks[j] || m->slots[module->exports[j].slot]) {
            module->exports[kept++] = module->exports[j];
          }
        }
        module->export_count = kept;
      }
    }
    modules.items[i] = nm;
    ordered[nm++] = *module;
  }
  memcpy(p->modules, ordered, nm * sizeof *ordered);
  p->root = linked_index(modules, p->root);
  p->module_count = nm;
  for (uint32_t i = 0; i < p->function_count; i++) {
    ZxFunction *fn = &p->functions[i];
    if (!link->live[i]) {
      compiler_dispose_function(fn);
      continue;
    }
    if (link->omitted[i]) {
      trim_init(arena, fn, link->omitted[i]);
    }
    if (shared[i] != i) {
      functions.items[i] = linked_index(functions, shared[i]);
      compiler_dispose_function(fn);
      continue;
    }
    functions.items[i] = nf;
    p->functions[nf++] = *fn;
  }
  p->function_count = nf;
  register_methods(link, &p->functions[linked_index(functions, p->modules[0].init)]);
  relocate(arena, p, modules, functions);
  split_c_entries(link, modules);
}

static void *copy_table(Arena *arena, const void *data, size_t bytes) {
  if (!bytes) {
    return NULL;
  }
  return memcpy(source_alloc(arena, bytes), data, bytes);
}

/* The browser receives its documents and media separately. Copy only the
 * tables the linker rewrites, leaving the complete input image intact. */
ZxProgram frontend_script_image(Arena *arena, const ZxProgram *source,
                                const unsigned char *selected) {
  /* A script can import portable modules that are not document entries.
   * Include their execution dependencies while retaining initializer order. */
  unsigned char *included = copy_table(arena, selected, source->module_count);
  uint32_t *queue = source_alloc(arena, source->module_count * sizeof *queue);
  uint32_t end = 0;
  for (uint32_t i = 0; i < source->module_count; i++) {
    if (included[i]) {
      queue[end++] = i;
    }
  }
  for (uint32_t next = 0; next < end; next++) {
    for (uint32_t i = 0; i < source->function_count; i++) {
      const ZxFunction *fn = &source->functions[i];
      if (fn->module != queue[next]) {
        continue;
      }
      for (uint32_t j = 0; j < fn->length; j++) {
        const ZxInstruction *op = &fn->code[j];
        uint32_t dependency = UINT32_MAX;
        const uint32_t *function = zx_function_operand(op->op, op->args, op->count);
        if (function) {
          dependency = source->functions[*function].module;
        }
        switch (op->op) {
        case ZX_OP_GLOBAL_GET:
          dependency = op->args[1];
          break;
        case ZX_OP_GLOBAL_SET:
          dependency = op->args[0];
          break;
        }
        if (dependency != UINT32_MAX && !included[dependency]) {
          included[dependency] = 1;
          queue[end++] = dependency;
        }
      }
    }
  }
  ZxProgram p = {.entry = -1, .view = -1};
  p.descriptor_count = source->descriptor_count;
  p.descriptor_words = source->descriptor_words;
  p.descriptors = copy_table(arena, source->descriptors,
                             p.descriptor_words * sizeof *p.descriptors);
  IndexMap modules = index_map(arena, source->module_count);
  IndexMap functions = index_map(arena, source->function_count);
  p.modules = source_alloc(arena, source->module_count * sizeof *p.modules);
  for (uint32_t i = 0; i < source->module_count; i++) {
    if (!included[i]) {
      continue;
    }
    modules.items[i] = p.module_count;
    ZxModule *m = &p.modules[p.module_count++];
    *m = source->modules[i];
    m->exports = copy_table(arena, m->exports, m->export_count * sizeof *m->exports);
    m->types = copy_table(arena, m->types, m->types ? m->slots : 0);
    m->globals = NULL;
  }
  p.functions = source_alloc(arena, source->function_count * sizeof *p.functions);
  for (uint32_t i = 0; i < source->function_count; i++) {
    const ZxFunction *from = &source->functions[i];
    if (!included[from->module]) {
      continue;
    }
    functions.items[i] = p.function_count;
    ZxFunction *fn = &p.functions[p.function_count++];
    *fn = *from;
    fn->code = copy_table(arena, from->code, from->length * sizeof *from->code);
    for (uint32_t j = 0; j < fn->length; j++) {
      ZxInstruction *op = &fn->code[j];
      // A page script reaches its own document through html.document.
      int page_document =
          op->op == ZX_OP_NATIVE && zx_html_binding(source->strings[op->args[1]].heap);
      if (!page_document &&
          (op->op == ZX_OP_NATIVE || op->op == ZX_OP_SERVICE ||
           op->op == ZX_OP_VALUE_SERVICE || op->op == ZX_OP_RESOURCE)) {
        zx_error("unsupported website script host dependency");
      }
      op->args = copy_table(arena, op->args, op->count * sizeof *op->args);
    }
  }
  p.string_count = source->string_count;
  p.strings = copy_table(arena, source->strings, p.string_count * sizeof *p.strings);
  relocate(arena, &p, modules, functions);
  /* Relocation builds a temporary malloc-owned descriptor index. The
   * returned image tables belong to the caller's arena. */
  free(p.descriptor_strings);
  p.descriptor_strings = NULL;
  p.descriptor_string_count = 0;
  return p;
}

/* A library's image registers its methods and starts what its files share in files of
 * their own, so that every other file is alike in all images. */
static uint32_t add_file(Frontend *f, const char *name) {
  ZxProgram *p = &f->runtime->program;
  uint32_t index = p->module_count++, id = frontend_name(f, name);
  p->modules = realloc(p->modules, p->module_count * sizeof *p->modules);
  p->functions = realloc(p->functions, (p->function_count + 1) * sizeof *p->functions);
  if (!p->modules || !p->functions) {
    zx_error("out of memory");
  }
  p->modules[index] = (ZxModule){.id = id, .source = id, .init = p->function_count};
  p->functions[p->function_count++] =
      start_function(index, id, ZX_OP_UNDEFINED, 1, ZX_OP_RETURN);
  return index;
}

/* The file that installs the rules for operators. */
static uint32_t add_library_start(Frontend *f) {
  uint32_t index = add_file(f, LIBRARY_START_ID);
  ZxProgram *p = &f->runtime->program;
  SourceModule *rules = f->operator_rules;
  Symbol *install = frontend_find(rules->scope, "installOperators", 0);
  if (!install) {
    source_error(&f->entry->source, 0, "ziran/javascript/operators has no installer");
  }
  ZxFunction *fn = &p->functions[p->modules[index].init];
  for (uint32_t i = 0; i < fn->length; i++) {
    free(fn->code[i].args);
  }
  free(fn->code);
  fn->code = calloc(4, sizeof *fn->code);
  if (!fn->code) {
    zx_error("out of memory");
  }
  fn->registers = 3;
  fn->length = 0;
  link_op(fn, ZX_OP_GLOBAL_GET, 3,
          (uint32_t[]){0, (uint32_t)rules->index, install->slot});
  link_op(fn, ZX_OP_CALL, 2, (uint32_t[]){1, 0});
  link_op(fn, ZX_OP_UNDEFINED, 1, (uint32_t[]){2});
  link_op(fn, ZX_OP_RETURN, 1, (uint32_t[]){2});
  return index;
}

/* A program registers the methods of the images it takes in with its own. */
static void take_method_lists(Link *link) {
  const ZxProgram *p = link->program;
  for (uint32_t i = 0; i < p->module_count; i++) {
    const ZxHeap *id = p->strings[p->modules[i].id].heap;
    size_t n = 0;
    while (n < id->length && id->text[n] == (unsigned char)METHOD_LIST_ID[n]) {
      n++;
    }
    if (n != sizeof METHOD_LIST_ID - 1 || n == id->length) {
      continue;
    }
    link->modules[i].list = 1;
    const ZxFunction *fn = &p->functions[p->modules[i].init];
    const ZxHeap *list = NULL;
    for (uint32_t j = 0; j < fn->length && !list; j++) {
      list =
          fn->code[j].op == ZX_OP_STRING ? p->strings[fn->code[j].args[1]].heap : NULL;
    }
    for (size_t j = 1; list && j < list->length; j++) {
      unsigned core = list->text[j - 1] - 256u;
      if (list->text[j] >= 256 && core < sizeof link->listed) {
        link->listed[core] = 1;
      }
    }
  }
}

int frontend_link(Frontend *f, int flags) {
  int external = flags & LINK_EXTERNAL_PACKAGES;
  ZxProgram *p = &f->runtime->program;
  type_records_refresh_string_refs(p);
  /* A package entry can publish only a default value and still be a library. */
  int library = zx_image_is_library(f->runtime) || f->package_entry;
  if (external && !library) {
    zx_error("--external-packages requires a library entry with named exports");
  }
  /* These add to the program before the trace, which can then not start again. */
  if (f->parents_path && (library || f->operator_rules_apart || f->bindings ||
                          f->view_demands || f->unusual_arrays || f->unusual_views)) {
    return 0;
  }
  uint32_t own_list = library ? add_file(f, METHOD_LIST_ID) : 0;
  uint32_t start = f->operator_rules_apart ? add_library_start(f) : 0;
  Link link = {
      .frontend = f,
      .own_list = own_list,
      .start = start,
      .program = p,
      .external = external,
      .modules = source_alloc(&f->arena, p->module_count * sizeof(Module)),
      .live = source_alloc(&f->arena, p->function_count),
      .omitted = source_alloc(&f->arena, p->function_count * sizeof(unsigned char *)),
      .dependencies = source_alloc(&f->arena, p->function_count * sizeof(Dependency *)),
      .queue = source_alloc(&f->arena, p->function_count * sizeof(uint32_t))};
  resolve_packages(&link);
  if (external) {
    local_imports(&link, f->entry);
  }
  demand_view_methods(&link);
  if (f->unusual_arrays || f->unusual_views) {
    demand_named_methods(f);
  }
  uint32_t c_init = frontend_name(f, "__c_init");
  link.c_static = frontend_name(f, "__c_static");
  link.services = source_alloc(&f->arena, p->string_count);
  for (SourceModule *source = f->modules; source; source = source->next) {
    if (source->index < 0 || link.modules[source->index].target_slots) {
      continue;
    }
    Module *m = &link.modules[source->index];
    m->initializers = source->initializers;
    uint32_t init = p->modules[source->index].init;
    uint32_t length = p->functions[init].length;
    if (source->libraries_end > length) {
      zx_error("invalid compiler library range");
    }
    m->needless = source_alloc(&f->arena, length);
    memset(m->needless + source->libraries_first, 1,
           source->libraries_end - source->libraries_first);
    for (SourceInitializer *span = source->initializers; span; span = span->next) {
      if (span->slot != UINT32_MAX && span->function == init && span->end <= length) {
        memset(m->needless + span->first, 1, span->end - span->first);
      }
    }
  }
  for (uint32_t i = 0; i < p->module_count; i++) {
    Module *m = &link.modules[i];
    if (m->local) {
      m->package = NULL;
    }
    m->slots = source_alloc(&f->arena, p->modules[i].slots);
    m->callbacks = source_alloc(&f->arena, p->modules[i].export_count);
    analyze_init(&link, i, c_init);
  }
  for (SourceModule *source = f->modules; source; source = source->next) {
    if (source->index < 0 || link.modules[source->index].target_slots) {
      continue;
    }
    for (SourcePrivateRecord *record = source->private_records; record;
         record = record->next) {
      if (record->function >= p->function_count || record->module >= p->module_count) {
        zx_error("invalid compiler import dependency");
      }
      uint32_t module = record->module;
      if (link.modules[module].target_slots) {
        module = link.modules[module].target;
      }
      Dependency *dep = source_alloc(&f->arena, sizeof *dep);
      *dep = (Dependency){module, link.dependencies[record->function]};
      link.dependencies[record->function] = dep;
    }
    for (SourceInitializer *span = source->initializers; span; span = span->next) {
      ZxFunction *fn = &p->functions[span->function];
      uint32_t wanted = span->demanded_function;
      int valid_demand = span->slot != UINT32_MAX
                             ? span->slot < p->modules[source->index].slots
                             : wanted == UINT32_MAX || wanted < p->function_count;
      if (span->first >= span->end || span->end > fn->length || !valid_demand) {
        zx_error("invalid compiler initializer range");
      }
      if (span->slot == UINT32_MAX && wanted != UINT32_MAX &&
          p->functions[wanted].module != (uint32_t)source->index) {
        Dependency *dep = source_alloc(&f->arena, sizeof *dep);
        *dep = (Dependency){(uint32_t)source->index, link.dependencies[wanted]};
        link.dependencies[wanted] = dep;
      }
      if (!link.omitted[span->function]) {
        link.omitted[span->function] = source_alloc(&f->arena, fn->length);
      }
      memset(link.omitted[span->function] + span->first, 2, span->end - span->first);
    }
  }
  take_method_lists(&link);
  if (library) {
    link.modules[own_list].local = link.modules[own_list].effect = 1;
  }
  if (start) {
    link.modules[start].local = link.modules[start].effect = 1;
  }
  // Script entries and dynamic imports are looked up by name at runtime.
  // Keep their namespace exports even without static instruction references.
  for (SourceModule *source = f->modules; source; source = source->next) {
    if (!source->script_entry && !source->linked_target) {
      continue;
    }
    uint32_t i = source->index;
    Module *m = &link.modules[i];
    mark_module(&link, i);
    for (uint32_t j = 0; j < p->modules[i].export_count; j++) {
      m->callbacks[j] = 1;
      m->slots[p->modules[i].exports[j].slot] = 1;
      m->dirty = 1;
    }
  }
  find_adapters(&link);
  regexp_demands(&link, library);
  if (f->unusual_arrays || f->unusual_views) {
    note_methods(&link, library);
  }
  if (f->value_parents || f->parents_path) {
    parents_forget_values(p);
    omit_parts(&link);
  }
  /* An exported closure may be inspected by a later image. */
  int hidden_fields = !library && private_records(&link, 0);
  trace(&link, library && !external);
  if (link.needs_parents) {
    return 0;
  }
  /* Only hidden namespace fields can add edges on a second trace. */
  if (hidden_fields && observes_private_records(&link)) {
    private_records(&link, 1);
    trace(&link, library && !external);
    if (link.needs_parents) {
      return 0;
    }
  }
  write_parents(&link);
  compact(&link, library && !external);
  /* Only the trace of the parents asks for these. */
  free(f->own_reads);
  f->own_reads = NULL;
  f->own_read_count = f->own_read_capacity = 0;
  return 1;
}
