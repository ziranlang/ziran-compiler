/* Only the build-time frontend discovers files, packages and native Lua
 * globals. The parser and ZX emitter are also used by the Lua chunk loader. */
#include "lua.h"
#include "../../core/language.h"
#include "operations.h"
#include "../../driver/packages/packages.h"
#include "../../../platform/files.h"
#include "../../../../modules/json/host.h"
#include "../../../../modules/text/ziran_text.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *existing_file(Frontend *f, const char *candidate) {
  char *resolved = host_realpath(candidate);
  HostFileInfo status;
  if (!resolved || host_stat(resolved, 1, &status) || status.kind != HOST_FILE) {
    free(resolved);
    return NULL;
  }
  char *path = source_text(&f->arena, resolved, strlen(resolved));
  free(resolved);
  return path;
}

static int has_extension(const char *text) {
  const char *slash = strrchr(text, '/');
  const char *dot = strrchr(text, '.');
  return dot && (!slash || dot > slash) && strlen(dot) <= 5 && dot[1] != '.' &&
         (!strcmp(dot, ".lua") || !strcmp(dot, ".ts") || !strcmp(dot, ".tsx") ||
          !strcmp(dot, ".zx") || !strcmp(dot, ".c") || !strcmp(dot, ".css"));
}

static char *search(Frontend *f, const char *base) {
  static const char *const suffixes[] = {
      ".lua", "/init.lua", ".ts", ".tsx", "/index.ts", ".zx", ".c", "/index.c", NULL};
  size_t length = strlen(base);
  char *candidate = source_alloc(&f->arena, length + 16);
  if (has_extension(base)) {
    return existing_file(f, base);
  }
  for (int i = 0; suffixes[i]; i++) {
    memcpy(candidate, base, length);
    strcpy(candidate + length, suffixes[i]);
    char *found = existing_file(f, candidate);
    if (found) {
      return found;
    }
  }
  return NULL;
}

typedef struct Skipped {
  const char *path;
  struct Skipped *next;
} Skipped;

/* A file that no source names may be no Lua file for this program at all. Read
 * it apart first, so that an error in it only leaves it out. */
static int parses(Frontend *f, char *path, const char *text) {
  Frontend apart = {.runtime = f->runtime};
  jmp_buf failure;
  apart.arena.trial = &failure;
  apart.arena.trial_silent = text != NULL;
  volatile int valid = 0;
  if (!setjmp(failure)) {
    SourceModule m = {.path = path, .source = {.path = path, .arena = &apart.arena}};
    if (text) {
      m.source.text = (char *)text;
      m.source.length = strlen(text);
    } else {
      m.source.text = frontend_read_source(&apart, path, &m.source.length);
    }
    lua_parse(&apart, &m, NULL);
    valid = 1;
  } else if (!text) {
    fprintf(stderr, "warning: %s cannot be loaded by name: it has an error\n", path);
  }
  source_free(&apart.arena);
  return valid;
}

/* The Lua file at PATH for a program that loads it, or requires it from such a
 * file: the module the program runs anyway, or a copy that waits to be loaded. */
static SourceModule *loadable_module(Frontend *f, char *path, int named) {
  SourceModule *copy = NULL;
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (!strcmp(m->path, path)) {
      if (!m->file_only) {
        return m->state == 1 ? NULL : m;
      }
      copy = m;
    }
  }
  if (copy) {
    return copy;
  }
  for (Skipped *s = f->lua_skipped; s; s = s->next) {
    if (!strcmp(s->path, path)) {
      return NULL;
    }
  }
  if (!named && !parses(f, path, NULL)) {
    Skipped *s = source_alloc(&f->arena, sizeof *s);
    *s = (Skipped){path, f->lua_skipped};
    f->lua_skipped = s;
    return NULL;
  }
  f->lua_files++;
  copy = frontend_load_path(f, path, 1);
  f->lua_files--;
  ((LuaModule *)copy->lua)->loadable = 1;
  return copy;
}

static SourceModule *resolve_module(Frontend *f, SourceModule *source,
                                    const char *text) {
  char *found = NULL;
  if (!strncmp(text, "ziran/", 6) || !strncmp(text, "waozi/", 6) ||
      !strncmp(text, "waozi-apps/", 11) || !strncmp(text, "kryon/", 6)) {
    found = package_resolve(f, text, PACKAGE_SOURCE);
  } else if (text[0] == '.' && (text[1] == '/' || (text[1] == '.' && text[2] == '/'))) {
    const char *slash = strrchr(source->path, '/');
    size_t dir = slash ? (size_t)(slash - source->path) + 1 : 0;
    char *base = source_alloc(&f->arena, dir + strlen(text) + 1);
    memcpy(base, source->path, dir);
    strcpy(base + dir, text);
    found = search(f, base);
  } else {
    char *relative = source_text(&f->arena, text, strlen(text));
    if (!has_extension(relative)) {
      for (char *c = relative; *c; c++) {
        if (*c == '.') {
          *c = '/';
        }
      }
    }
    const char *roots[] = {f->entry_dir, NULL, NULL};
    char *modules = NULL;
    const char *sdk_root = getenv("ZIRAN_ROOT");
    if (sdk_root && *sdk_root && !package_import_root(f)) {
      modules = source_alloc(&f->arena, strlen(sdk_root) + strlen(relative) * 2 + 16);
      sprintf(modules, "%s/modules/%s", sdk_root, relative);
      roots[1] = modules;
    }
    for (int i = 0; !found && i < 2 && roots[i]; i++) {
      char *base = source_alloc(&f->arena, strlen(roots[i]) + strlen(relative) * 2 + 4);
      if (i == 0) {
        sprintf(base, "%s/%s", roots[i], relative);
        found = search(f, base);
      } else {
        /* modules/crypto/sha256.ts for "crypto.sha256", or the module's own
           entry such as modules/love/love.ts for "love". */
        found = search(f, roots[i]);
        if (!found) {
          const char *leaf = strrchr(relative, '/');
          sprintf(base, "%s/%s", roots[i], leaf ? leaf + 1 : relative);
          found = search(f, base);
        }
      }
    }
  }
  if (!found) {
    return NULL;
  }
  if (!f->lua_files) {
    return frontend_load_path(f, found, 1);
  }
  size_t length = strlen(found);
  if (length > 4 && !strcmp(found + length - 4, ".lua")) {
    return loadable_module(f, found, 0);
  }
  /* Other modules of a loadable file are ordinary ones. */
  int files = f->lua_files;
  f->lua_files = 0;
  SourceModule *m = frontend_load_path(f, found, 1);
  f->lua_files = files;
  return m;
}

static const char *native_function(Frontend *f, ZxValue entry, const char *key) {
  ZxRuntime *r = f->runtime;
  ZxValue function = zx_get(r, entry, zx_utf8(r, key));
  if (function.type != ZX_STRING) {
    return NULL;
  }
  char *name = zx_to_utf8(r, function);
  const char *result = source_text(&f->arena, name, strlen(name));
  free(name);
  return result;
}

/* native.json "lua": {"requires": {"base": [...], "lua": [...]}} names the
   ziran/lua exports the module's native code calls by name. */
static void read_requires(Frontend *f, const char *path, ZxValue entry,
                          LuaGlobal *global) {
  ZxRuntime *r = f->runtime;
  ZxValue
    requires
  = zx_get(r, entry, zx_utf8(r, "requires"));
  if (requires.type == ZX_VOID) {
    return;
  }
  if (requires.type != ZX_OBJECT) {
    zx_error("lua: %s: \"requires\" must be an object of export lists", path);
  }
  static const char *const families[] = {"base", "lua"};
  for (size_t k = 0; k < sizeof families / sizeof *families; k++) {
    ZxValue names = zx_get(r, requires, zx_utf8(r, families[k]));
    if (names.type == ZX_VOID) {
      continue;
    }
    if (names.type != ZX_ARRAY) {
      zx_error("lua: %s: \"requires\".%s must be a list of export names", path,
               families[k]);
    }
    for (uint32_t i = 0; i < names.heap->length; i++) {
      ZxValue item = names.heap->items[i];
      if (item.type != ZX_STRING || global->require_count == LUA_REQUIRE_LIMIT) {
        zx_error("lua: %s: invalid \"requires\".%s entry %u", path, families[k], i);
      }
      char *text = zx_to_utf8(r, item);
      size_t size = strlen(families[k]) + strlen(text) + 2;
      char *qualified = source_alloc(&f->arena, size);
      snprintf(qualified, size, "%s:%s", families[k], text);
      free(text);
      global->
        requires[
                global->require_count++] = qualified;
    }
  }
}

/* Keep the exports a named host module requires: base exports from the base
   family, the others from the ziran/lua semantics module. */
static void keep_required(LuaModule *lua, SourceModule *m, LuaGlobal *global) {
  for (size_t i = 0; i < global->require_count; i++) {
    const char *qualified = global->
                              requires[
                                  i];
    int base = !strncmp(qualified, "base:", 5);
    SourceModule *owner = base ? lua->families[LUA_FAMILY_BASE] : lua->library;
    const char *name = strchr(qualified, ':') + 1;
    Symbol *symbol = owner ? frontend_find(owner->scope, name, 0) : NULL;
    if (!symbol) {
      source_error(&m->source, 0, "%s requires ziran/lua %s, which is not exported",
                   global->name, qualified);
    }
    if (lua->kept_count == LUA_BASE_LIMIT) {
      source_error(&m->source, 0,
                   "too many ziran/lua exports required by host modules");
    }
    lua->kept_modules[lua->kept_count] = owner;
    lua->kept[lua->kept_count++] = symbol;
  }
}

/* native.json "lua": {"loaders": ["filesystem.load"]} */
static void read_loaders(Frontend *f, const char *path, ZxValue entry,
                         LuaGlobal *global) {
  ZxRuntime *r = f->runtime;
  ZxValue names = zx_get(r, entry, zx_utf8(r, "loaders"));
  if (names.type == ZX_VOID) {
    return;
  }
  if (names.type != ZX_ARRAY || names.heap->length > LUA_LOADER_LIMIT) {
    zx_error("lua: %s: \"loaders\" must be a list of at most %d names", path,
             LUA_LOADER_LIMIT);
  }
  for (uint32_t i = 0; i < names.heap->length; i++) {
    if (names.heap->items[i].type != ZX_STRING) {
      zx_error("lua: %s: invalid \"loaders\" entry %u", path, i);
    }
    char *text = zx_to_utf8(r, names.heap->items[i]);
    global->loaders[global->loader_count++] =
        source_text(&f->arena, text, strlen(text));
    free(text);
  }
}

/* Optimized table and range calls are optional provider exports. Read the
 * same descriptor as the project's native linker, even when the compiler
 * checkout has newer exports than the installed package. */
static const char *global_descriptor(Frontend *f, const char *name) {
  Arena *arena = &f->arena;
  ZxRuntime *r = f->runtime;
  ZxValue records = package_field(r, f->package_snapshot, "packages");
  for (PackageSource *s = f->package_sources; s; s = s->next) {
    if (strcmp(package_slug(s->name), name)) {
      continue;
    }
    const char *manifest = package_path(arena, s->directory, PACKAGE_ROOT_MANIFEST);
    ZxValue record = package_field(r, records, s->name);
    if (!s->linked && record.type == ZX_OBJECT) {
      package_verify(manifest,
                     package_string(r, arena,
                                    package_field(r, record, "manifest_sha256"),
                                    "manifest_sha256"));
    }
    ZxValue hosts = package_field(r, package_json(r, arena, manifest), "hosts");
    ZxValue native = package_field(r, hosts, "native");
    if (native.type != ZX_STRING) {
      return NULL;
    }
    const char *file = package_string(r, arena, native, "native");
    if (!package_subpath(file) ||
        strcmp(package_provider_name(arena, s->name, file), name)) {
      zx_error("invalid Lua provider descriptor for %s", s->name);
    }
    const char *path = package_path(arena, s->directory, file);
    if (!s->linked && record.type == ZX_OBJECT) {
      ZxValue files = package_field(r, record, "files");
      package_verify(path,
                     package_string(r, arena, package_field(r, files, file), file));
    }
    return path;
  }
  if (records.type == ZX_OBJECT) {
    for (size_t i = 0; i < records.heap->length; i++) {
      ZxValue provider = package_field(r, records.heap->items[i], "native_module");
      if (provider.type != ZX_OBJECT ||
          strcmp(name, package_string(r, arena, package_field(r, provider, "name"),
                                      "name"))) {
        continue;
      }
      const char *id = package_string(r, arena, records.heap->keys[i], "package name");
      const char *file = package_string(
          r, arena, package_field(r, provider, "descriptor"), "descriptor");
      if (!package_subpath(file) ||
          strcmp(package_provider_name(arena, id, file), name)) {
        zx_error("invalid locked Lua provider descriptor for %s", id);
      }
      const char *lock = package_path(arena, package_import_root(f), PACKAGE_LOCK);
      return package_path(arena, package_directory(arena, lock, id), file);
    }
    return NULL;
  }
  const char *root = f->compiler_root;
  if (!root || !*root) {
    return NULL;
  }
  size_t size = strlen(root) + strlen(name) + sizeof "/modules//native.json";
  char *path = source_alloc(arena, size);
  snprintf(path, size, "%s/modules/%s/native.json", root, name);
  return host_readable(path) ? path : NULL;
}

static void resolve_global(Frontend *f, LuaGlobal *global) {
  const char *path = global_descriptor(f, global->name);
  if (!path) {
    return;
  }
  size_t length;
  char *text = frontend_read_source(f, path, &length);
  ZxRuntime *r = f->runtime;
  ZiranJsonHostResult read = ziran_json_host_read(r, zx_utf8_bytes(r, text, length));
  if (read.error) {
    zx_error("lua: %s: invalid native.json at %zu: %s", path, read.offset, read.error);
  }
  ZxValue descriptor = read.value;
  if (descriptor.type != ZX_OBJECT) {
    return;
  }
  ZxValue entry = zx_get(r, descriptor, zx_utf8(r, "lua"));
  if (entry.type != ZX_OBJECT) {
    return;
  }
  ZxValue key = zx_get(r, entry, zx_utf8(r, "global"));
  if (key.type != ZX_STRING) {
    return;
  }
  char *name = zx_to_utf8(r, key);
  if (!strcmp(name, global->name)) {
    global->open = native_function(f, entry, "open");
    global->run = native_function(f, entry, "run");
    global->method_range = native_function(f, entry, "methodRange");
    global->channel_map = native_function(f, entry, "channelMap");
    global->check_range = native_function(f, entry, "checkRange");
    global->call_range = native_function(f, entry, "callRange");
    global->check_rows = native_function(f, entry, "checkRows");
    global->count_rows = native_function(f, entry, "countRows");
    global->record_range = native_function(f, entry, "recordRange");
    global->array_range = native_function(f, entry, "arrayRange");
    global->dense_table = native_function(f, entry, "denseTable");
    read_requires(f, path, entry, global);
    read_loaders(f, path, entry, global);
  }
  free(name);
}

/* Every Lua program lowers to calls into the ziran/lua semantics module:
   indexing, arithmetic, comparison, calls, tables, packs and the numeric
   for all go through its entries. Load the module unconditionally and
   resolve every entry once; there is no engine fallback. */
/* A file of ziran/lua, or NULL. Imports find the same path when modules/ or one module
 * is a link, so that each file is loaded once. */
static char *library_file(Frontend *f, const char *root, const char *name) {
  char *path =
      source_alloc(&f->arena, strlen(root) + strlen(name) + sizeof "/modules/lua/");
  sprintf(path, "%s/modules/lua/%s", root, name);
  return existing_file(f, path);
}

static void load_library(Frontend *f, LuaModule *lua, SourceModule *m) {
  const char *root =
      f->compiler_root && *f->compiler_root ? f->compiler_root : getenv("ZIRAN_ROOT");
  if (!root || !*root) {
    source_error(&m->source, 0,
                 "CompatibilityModuleUnavailable: Lua support lives in ziran/lua");
  }
  char *path = library_file(f, root, "lua.c");
  if (!path) {
    source_error(&m->source, 0,
                 "CompatibilityModuleUnavailable: Lua support lives in ziran/lua");
  }
  lua->library = f->lua_tables = frontend_load_path(f, path, 1);
  static const char *const names[] = LUA_LIBRARY_ENTRIES;
  for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
    lua->entries[i] = frontend_find(lua->library->scope, names[i], 0);
    if (!lua->entries[i]) {
      source_error(&lua->library->source, 0, "the ziran/lua module has no '%s' entry",
                   names[i]);
    }
  }
  lua->facility = frontend_find(lua->library->scope, "math_open", 0);
  lua->math_guard = frontend_find(lua->library->scope, "math_guard", 0);
  if (!lua->facility) {
    source_error(&lua->library->source, 0,
                 "the ziran/lua module has no 'math_open' entry");
  }
}

/* The standard library families, indexed by LuaFamily, like Python's
   dependency table: a module links a family's source only when it names
   one of the globals the family defines. Keep the string family unless a
   closed root cannot expose a string or a string indexing operation. */
static const char *const bit_globals[] = {"bit", NULL};
static const char *const io_globals[] = {"io", NULL};
static const char *const os_globals[] = {"os", NULL};
static const char *const table_globals[] = {"table", NULL};
/* Not require: a call the build resolves is an import, and any other use of
   it links every family (see reaches_globals). */
static const char *const package_family_globals[] = {"package", "module", NULL};
static const char *const coroutine_globals[] = {"coroutine", NULL};
static const char *const jit_globals[] = {"jit", NULL};
static const char *const debug_globals[] = {"debug", NULL};

static const struct {
  const char *source;
  const char *const *globals;
} families[LUA_FAMILY_COUNT] = {{"base.c", NULL},
                                {"bit.c", bit_globals},
                                {"io.c", io_globals},
                                {"os.c", os_globals},
                                {"string.c", NULL},
                                {"table.c", table_globals},
                                {"package.c", package_family_globals},
                                {"coroutine.c", coroutine_globals},
                                /* Its registry reads the opened package library. */
                                {"debug.c", debug_globals},
                                {"jit.c", jit_globals}};

/* Names through which a module can reach any standard global at run time:
   the globals table and function environments, runtime chunks, the
   package.loaded registry and the debug library. Reaching any of them
   links every family. */
static const char *const dynamic_globals[] = {
    "_G",       "getfenv", "setfenv", "load",  "loadstring",
    "loadfile", "dofile",  "package", "debug", NULL};

static int global_index(LuaModule *lua, const char *name) {
  for (size_t i = 0; i < lua->global_count; i++) {
    if (!strcmp(lua->globals[i].name, name)) {
      return (int)i;
    }
  }
  return -1;
}

/* A fixed field of _G names one global. Aliasing the environment or using a
 * computed key still exposes the entire standard library. */
static const LuaNode *global_field(const LuaNode *node) {
  return node && node->kind == LUA_INDEX && node->a->kind == LUA_GLOBAL &&
                 !strcmp(node->a->text, "_G") && node->b->kind == LUA_STRING
             ? node->b
             : NULL;
}

static int text_is(const LuaNode *node, const char *text) {
  return node && node->length == strlen(text) &&
         !memcmp(node->text, text, node->length);
}

static int field_global(const LuaNode *nodes, const char *name) {
  for (const LuaNode *node = nodes; node; node = node->next) {
    if (text_is(global_field(node), name) || field_global(node->a, name) ||
        field_global(node->b, name) || field_global(node->c, name) ||
        field_global(node->d, name) || field_global(node->list, name) ||
        (node->function && field_global(node->function->body, name))) {
      return 1;
    }
  }
  return 0;
}

static int names_global(LuaModule *lua, const char *name) {
  return global_index(lua, name) >= 0 || field_global(lua->chunk->body, name);
}

static int exposes_globals(const LuaNode *nodes, const LuaNode *parent) {
  for (const LuaNode *node = nodes; node; node = node->next) {
    if (node->kind == LUA_GLOBAL && !strcmp(node->text, "_G")) {
      const LuaNode *field = global_field(parent);
      if (!field || parent->a != node || text_is(field, "_G")) {
        return 1;
      }
    }
    if (exposes_globals(node->a, node) || exposes_globals(node->b, node) ||
        exposes_globals(node->c, node) || exposes_globals(node->d, node) ||
        exposes_globals(node->list, node) ||
        (node->function && exposes_globals(node->function->body, NULL))) {
      return 1;
    }
  }
  return 0;
}

static int reaches_globals(LuaModule *lua) {
  for (size_t k = 0; dynamic_globals[k]; k++) {
    if (!strcmp(dynamic_globals[k], "_G")
            ? (global_index(lua, "_G") >= 0 &&
               (!lua->fixed_globals || exposes_globals(lua->chunk->body, NULL)))
            : names_global(lua, dynamic_globals[k])) {
      return 1;
    }
  }
  /* require with a literal name that resolves at build time imports that
     module. Any other use of require runs the runtime loaders, which can
     compile a chunk that names any global. */
  int require = global_index(lua, "require");
  size_t resolved = 0;
  for (LuaRequire *r = lua->dependencies; r; r = r->next) {
    resolved++;
  }
  return (require >= 0 && lua->globals[require].references > resolved) ||
         field_global(lua->chunk->body, "require");
}

/* Only a root chunk without calls, globals or nested functions can keep an
 * unobservable private environment. Imported chunks retain the shared state. */
static int closed_body(const LuaNode *node, int *strings) {
  for (; node; node = node->next) {
    switch (node->kind) {
    case LUA_FUNCTION:
    case LUA_LOCAL_FUNCTION:
    case LUA_CALL:
    case LUA_METHOD:
    case LUA_REQUIRE:
    case LUA_GLOBAL:
      return 0;
    case LUA_INDEX:
      *strings = 1;
      break;
    }
    if (!closed_body(node->a, strings) || !closed_body(node->b, strings) ||
        !closed_body(node->c, strings) || !closed_body(node->d, strings) ||
        !closed_body(node->list, strings)) {
      return 0;
    }
  }
  return 1;
}

/* Whether a chunk indexes a value or calls a method, in any function: only
 * then can a string reach the string family through its metatable. */
static int indexes(const LuaNode *node) {
  for (; node; node = node->next) {
    if (node->kind == LUA_INDEX || node->kind == LUA_METHOD ||
        (node->function && indexes(node->function->body)) || indexes(node->a) ||
        indexes(node->b) || indexes(node->c) || indexes(node->d) ||
        indexes(node->list)) {
      return 1;
    }
  }
  return 0;
}

typedef struct ScalarLocal {
  LuaVar *var;
  int kind, known;
  double number;
  int length_known;
  size_t length;
  struct ScalarLocal *next;
} ScalarLocal;

static int scalar_truth(const LuaNode *node) {
  switch (node->scalar_kind) {
  case LUA_SCALAR_NUMBER:
  case LUA_SCALAR_STRING:
    return 1;
  case LUA_SCALAR_NIL:
    return 0;
  case LUA_SCALAR_BOOLEAN:
    return node->scalar_known ? node->number != 0.0 : -1;
  default:
    return -1;
  }
}

static int scalar_expression(LuaNode *node, ScalarLocal *locals, int *numbers);

/* Only plain fresh records can bypass table construction. Keep field order
 * for evaluation and remember each field's position in the typed call. */
static int scalar_time_record(LuaNode *arg, ScalarLocal *locals, int *numbers) {
  static const char *const keys[] = {"year", "month", "day",  "hour",
                                     "min",  "sec",   "isdst"};
  /* Stay clear of both ends of positive 32-bit time_t, even after a
   * local offset correction. A day past month end still normalizes. */
  static const int low[] = {1971, 1, 1, 0, 0, 0};
  static const int high[] = {2037, 12, 31, 23, 59, 59};
  int civil = 1;
  unsigned seen = 0;
  for (LuaNode *f = arg->list; f; f = f->next) {
    if (f->kind == LUA_ITEM || f->a->kind != LUA_STRING) {
      return 0;
    }
    unsigned i = 0;
    while (i < 7 && !text_is(f->a, keys[i])) {
      i++;
    }
    if (i == 7 || (seen & (1u << i)) ||
        scalar_expression(f->b, locals, numbers) !=
            (i == 6 ? LUA_SCALAR_BOOLEAN : LUA_SCALAR_NUMBER)) {
      return 0;
    }
    civil = civil && i < 6 && lua_scalar_integer(f->b) && f->b->number >= low[i] &&
            f->b->number <= high[i];
    seen |= 1u << i;
    f->op = (int)i;
  }
  arg->op = civil ? LUA_OS_CIVIL : LUA_OS_TIME;
  return (seen & 7) == 7;
}

static int date_directive(const LuaNode *arg, char directive) {
  if (arg) {
    for (size_t i = 0; i + 1 < arg->length; i++) {
      if (arg->text[i] == '%' && arg->text[++i] == directive) {
        return 1;
      }
    }
  }
  return 0;
}

/* Direct calendar fields have bounded UTF-8 output and need no week-year,
 * epoch or zone conversion. Keep this set in sync with os_component. */
static int component_date(const LuaNode *arg) {
  if (!arg || arg->length > 128) {
    return 0;
  }
  for (size_t i = 0; i + 1 < arg->length; i++) {
    if (arg->text[i] == '%' && !strchr("aAbhBYmdHMSe%", arg->text[++i])) {
      return 0;
    }
  }
  return 1;
}

static int scalar_date(LuaNode *call, int table, ScalarLocal *locals, int *numbers) {
  LuaNode *arg = call->list;
  if (arg && (arg->kind != LUA_STRING || memchr(arg->text, 0, arg->length) ||
              scalar_expression(arg, locals, numbers) != LUA_SCALAR_STRING ||
              (arg->next &&
               (arg->next->next ||
                scalar_expression(arg->next, locals, numbers) != LUA_SCALAR_NUMBER)))) {
    return 0;
  }
  if (table != (text_is(arg, "*t") || text_is(arg, "!*t"))) {
    return 0;
  }
  call->op = !table && component_date(arg) ? LUA_OS_COMPONENT_DATE
             : date_directive(arg, 'Z')    ? LUA_OS_ZONE_DATE
                                           : LUA_OS_DATE;
  return 1;
}

/* A root containing only scalar local computations and calls to the original
 * print, type and scalar OS functions cannot expose its environment,
 * change tostring/stdout or run a metamethod. Prove the whole chunk before
 * removing any global machinery.
 * Types are carried in source order, including local reassignments. */
static int scalar_expression(LuaNode *node, ScalarLocal *locals, int *numbers) {
  if (!node) {
    return 0;
  }
  int kind = 0;
  node->scalar_known = 0;
  node->scalar_digits = 0;
  node->scalar_length_known = 0;
  switch (node->kind) {
  case LUA_INDEX: {
    LuaNode *call = node->a;
    if (call->kind != LUA_CALL || call->a->kind != LUA_INDEX ||
        call->a->a->kind != LUA_GLOBAL || strcmp(call->a->a->text, "os") ||
        call->a->b->kind != LUA_STRING || !text_is(call->a->b, "date") ||
        node->b->kind != LUA_STRING || !scalar_date(call, 1, locals, numbers)) {
      break;
    }
    static const char *const fields[] = {"year", "month", "day",  "hour", "min",
                                         "sec",  "wday",  "yday", NULL};
    for (const char *const *key = fields; *key; key++) {
      if (text_is(node->b, *key)) {
        node->scalar_digits = 10;
        node->op = (int)(key - fields);
        kind = LUA_SCALAR_NUMBER;
      }
    }
    break;
  }
  case LUA_CALL: {
    LuaNode *fn = node->a, *arg = node->list;
    if (fn->kind == LUA_GLOBAL && !strcmp(fn->text, "type") && arg && !arg->next &&
        scalar_expression(arg, locals, numbers)) {
      if (arg->kind == LUA_CALL && arg->scalar_kind == LUA_OPTIONAL_STRING &&
          !date_directive(arg->list, 's')) {
        node->op = LUA_OS_DATE_TYPE;
      }
      kind = LUA_SCALAR_STRING;
      break;
    }
    if (fn->kind != LUA_INDEX || fn->a->kind != LUA_GLOBAL ||
        strcmp(fn->a->text, "os") || fn->b->kind != LUA_STRING) {
      break;
    }
    if (!arg && (text_is(fn->b, "clock") || text_is(fn->b, "time"))) {
      node->op = text_is(fn->b, "clock") ? LUA_OS_CLOCK : LUA_OS_NOW;
      kind = LUA_SCALAR_NUMBER;
    } else if (text_is(fn->b, "time") && arg && !arg->next && arg->kind == LUA_TABLE &&
               scalar_time_record(arg, locals, numbers)) {
      node->op = arg->op;
      if (node->op == LUA_OS_CIVIL) {
        node->scalar_digits = 10;
      }
      kind = node->op == LUA_OS_CIVIL ? LUA_SCALAR_NUMBER : LUA_OPTIONAL_NUMBER;
    } else if (text_is(fn->b, "date") && scalar_date(node, 0, locals, numbers)) {
      kind = LUA_OPTIONAL_STRING;
    } else if (text_is(fn->b, "difftime") && arg &&
               scalar_expression(arg, locals, numbers) == LUA_SCALAR_NUMBER &&
               (!arg->next ||
                (!arg->next->next &&
                 scalar_expression(arg->next, locals, numbers) == LUA_SCALAR_NUMBER))) {
      node->op = LUA_OS_DIFFERENCE;
      kind = LUA_SCALAR_NUMBER;
      if (lua_scalar_integer(arg) && (!arg->next || lua_scalar_integer(arg->next))) {
        node->scalar_known = 1;
        node->number = (double)(int64_t)arg->number -
                       (arg->next ? (double)(int64_t)arg->next->number : 0.0);
      }
    }
    break;
  }
  case LUA_NUMBER:
    kind = LUA_SCALAR_NUMBER;
    node->scalar_known = 1;
    break;
  case LUA_TRUE:
  case LUA_FALSE:
    kind = LUA_SCALAR_BOOLEAN;
    node->scalar_known = 1;
    node->number = node->kind == LUA_TRUE;
    break;
  case LUA_NIL:
    kind = LUA_SCALAR_NIL;
    break;
  case LUA_STRING:
    if (!zx_text_utf8_valid((const unsigned char *)node->text, node->length)) {
      return 0;
    }
    kind = LUA_SCALAR_STRING;
    node->scalar_length_known = 1;
    node->scalar_length = node->length;
    break;
  case LUA_LOCAL:
    if (node->var->captured) {
      return 0;
    }
    for (ScalarLocal *local = locals; local; local = local->next) {
      if (local->var == node->var) {
        kind = local->kind;
        node->scalar_known = local->known;
        node->number = local->number;
        node->scalar_length_known = local->length_known;
        node->scalar_length = local->length;
        break;
      }
    }
    break;
  case LUA_PAREN:
    kind = scalar_expression(node->a, locals, numbers);
    node->scalar_known = node->a->scalar_known;
    node->number = node->a->number;
    node->scalar_length_known = node->a->scalar_length_known;
    node->scalar_length = node->a->scalar_length;
    break;
  case LUA_UNARY:
    if (node->op == ZX_LUA_UNM &&
        scalar_expression(node->a, locals, numbers) == LUA_SCALAR_NUMBER) {
      kind = LUA_SCALAR_NUMBER;
      node->scalar_known = node->a->scalar_known;
      node->number = -node->a->number;
    } else if (node->op == ZX_LUA_NOT && scalar_expression(node->a, locals, numbers)) {
      kind = LUA_SCALAR_BOOLEAN;
      int truth = scalar_truth(node->a);
      node->scalar_known = truth >= 0;
      node->number = truth == 0;
    } else if (node->op == ZX_LUA_LEN &&
               scalar_expression(node->a, locals, numbers) == LUA_SCALAR_STRING &&
               node->a->scalar_length_known &&
               (double)node->a->scalar_length <= 9007199254740991.0) {
      kind = LUA_SCALAR_NUMBER;
      node->scalar_known = 1;
      node->number = (double)node->a->scalar_length;
    }
    break;
  case LUA_BINARY: {
    int left = scalar_expression(node->a, locals, numbers);
    int right = scalar_expression(node->b, locals, numbers);
    if (node->op == LUA_OP_CONCAT &&
        (left == LUA_SCALAR_STRING || left == LUA_SCALAR_NUMBER) &&
        (right == LUA_SCALAR_STRING || right == LUA_SCALAR_NUMBER)) {
      *numbers |= (left == LUA_SCALAR_NUMBER && !node->a->scalar_digits &&
                   !lua_scalar_integer(node->a)) ||
                  (right == LUA_SCALAR_NUMBER && !node->b->scalar_digits &&
                   !lua_scalar_integer(node->b));
      kind = LUA_SCALAR_STRING;
      if (left == LUA_SCALAR_STRING && right == LUA_SCALAR_STRING &&
          node->a->scalar_length_known && node->b->scalar_length_known &&
          node->a->scalar_length <= SIZE_MAX - node->b->scalar_length) {
        node->scalar_length_known = 1;
        node->scalar_length = node->a->scalar_length + node->b->scalar_length;
      }
    } else if (node->op <= ZX_LUA_DIV &&
               (left == LUA_SCALAR_NUMBER || left == LUA_OPTIONAL_NUMBER) &&
               (right == LUA_SCALAR_NUMBER || right == LUA_OPTIONAL_NUMBER)) {
      kind = LUA_SCALAR_NUMBER;
      /* Adding or subtracting two exact integers without negative zero
       * needs at most one more digit and cannot introduce negative zero. */
      int a_digits = node->a->scalar_digits, b_digits = node->b->scalar_digits;
      if (node->op <= ZX_LUA_SUB && a_digits && b_digits && a_digits < 14 &&
          b_digits < 14) {
        node->scalar_digits = 1 + (a_digits > b_digits ? a_digits : b_digits);
      }
      node->scalar_known = node->a->scalar_known && node->b->scalar_known &&
                           (node->op != ZX_LUA_DIV || node->b->number != 0.0);
      if (node->scalar_known) {
        /* Round each operation to binary64, as the runtime does. A zero
         * divisor stays dynamic rather than raising a host FP exception. */
        double a = node->a->number, b = node->b->number;
        volatile double value;
        switch (node->op) {
        case ZX_LUA_ADD:
          value = a + b;
          break;
        case ZX_LUA_SUB:
          value = a - b;
          break;
        case ZX_LUA_MUL:
          value = a * b;
          break;
        default:
          value = a / b;
          break;
        }
        node->number = value;
      }
    } else if (node->op >= LUA_COMPARE_BASE &&
               node->op <= LUA_COMPARE_BASE + ZX_LUA_GE &&
               ((left == LUA_SCALAR_NUMBER && right == LUA_SCALAR_NUMBER) ||
                (left && right &&
                 (node->op == LUA_COMPARE_BASE + ZX_LUA_EQ ||
                  node->op == LUA_COMPARE_BASE + ZX_LUA_NE)))) {
      kind = LUA_SCALAR_BOOLEAN;
    }
    break;
  }
  case LUA_AND:
  case LUA_OR: {
    int left = scalar_expression(node->a, locals, numbers);
    int right = scalar_expression(node->b, locals, numbers);
    int truth = scalar_truth(node->a);
    if (left && right && truth >= 0) {
      /* Zero and empty text are true in Lua. Keep the selected operand's
       * proof even when its type differs from the unused operand. Lowering
       * still evaluates the expression with its original short circuit. */
      const LuaNode *selected =
          (node->kind == LUA_AND ? truth : !truth) ? node->b : node->a;
      kind = selected->scalar_kind;
      node->scalar_known = selected->scalar_known;
      node->number = selected->number;
      node->scalar_length_known = selected->scalar_length_known;
      node->scalar_length = selected->scalar_length;
    } else if (left && left == right) {
      kind = left;
      node->scalar_known =
          node->a->scalar_known && node->b->scalar_known &&
          !memcmp(&node->a->number, &node->b->number, sizeof node->a->number);
      node->number = node->a->number;
      node->scalar_length_known = node->a->scalar_length_known &&
                                  node->b->scalar_length_known &&
                                  node->a->scalar_length == node->b->scalar_length;
      node->scalar_length = node->a->scalar_length;
    }
    break;
  }
  default:
    break;
  }
  node->scalar_kind = kind;
  return kind;
}

static const ScalarLocal *numeric_local_binding(const ScalarLocal *locals,
                                                const LuaVar *var) {
  for (; locals; locals = locals->next) {
    if (locals->var == var) {
      return locals;
    }
  }
  return NULL;
}

/* Conditions may use scalar truth or proven comparisons without exposing an
 * environment or running a metamethod. They do not acquire a constant value. */
static int scalar_condition(LuaNode *node, ScalarLocal *locals, int *numbers) {
  if (node->kind == LUA_PAREN || (node->kind == LUA_UNARY && node->op == ZX_LUA_NOT)) {
    return scalar_condition(node->a, locals, numbers);
  }
  if (node->kind == LUA_AND || node->kind == LUA_OR) {
    return scalar_condition(node->a, locals, numbers) &&
           scalar_condition(node->b, locals, numbers);
  }
  return scalar_expression(node, locals, numbers) != 0;
}

static int scalar_assigns(const LuaNode *node, const LuaVar *var) {
  for (; node; node = node->next) {
    if (node->kind == LUA_ASSIGN) {
      for (const LuaNode *target = node->a; target; target = target->next) {
        if (target->kind == LUA_LOCAL && target->var == var) {
          return 1;
        }
      }
    }
    if (scalar_assigns(node->a, var) || scalar_assigns(node->b, var) ||
        scalar_assigns(node->c, var) || scalar_assigns(node->d, var) ||
        scalar_assigns(node->list, var)) {
      return 1;
    }
  }
  return 0;
}

static int scalar_output_body(Frontend *f, LuaNode *node, ScalarLocal **state,
                              int *numbers, int *prints) {
  ScalarLocal *locals = *state;
  for (; node; node = node->next) {
    if (node->kind == LUA_LOCAL_STATEMENT || node->kind == LUA_ASSIGN) {
      if (!node->list || node->list->next) {
        return 0;
      }
      LuaVar *var;
      if (node->kind == LUA_LOCAL_STATEMENT) {
        var = node->vars;
        if (!var || var->next || var->captured) {
          return 0;
        }
      } else {
        if (!node->a || node->a->next || node->a->kind != LUA_LOCAL) {
          return 0;
        }
        var = node->a->var;
      }
      int kind = scalar_expression(node->list, locals, numbers);
      if (!kind) {
        return 0;
      }
      /* Persistent bindings keep sibling branch states independent. */
      ScalarLocal *local = source_alloc(&f->arena, sizeof *local);
      *local = (ScalarLocal){.var = var,
                             .kind = kind,
                             .known = node->list->scalar_known,
                             .number = node->list->number,
                             .length_known = node->list->scalar_length_known,
                             .length = node->list->scalar_length,
                             .next = locals};
      locals = local;
    } else if (node->kind == LUA_DO) {
      if (!scalar_output_body(f, node->a, &locals, numbers, prints)) {
        return 0;
      }
    } else if (node->kind == LUA_IF) {
      if (!scalar_condition(node->a, locals, numbers)) {
        return 0;
      }
      ScalarLocal *yes = locals, *no = locals;
      if (!scalar_output_body(f, node->b->a, &yes, numbers, prints) ||
          (node->c &&
           !scalar_output_body(f, node->c->kind == LUA_IF ? node->c : node->c->a, &no,
                               numbers, prints))) {
        return 0;
      }
      ScalarLocal *merged = locals;
      for (const ScalarLocal *prior = locals; prior; prior = prior->next) {
        if (numeric_local_binding(locals, prior->var) != prior) {
          continue;
        }
        const ScalarLocal *left = numeric_local_binding(yes, prior->var);
        const ScalarLocal *right = numeric_local_binding(no, prior->var);
        if (!left || !right || left->kind != right->kind) {
          return 0;
        }
        ScalarLocal *local = source_alloc(&f->arena, sizeof *local);
        *local = (ScalarLocal){
            .var = prior->var,
            .kind = left->kind,
            .known = left->known && right->known &&
                     !memcmp(&left->number, &right->number, sizeof left->number),
            .number = left->number,
            .length_known = left->length_known && right->length_known &&
                            left->length == right->length,
            .length = left->length,
            .next = merged};
        merged = local;
      }
      locals = merged;
    } else if (node->kind == LUA_NUMERIC_FOR || node->kind == LUA_WHILE ||
               node->kind == LUA_REPEAT) {
      int counted = node->kind == LUA_NUMERIC_FOR;
      LuaNode *body = counted ? node->d->a : node->b->a;
      if (counted &&
          (!node->vars || node->vars->captured ||
           scalar_expression(node->a, locals, numbers) != LUA_SCALAR_NUMBER ||
           scalar_expression(node->b, locals, numbers) != LUA_SCALAR_NUMBER ||
           (node->c &&
            scalar_expression(node->c, locals, numbers) != LUA_SCALAR_NUMBER))) {
        return 0;
      }
      /* A repeated assignment invalidates its incoming constant before the
       * first read, even when the first iteration would see that constant.
       * The type is an invariant checked against every normal backedge below.
       * Breaks, jumps, returns and unproven calls reject the whole proof. */
      ScalarLocal *head = locals;
      for (const ScalarLocal *prior = locals; prior; prior = prior->next) {
        if (numeric_local_binding(locals, prior->var) == prior &&
            scalar_assigns(body, prior->var)) {
          ScalarLocal *local = source_alloc(&f->arena, sizeof *local);
          *local = (ScalarLocal){.var = prior->var, .kind = prior->kind, .next = head};
          head = local;
        }
      }
      ScalarLocal *after = head;
      if (counted) {
        ScalarLocal *local = source_alloc(&f->arena, sizeof *local);
        *local =
            (ScalarLocal){.var = node->vars, .kind = LUA_SCALAR_NUMBER, .next = after};
        after = local;
      } else if (node->kind == LUA_WHILE && !scalar_condition(node->a, head, numbers)) {
        return 0;
      }
      if (!scalar_output_body(f, body, &after, numbers, prints) ||
          (node->kind == LUA_REPEAT && !scalar_condition(node->a, after, numbers))) {
        return 0;
      }
      for (const ScalarLocal *prior = head; prior; prior = prior->next) {
        if (numeric_local_binding(head, prior->var) != prior) {
          continue;
        }
        const ScalarLocal *last = numeric_local_binding(after, prior->var);
        if (!last || last->kind != prior->kind) {
          return 0;
        }
      }
      locals = head;
    } else if (node->kind == LUA_CALL_STATEMENT) {
      LuaNode *call = node->a;
      if (call->kind != LUA_CALL || call->a->kind != LUA_GLOBAL ||
          strcmp(call->a->text, "print")) {
        return 0;
      }
      for (LuaNode *arg = call->list; arg; arg = arg->next) {
        int kind = scalar_expression(arg, locals, numbers);
        if (!kind) {
          return 0;
        }
        *numbers |= kind == LUA_OPTIONAL_NUMBER ||
                    (kind == LUA_SCALAR_NUMBER && !arg->scalar_digits &&
                     !lua_scalar_integer(arg));
      }
      (*prints)++;
    } else {
      return 0;
    }
  }
  *state = locals;
  return 1;
}

static int scalar_output(Frontend *f, LuaModule *lua, int *numbers) {
  ScalarLocal *locals = NULL;
  int prints = 0;
  return scalar_output_body(f, lua->chunk->body, &locals, numbers, &prints) &&
         (prints != 0 || names_global(lua, "os"));
}

/* A closed scalar chunk cannot acquire a metatable or expose a function.
 * Record numeric operand proofs on expression nodes for shared lowering.
 * Loops additionally require stable bindings across every backedge. */
static int numeric_local_expression(LuaNode *node, const ScalarLocal *locals) {
  if (!node) {
    return 0;
  }
  int numeric = 0;
  switch (node->kind) {
  case LUA_NUMBER:
    numeric = 1;
    break;
  case LUA_LOCAL:
    if (node->var->captured) {
      return 0;
    }
    const ScalarLocal *local = numeric_local_binding(locals, node->var);
    numeric = local && local->kind == LUA_SCALAR_NUMBER;
    break;
  case LUA_PAREN:
    numeric = numeric_local_expression(node->a, locals);
    break;
  case LUA_UNARY:
    numeric = numeric_local_expression(node->a, locals) && node->op == ZX_LUA_UNM;
    break;
  case LUA_BINARY: {
    int left = numeric_local_expression(node->a, locals);
    int right = numeric_local_expression(node->b, locals);
    numeric = node->op <= ZX_LUA_DIV && left && right;
    break;
  }
  case LUA_AND:
  case LUA_OR: {
    int left = numeric_local_expression(node->a, locals);
    int right = numeric_local_expression(node->b, locals);
    numeric = left && right;
    break;
  }
  }
  node->scalar_kind = numeric ? LUA_SCALAR_NUMBER : 0;
  node->scalar_known = 0;
  return numeric;
}

/* Without a backedge a later assignment cannot change an earlier read. Check
 * the whole topology before recording per-use proofs. The scalar-only caller
 * has already excluded captures, calls, incoming arguments and table values. */
static int acyclic_numeric_body(const LuaNode *node) {
  for (; node; node = node->next) {
    switch (node->kind) {
    case LUA_NUMERIC_FOR:
    case LUA_WHILE:
    case LUA_REPEAT:
    case LUA_GOTO:
    case LUA_LABEL:
    case LUA_BREAK:
      return 0;
    case LUA_LOCAL_STATEMENT:
      if (!node->vars || node->vars->next || !node->list || node->list->next) {
        return 0;
      }
      break;
    case LUA_ASSIGN:
      if (!node->a || node->a->kind != LUA_LOCAL || node->a->next || !node->list ||
          node->list->next) {
        return 0;
      }
      break;
    default:
      break;
    }
    if (!acyclic_numeric_body(node->a) || !acyclic_numeric_body(node->b) ||
        !acyclic_numeric_body(node->c) || !acyclic_numeric_body(node->d) ||
        !acyclic_numeric_body(node->list)) {
      return 0;
    }
  }
  return 1;
}

static ScalarLocal *numeric_flow_body(Frontend *f, LuaNode *node, ScalarLocal *locals) {
  for (; node; node = node->next) {
    if (node->kind == LUA_LOCAL_STATEMENT || node->kind == LUA_ASSIGN) {
      int kind = numeric_local_expression(node->list, locals) ? LUA_SCALAR_NUMBER : 0;
      ScalarLocal *local = source_alloc(&f->arena, sizeof *local);
      *local = (ScalarLocal){.var = node->kind == LUA_LOCAL_STATEMENT ? node->vars
                                                                      : node->a->var,
                             .kind = kind,
                             .next = locals};
      locals = local;
    } else if (node->kind == LUA_DO) {
      locals = numeric_flow_body(f, node->a, locals);
    } else if (node->kind == LUA_IF) {
      numeric_local_expression(node->a, locals);
      ScalarLocal *yes = numeric_flow_body(f, node->b->a, locals);
      ScalarLocal *no =
          node->c ? numeric_flow_body(f, node->c->kind == LUA_IF ? node->c : node->c->a,
                                      locals)
                  : locals;
      ScalarLocal *merged = locals;
      for (const ScalarLocal *prior = locals; prior; prior = prior->next) {
        if (numeric_local_binding(locals, prior->var) != prior) {
          continue;
        }
        const ScalarLocal *left = numeric_local_binding(yes, prior->var);
        const ScalarLocal *right = numeric_local_binding(no, prior->var);
        int numeric = left && right && left->kind == LUA_SCALAR_NUMBER &&
                      right->kind == LUA_SCALAR_NUMBER;
        ScalarLocal *local = source_alloc(&f->arena, sizeof *local);
        *local = (ScalarLocal){
            .var = prior->var, .kind = numeric ? LUA_SCALAR_NUMBER : 0, .next = merged};
        merged = local;
      }
      locals = merged;
    } else if (node->kind == LUA_RETURN) {
      for (LuaNode *value = node->list; value; value = value->next) {
        numeric_local_expression(value, locals);
      }
    }
  }
  return locals;
}

static int numeric_body(Frontend *f, LuaNode *node, ScalarLocal *locals) {
  for (; node; node = node->next) {
    if (node->kind == LUA_LOCAL_STATEMENT || node->kind == LUA_ASSIGN) {
      if (!node->list || node->list->next) {
        return 0;
      }
      int kind = numeric_local_expression(node->list, locals) ? LUA_SCALAR_NUMBER : 0;
      LuaVar *var = node->kind == LUA_LOCAL_STATEMENT ? node->vars
                    : node->a && node->a->kind == LUA_LOCAL && !node->a->next
                        ? node->a->var
                        : NULL;
      if (!var || var->captured || (node->kind == LUA_LOCAL_STATEMENT && var->next)) {
        return 0;
      }
      for (const ScalarLocal *prior = locals; prior; prior = prior->next) {
        if (prior->var == var) {
          if (prior->kind == LUA_SCALAR_NUMBER && !kind) {
            return 0;
          }
          break;
        }
      }
      ScalarLocal *local = source_alloc(&f->arena, sizeof *local);
      *local = (ScalarLocal){.var = var, .kind = kind, .next = locals};
      locals = local;
    } else if (node->kind == LUA_NUMERIC_FOR) {
      if (!node->vars || node->vars->captured ||
          !numeric_local_expression(node->a, locals) ||
          !numeric_local_expression(node->b, locals) ||
          (node->c && !numeric_local_expression(node->c, locals))) {
        return 0;
      }
      ScalarLocal binding = {
          .var = node->vars, .kind = LUA_SCALAR_NUMBER, .next = locals};
      if (!numeric_body(f, node->d->a, &binding)) {
        return 0;
      }
    } else if (node->kind == LUA_DO) {
      if (!numeric_body(f, node->a, locals)) {
        return 0;
      }
    } else if (node->kind == LUA_WHILE || node->kind == LUA_REPEAT) {
      numeric_local_expression(node->a, locals);
      if (!numeric_body(f, node->b->a, locals)) {
        return 0;
      }
    } else if (node->kind == LUA_IF) {
      numeric_local_expression(node->a, locals);
      if (!numeric_body(f, node->b->a, locals) ||
          (node->c &&
           !numeric_body(f, node->c->kind == LUA_IF ? node->c : node->c->a, locals))) {
        return 0;
      }
    } else if (node->kind == LUA_RETURN) {
      for (LuaNode *value = node->list; value; value = value->next) {
        numeric_local_expression(value, locals);
      }
    } else if (node->kind != LUA_BREAK) {
      return 0;
    }
  }
  return 1;
}

static int names_family(LuaModule *lua, size_t family) {
  if (lua->closed_environment && family == LUA_FAMILY_BASE) {
    return 0;
  }
  if (lua->closed_environment && family == LUA_FAMILY_STRING) {
    return lua->needs_string;
  }
  if (family == LUA_FAMILY_STRING) {
    return lua->indexes || names_global(lua, "string");
  }
  if (!families[family].globals) {
    return 1;
  }
  for (const char *const *name = families[family].globals; *name; name++) {
    if (family == LUA_FAMILY_PACKAGE && !strcmp(*name, "require") &&
        !reaches_globals(lua)) {
      continue; /* Literal resolved imports do not use runtime package loaders. */
    }
    if (names_global(lua, *name)) {
      return 1;
    }
  }
  return 0;
}

/* The base library's globals. Each is its own export of base.c, so an
 * image keeps only the entries some chunk installs. */
static const char *const base_names[] = {
    "assert",   "collectgarbage", "error",      "gcinfo", "getfenv", "getmetatable",
    "ipairs",   "newproxy",       "next",       "pairs",  "pcall",   "print",
    "rawequal", "rawget",         "rawset",     "select", "setfenv", "setmetatable",
    "tonumber", "tostring",       "type",       "unpack", "xpcall",  "_VERSION",
    "load",     "loadfile",       "loadstring", "dofile", NULL};

static void select_base(LuaModule *lua) {
  Scope *scope = lua->families[LUA_FAMILY_BASE]->scope;
  SourceModule *base = lua->families[LUA_FAMILY_BASE];
  lua->install = frontend_find(scope, "install", 0);
  if (!lua->install) {
    source_error(&base->source, 0, "the ziran/lua base module has no install entry");
  }
  int all = reaches_globals(lua);
  for (size_t k = 0; base_names[k]; k++) {
    const char *name = base_names[k];
    /* print and pairs call tostring and next; the package library raises
       through the error it reads from the globals when it opens. */
    int named = names_global(lua, name) ||
                (!strcmp(name, "tostring") && names_global(lua, "print")) ||
                (!strcmp(name, "next") && names_global(lua, "pairs")) ||
                (!strcmp(name, "error") && lua->families[LUA_FAMILY_PACKAGE]);
    if (!all && !named) {
      continue;
    }
    Symbol *function = frontend_find(scope, name, 0);
    if (!function) {
      source_error(&base->source, 0, "the ziran/lua base module has no '%s' entry",
                   name);
    }
    lua->installs[lua->install_count] = function;
    lua->install_names[lua->install_count++] = name;
  }
}

/* Literal fields on any receiver can be string methods. Computed reads
 * and exposed library tables retain all members. With a null member, only
 * check whether the library table itself escapes literal access. */
static int family_member(const LuaNode *node, const LuaNode *parent, const char *family,
                         const char *member) {
  int found = 0;
  for (; node; node = node->next) {
    int names_family = (node->kind == LUA_GLOBAL && !strcmp(node->text, family)) ||
                       text_is(global_field(node), family);
    if (names_family && (!parent || parent->kind != LUA_INDEX || parent->a != node ||
                         !parent->b || parent->b->kind != LUA_STRING)) {
      return 1;
    }
    if (member && !strcmp(family, "string")) {
      if (node->kind == LUA_INDEX && node->b && node->b->kind != LUA_STRING &&
          node->b->kind != LUA_NUMBER) {
        return 1;
      }
      if (node->kind == LUA_METHOD && !strcmp(node->text, member)) {
        found = 1;
      }
    }
    if (member && node->kind == LUA_INDEX && node->b && node->b->kind == LUA_STRING &&
        !strcmp(node->b->text, member) &&
        (!strcmp(family, "string") ||
         (node->a->kind == LUA_GLOBAL && !strcmp(node->a->text, family)) ||
         text_is(global_field(node->a), family))) {
      found = 1;
    }
    found |= family_member(node->a, node, family, member) |
             family_member(node->b, node, family, member) |
             family_member(node->c, node, family, member) |
             family_member(node->d, node, family, member) |
             family_member(node->list, node, family, member);
    if (node->function) {
      found |= family_member(node->function->body, NULL, family, member);
    }
  }
  return found;
}

static void select_family(LuaModule *lua, size_t k) {
  static const char *const strings[] = {"byte",   "char",    "dump", "find",  "format",
                                        "gmatch", "gsub",    "len",  "lower", "match",
                                        "rep",    "reverse", "sub",  "upper", NULL};
  static const char *const tables[] = {
      "array", "concat", "foreach", "foreachi", "getn",     "insert", "maxn",
      "move",  "remove", "setn",    "sort",     "torecord", NULL};
  static const char *const os[] = {"clock",     "date",   "difftime", "execute",
                                   "exit",      "getenv", "remove",   "rename",
                                   "setlocale", "time",   "tmpname",  NULL};
  const char *family = k == LUA_FAMILY_STRING ? "string"
                       : k == LUA_FAMILY_OS   ? "os"
                                              : "table";
  const char *const *names = k == LUA_FAMILY_STRING ? strings
                             : k == LUA_FAMILY_OS   ? os
                                                    : tables;
  Scope *scope = lua->families[k]->scope;
  if (k == LUA_FAMILY_OS && lua->scalar_output) {
    static const char *const entries[LUA_OS_COUNT] = {
        "timestamp", "difference", "scalarTime", "scalarDate",    "dateField",
        "civilTime", "dateType",   "zoneDate",   "componentDate", "localDateType"};
    for (size_t i = 0; i < LUA_OS_COUNT; i++) {
      lua->scalar_os[i] = frontend_find(scope, entries[i], 0);
      if (!lua->scalar_os[i]) {
        source_error(&lua->families[k]->source, 0, "missing Lua OS entry %s",
                     entries[i]);
      }
    }
    return;
  }
  lua->family_opens[k] = frontend_find(scope, "prepare", 0);
  lua->family_install[k] = frontend_find(scope, "install", 0);
  if (!lua->family_opens[k] || !lua->family_install[k]) {
    source_error(&lua->families[k]->source, 0,
                 "the ziran/lua %s family has no member installation exports", family);
  }
  for (; *names; names++) {
    if (!family_member(lua->chunk->body, NULL, family, *names)) {
      continue;
    }
    if (k == LUA_FAMILY_STRING && !strcmp(*names, "dump")) {
      lua->dumpable = 1;
    }
    size_t n = lua->family_count[k]++;
    lua->family_names[k][n] = *names;
    lua->family_members[k][n] = frontend_find(scope, *names, 0);
    if (!lua->family_members[k][n]) {
      source_error(&lua->families[k]->source, 0, "missing Lua member %s.%s", family,
                   *names);
    }
  }
}

static void load_families(Frontend *f, LuaModule *lua, const char *root) {
  int all = reaches_globals(lua);
  for (size_t k = 0; k < LUA_FAMILY_COUNT; k++) {
    if (!all && !names_family(lua, k)) {
      continue;
    }
    char *path = library_file(f, root, families[k].source);
    if (!path) {
      zx_error("ziran/lua has no %s", families[k].source);
    }
    lua->families[k] = frontend_load_path(f, path, 1);
    if (k == LUA_FAMILY_BASE) {
      continue; /* The prologue installs base functions one by one. */
    }
    if (!all && !names_global(lua, "getmetatable") &&
        (k == LUA_FAMILY_STRING || k == LUA_FAMILY_TABLE ||
         (k == LUA_FAMILY_OS && lua->fixed_globals &&
          !family_member(lua->chunk->body, NULL, "os", NULL)))) {
      select_family(lua, k);
      continue;
    }
    if (k == LUA_FAMILY_STRING) {
      lua->dumpable = 1;
    }
    if (k == LUA_FAMILY_JIT) {
      lua->jit_step = frontend_find(lua->families[k]->scope, "step", 0);
      if (!lua->jit_step) {
        source_error(&lua->families[k]->source, 0, "missing JIT loop entry");
      }
      lua->dumpable = 1;
    }
    if (k == LUA_FAMILY_DEBUG) {
      lua->debug_event = frontend_find(lua->families[k]->scope, "event", 0);
      if (!lua->debug_event) {
        source_error(&lua->families[k]->source, 0,
                     "the ziran/lua debug module has no event entry");
      }
    }
    lua->family_opens[k] = frontend_find(lua->families[k]->scope, "open", 0);
    if (!lua->family_opens[k]) {
      source_error(&lua->families[k]->source, 0,
                   "the ziran/lua %s family has no 'open' entry", families[k].source);
    }
  }
}

/* A scalar chunk result cannot expose a Lua table to another image. The
 * initializer exports only the first result, while still evaluating the rest.
 * Keep unknown results (including functions that may later return tables), and
 * inspect returns in chunk blocks without entering nested function bodies. */
static int scalar_result(const LuaNode *value) {
  while (value && value->kind == LUA_PAREN) {
    value = value->a;
  }
  return value && (value->kind == LUA_NIL || value->kind == LUA_TRUE ||
                   value->kind == LUA_FALSE || value->kind == LUA_NUMBER ||
                   value->kind == LUA_STRING);
}

/* With no calls, tables, indexing, functions or incoming arguments, a chunk
 * can only create scalar values. Locals may change scalar type and control
 * flow may repeat, but neither can manufacture a table or expose a closure. */
static int only_scalar_values(const LuaNode *node) {
  for (; node; node = node->next) {
    switch (node->kind) {
    case LUA_LOCAL:
      if (node->var->captured) {
        return 0;
      }
      break;
    case LUA_NIL:
    case LUA_TRUE:
    case LUA_FALSE:
    case LUA_NUMBER:
    case LUA_STRING:
    case LUA_BINARY:
    case LUA_UNARY:
    case LUA_AND:
    case LUA_OR:
    case LUA_PAREN:
    case LUA_LOCAL_STATEMENT:
    case LUA_ASSIGN:
    case LUA_DO:
    case LUA_WHILE:
    case LUA_REPEAT:
    case LUA_IF:
    case LUA_NUMERIC_FOR:
    case LUA_RETURN:
    case LUA_BREAK:
    case LUA_GOTO:
    case LUA_LABEL:
      break;
    default:
      return 0;
    }
    if (!only_scalar_values(node->a) || !only_scalar_values(node->b) ||
        !only_scalar_values(node->c) || !only_scalar_values(node->d) ||
        !only_scalar_values(node->list)) {
      return 0;
    }
  }
  return 1;
}

static int returns_foreign_value(const LuaNode *body) {
  for (; body; body = body->next) {
    if (body->kind == LUA_RETURN && body->list && !scalar_result(body->list)) {
      return 1;
    }
    if (body->kind == LUA_DO && returns_foreign_value(body->a)) {
      return 1;
    }
    if ((body->kind == LUA_WHILE || body->kind == LUA_REPEAT) &&
        returns_foreign_value(body->b->a)) {
      return 1;
    }
    if ((body->kind == LUA_NUMERIC_FOR || body->kind == LUA_GENERIC_FOR) &&
        returns_foreign_value(body->d->a)) {
      return 1;
    }
    if (body->kind == LUA_IF &&
        (returns_foreign_value(body->b->a) ||
         (body->c &&
          returns_foreign_value(body->c->kind == LUA_IF ? body->c : body->c->a)))) {
      return 1;
    }
  }
  return 0;
}

/* Another language can import this image. Its property reads and writes on a Lua
 * table then use these exports of the image's own library. */
static void keep_foreign(LuaModule *lua) {
  static const char *const names[] = {"foreign_table", "foreign_get", "foreign_has",
                                      "foreign_set", "foreign_list"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    Symbol *symbol = lua->library ? frontend_find(lua->library->scope, names[i], 0) : 0;
    if (symbol && lua->kept_count < LUA_BASE_LIMIT) {
      lua->kept_modules[lua->kept_count] = lua->library;
      lua->kept[lua->kept_count++] = symbol;
    }
  }
}

static LuaModule *parse_module(Frontend *f, SourceModule *m) {
  int root = f->modules == m && !m->next;
  if (root) {
    const char *slash = strrchr(m->path, '/');
    size_t dir = slash ? (size_t)(slash - m->path) + 1 : 0;
    char *conf = source_alloc(&f->arena, dir + 9);
    memcpy(conf, m->path, dir);
    strcpy(conf + dir, "conf.lua");
    if (strcmp(conf, m->path) && existing_file(f, conf)) {
      root = 0;
      frontend_load_path(f, conf, 1);
    }
  }
  LuaModule *lua = lua_parse(f, m, resolve_module);
  int host_environment = 0;
  for (size_t i = 0; i < lua->global_count; i++) {
    resolve_global(f, &lua->globals[i]);
    host_environment |= lua->globals[i].open || lua->globals[i].run;
  }
  /* No other statement can replace print, tostring or stdout. Strict UTF-8
   * round-trips through neutral text without changing the output bytes. */
  LuaNode *stmt = lua->chunk->body;
  if (root && !host_environment && stmt && !stmt->next &&
      stmt->kind == LUA_CALL_STATEMENT) {
    LuaNode *call = stmt->a, *arg = call->list;
    if (call->kind == LUA_CALL &&
        ((call->a->kind == LUA_GLOBAL && !strcmp(call->a->text, "print")) ||
         (!f->package_entry && !host_environment &&
          text_is(global_field(call->a), "print"))) &&
        arg && !arg->next && arg->kind == LUA_STRING) {
      if (zx_text_utf8_valid((const unsigned char *)arg->text, arg->length)) {
        m->tree = source_print_line(&m->source, stmt->start, arg->text, arg->length);
        return NULL;
      }
    }
  }
  lua->closed_environment =
      root && !lua->global_count && closed_body(lua->chunk->body, &lua->needs_string);
  int scalar_numbers = 0;
  lua->scalar_output = root && !host_environment && !f->package_entry &&
                       !lua->dependencies && scalar_output(f, lua, &scalar_numbers);
  lua->numeric_locals =
      root && lua->closed_environment && only_scalar_values(lua->chunk->body);
  if (lua->numeric_locals) {
    if (acyclic_numeric_body(lua->chunk->body)) {
      numeric_flow_body(f, lua->chunk->body, NULL);
    } else {
      lua->numeric_locals = numeric_body(f, lua->chunk->body, NULL);
    }
  }
  if (lua->scalar_output) {
    lua->closed_environment = 1;
    lua->needs_string = 0;
  }
  lua->indexes = indexes(lua->chunk->body);
  /* Incoming modules, host entry points, startup code and published closures can
   * observe the shared environment beyond the literal fields in this chunk. */
  lua->fixed_globals = root && !f->package_entry && !lua->dependencies &&
                       !host_environment && !returns_foreign_value(lua->chunk->body);
  lua->needs_math = reaches_globals(lua) || names_global(lua, "math");
  load_library(f, lua, m);
  if (lua->scalar_output && scalar_numbers) {
    const char *root_path =
        f->compiler_root && *f->compiler_root ? f->compiler_root : getenv("ZIRAN_ROOT");
    char *path = library_file(f, root_path, "number_format.c");
    if (!path) {
      zx_error("ziran/lua has no number_format.c");
    }
    lua->number_format = frontend_load_path(f, path, 1);
    lua->number_text = frontend_find(lua->number_format->scope, "format", 0);
    if (!lua->number_text) {
      source_error(&m->source, 0, "the ziran/lua number formatter has no format entry");
    }
  }
  load_families(f, lua,
                f->compiler_root && *f->compiler_root ? f->compiler_root
                                                      : getenv("ZIRAN_ROOT"));
  if (lua->families[LUA_FAMILY_BASE]) {
    lua->bootstrap = frontend_find(lua->families[LUA_FAMILY_BASE]->scope, "globals", 0);
    select_base(lua);
  }
  if (!lua->closed_environment && !lua->bootstrap) {
    source_error(&m->source, 0, "the ziran/lua base module has no globals entry");
  }
  for (size_t i = 0; i < lua->global_count; i++) {
    keep_required(lua, m, &lua->globals[i]);
    /* Host entry points receive the environment and can observe its math
       binding without a Lua source reference. */
    if (lua->globals[i].open || lua->globals[i].run) {
      lua->needs_math = 1;
    }
  }
  if (root && returns_foreign_value(lua->chunk->body) &&
      !(lua->closed_environment && only_scalar_values(lua->chunk->body))) {
    keep_foreign(lua);
  }
  return lua;
}

/* Files a program loads by name

   A host module names its functions that load a Lua file (LuaGlobal.loaders). A
   call with a literal name adds that file to the program. Every other use can
   name any file, so it adds each Lua file of the project. */

typedef struct {
  Frontend *frontend;
  Skipped **seen; /* code given as text */
  LuaModule *entry;
  SourceModule *entry_module;
  const LuaGlobal *global;
  const char *owner, *function; /* "filesystem" (or NULL) and "load" */
  size_t owner_length;
  int escapes; /* the owner is also used as a value: local fs = love.filesystem */
  int every;   /* a name is not known: any file of the project */
  int texts;   /* the code may be text of the source, also after writing a file */
  int added;
} Loader;

static int is_field(const LuaNode *n, const char *name, size_t length) {
  return n->kind == LUA_INDEX && n->b && n->b->kind == LUA_STRING &&
         n->b->length == length && !memcmp(n->b->text, name, length);
}

static int is_loader(const Loader *l, const LuaNode *n) {
  if (!is_field(n, l->function, strlen(l->function))) {
    return 0;
  }
  if (!l->owner || is_field(n->a, l->owner, l->owner_length)) {
    return 1;
  }
  return l->escapes &&
         !(n->a->kind == LUA_GLOBAL && !strcmp(n->a->text, l->global->name));
}

static void find_escapes(Loader *l, const LuaNode *n, int held) {
  for (; n; n = n->next) {
    if (!held && is_field(n, l->owner, l->owner_length)) {
      l->escapes = 1;
    }
    find_escapes(l, n->a, n->kind == LUA_INDEX && n->b && n->b->kind == LUA_STRING);
    find_escapes(l, n->b, 0);
    find_escapes(l, n->c, 0);
    find_escapes(l, n->d, 0);
    find_escapes(l, n->list, 0);
    if (n->function) {
      find_escapes(l, n->function->body, 0);
    }
  }
}

static void add_file(Loader *l, const char *path, int named) {
  Frontend *f = l->frontend;
  char *found = existing_file(f, path);
  if (!found) {
    l->texts = 1;
  }
  size_t length = found ? strlen(found) : 0;
  if (length < 4 || strcmp(found + length - 4, ".lua")) {
    return;
  }
  if (!strcmp(found, l->entry_module->path)) {
    l->entry->loadable = 1;
    return;
  }
  SourceModule *newest = f->modules, *m = loadable_module(f, found, named);
  if (m && m->lua) {
    ((LuaModule *)m->lua)->loadable = 1;
  }
  l->added |= f->modules != newest;
}

/* Text in the source that may be code: newThread([[ ... ]]). Every Lua file
 * that does something has a call, an assignment or several lines. */
static int is_code(const LuaNode *n) {
  return n->kind == LUA_STRING && !memchr(n->text, 0, n->length) &&
         (memchr(n->text, '\n', n->length) || memchr(n->text, '(', n->length) ||
          memchr(n->text, '=', n->length));
}

static void add_text(Loader *l, const LuaNode *n) {
  Frontend *f = l->frontend;
  char *text = source_text(&f->arena, n->text, n->length);
  for (Skipped *s = *l->seen; s; s = s->next) {
    if (!strcmp(s->path, text)) {
      return;
    }
  }
  Skipped *s = source_alloc(&f->arena, sizeof *s);
  *s = (Skipped){text, *l->seen};
  *l->seen = s;
  char path[32];
  snprintf(path, sizeof path, "code %u.lua", f->lua_texts + 1);
  if (!parses(f, path, text)) {
    return;
  }
  f->lua_files++;
  f->lua_texts++;
  SourceModule *m = frontend_load_text(f, path, text);
  f->lua_files--;
  ((LuaModule *)m->lua)->loadable = 1;
  l->added = 1;
}

/* When it is unknown what a loader gets, any text in the source may be it. */
static void add_texts(Loader *l, const LuaNode *n) {
  for (; n; n = n->next) {
    if (is_code(n)) {
      add_text(l, n);
    }
    add_texts(l, n->a);
    add_texts(l, n->b);
    add_texts(l, n->c);
    add_texts(l, n->d);
    add_texts(l, n->list);
    if (n->function) {
      add_texts(l, n->function->body);
    }
  }
}

static void add_folder(Loader *l, const char *folder, int depth) {
  Frontend *f = l->frontend;
  char **names;
  int count = host_list(folder, &names);
  for (int i = 0; i < count; i++) {
    size_t length = strlen(names[i]);
    char *path =
        source_alloc(&f->arena, strlen(folder) + length + sizeof "//ziran.toml");
    sprintf(path, "%s/%s", folder, names[i]);
    HostFileInfo status;
    if (names[i][0] == '.' || host_stat(path, 0, &status)) {
      free(names[i]);
      continue;
    }
    if (status.kind == HOST_DIRECTORY) {
      /* Leave out built files, installed packages and other projects. */
      char *end = path + strlen(path);
      strcpy(end, "/ziran.toml");
      int skip = depth == 32 || !strcmp(names[i], "build") ||
                 !strcmp(names[i], "node_modules") || host_readable(path);
      *end = 0;
      if (!skip) {
        add_folder(l, path, depth + 1);
      }
    } else if (length > 4 && !strcmp(names[i] + length - 4, ".lua")) {
      add_file(l, path, 0);
    }
    free(names[i]);
  }
  if (count >= 0) {
    free(names);
  }
}

static void find_loads(Loader *l, const LuaNode *n) {
  for (; n; n = n->next) {
    const LuaNode *object = n->a;
    if (n->kind == LUA_CALL && is_loader(l, n->a) && n->list &&
        n->list->kind == LUA_STRING) {
      const char *name = n->list->text;
      if (!memchr(name, '\n', n->list->length) && !memchr(name, 0, n->list->length)) {
        const char *folder = l->frontend->entry_dir;
        char *path =
            source_alloc(&l->frontend->arena, strlen(folder) + n->list->length + 2);
        sprintf(path, "%s/%.*s", folder, (int)n->list->length, name);
        add_file(l, path, 1);
      }
      if (is_code(n->list)) {
        add_text(l, n->list);
      }
      object = n->a->a;
    } else if (is_loader(l, n)) {
      l->every = l->texts = 1;
    }
    find_loads(l, object);
    find_loads(l, n->b);
    find_loads(l, n->c);
    find_loads(l, n->d);
    find_loads(l, n->list);
    if (n->function) {
      find_loads(l, n->function->body);
    }
  }
}

static LuaModule *module_at(const Loader *l, const SourceModule *m) {
  return m == l->entry_module ? l->entry : m->lua;
}

/* Added files can load further ones, so repeat until nothing is new. */
static void add_loads(Loader *l) {
  do {
    l->added = 0;
    for (SourceModule *m = l->frontend->modules; m && l->owner; m = m->next) {
      if (module_at(l, m)) {
        find_escapes(l, module_at(l, m)->chunk->body, 0);
      }
    }
    for (SourceModule *m = l->frontend->modules; m; m = m->next) {
      if (module_at(l, m)) {
        find_loads(l, module_at(l, m)->chunk->body);
      }
    }
    for (SourceModule *m = l->frontend->modules; m && l->texts; m = m->next) {
      if (module_at(l, m)) {
        add_texts(l, module_at(l, m)->chunk->body);
      }
    }
    if (l->every) {
      add_folder(l, l->frontend->entry_dir, 0);
    }
  } while (l->added);
}

static LuaModule *lua_parse_file(Frontend *f, SourceModule *m) {
  f->lua_depth++;
  LuaModule *lua = parse_module(f, m);
  if (f->lua_depth == 1 && lua) {
    Skipped *seen = NULL;
    Loader base = {.frontend = f, .seen = &seen, .entry = lua, .entry_module = m};
    const LuaGlobal *global = NULL;
    for (SourceModule *s = f->modules; s && !global; s = s->next) {
      LuaModule *module = module_at(&base, s);
      for (size_t i = 0; module && i < module->global_count; i++) {
        if (module->globals[i].loader_count) {
          global = &module->globals[i];
        }
      }
    }
    for (size_t i = 0; global && i < global->loader_count; i++) {
      Loader l = base;
      const char *dot = strrchr(global->loaders[i], '.');
      l.global = global;
      l.owner = dot ? global->loaders[i] : NULL;
      l.owner_length = dot ? (size_t)(dot - l.owner) : 0;
      l.function = dot ? dot + 1 : global->loaders[i];
      add_loads(&l);
    }
  }
  f->lua_depth--;
  return lua;
}

static void read_file(Frontend *f, SourceModule *m) {
  m->lua = lua_parse_file(f, m);
}

static void lower_file(Frontend *f, SourceModule *m) {
  lua_lower(f, m, 0);
}

const Language lua_language = {.read = read_file, .lower = lower_file};
