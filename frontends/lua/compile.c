/* Optional source-to-image service, using the command-line compiler's exact
 * Lua frontend and ZX01 encoder. Compilation is isolated from execution. */
#include "lua.h"
#include "../../codegen/emit.h"
#include "../../../zx/heap.h"
#include "../../../zx/opcodes.h"
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void source_error(Source *s, size_t at, const char *format, ...) {
  size_t line = 1;
  for (size_t i = 0; i < at && i < s->length; i++) {
    line += s->text[i] == '\n';
  }
  char detail[512], message[1024];
  va_list args;
  va_start(args, format);
  vsnprintf(detail, sizeof detail, format, args);
  va_end(args);
  snprintf(message, sizeof message, "%s:%zu: %s", s->path, line, detail);
  s->arena->script_error = malloc(strlen(message) + 1);
  if (!s->arena->script_error) {
    zx_error("out of memory");
  }
  strcpy(s->arena->script_error, message);
  longjmp(*s->arena->script_syntax, 1);
}

static char *chunkid(Arena *arena, const char *name, const char *text, size_t length) {
  if (name && (name[0] == '=' || name[0] == '@')) {
    return source_text(arena, name + 1, strlen(name + 1));
  }
  const char *value = name ? name : text;
  size_t size = name ? strlen(name) : length;
  size_t keep = size > 60 ? 60 : size, line = 0;
  while (line < keep && value[line] != '\n') {
    line++;
  }
  char buffer[96];
  snprintf(buffer, sizeof buffer, "[string \"%.*s%s\"]", (int)line, value,
           line < size ? "..." : "");
  return source_text(arena, buffer, strlen(buffer));
}

static void emit(CodeBuffer *buffer, ZxFunction *fn, unsigned op, const uint32_t *args,
                 size_t count, int result, unsigned reg) {
  append_instruction(buffer, fn, op, args, count, result, reg);
}

static unsigned empty_initializer(Frontend *f, unsigned module) {
  ZxProgram *p = &f->runtime->program;
  unsigned index = p->function_count++;
  p->functions = realloc(p->functions, p->function_count * sizeof *p->functions);
  if (!p->functions) {
    zx_error("out of memory");
  }
  ZxFunction *fn = &p->functions[index];
  *fn = (ZxFunction){.module = module, .name = p->modules[module].id, .registers = 1};
  CodeBuffer buffer = {0};
  emit(&buffer, fn, ZX_OP_UNDEFINED, NULL, 0, 1, 0);
  emit(&buffer, fn, ZX_OP_RETURN, (uint32_t[]){0}, 1, 0, 0);
  return index;
}

static void library_stub(Frontend *f, SourceModule *m) {
  static const char *const names[] = LUA_LIBRARY_ENTRIES;
  ZxProgram *p = &f->runtime->program;
  p->module_count = 2;
  p->modules = calloc(p->module_count, sizeof *p->modules);
  if (!p->modules) {
    zx_error("out of memory");
  }
  ZxModule *stub = &p->modules[0];
  stub->id = frontend_name(f, "@external/ziran/lua/lua");
  stub->slots = stub->export_count = LUA_LIB_COUNT;
  stub->exports = calloc(LUA_LIB_COUNT, sizeof *stub->exports);
  stub->globals = calloc(stub->slots, sizeof *stub->globals);
  p->modules[1].slots = 2;
  p->modules[1].globals = calloc(2, sizeof *p->modules[1].globals);
  if (!stub->exports || !stub->globals || !p->modules[1].globals) {
    zx_error("out of memory");
  }
  SourceModule *library = source_alloc(&f->arena, sizeof *library);
  Symbol *entries = source_alloc(&f->arena, LUA_LIB_COUNT * sizeof *entries);
  LuaModule *lua = m->lua;
  library->index = 0;
  lua->library = library;
  for (unsigned i = 0; i < LUA_LIB_COUNT; i++) {
    stub->exports[i] = (ZxExport){frontend_name(f, names[i]), i, 255, UINT32_MAX};
    entries[i].name = names[i];
    entries[i].slot = (int)i;
    lua->entries[i] = &entries[i];
  }
  stub->init = empty_initializer(f, 0);
  p->modules[1].id = frontend_name(f, m->path);
  p->root = 1;
  p->entry = 0;
  p->view = -1;
  m->index = 1;
}

/* The initializer creates but never executes the chunk. Its caller supplies
 * the environment through the closure's explicit capture cell after loading. */
static void chunk_initializer(Frontend *f) {
  ZxProgram *p = &f->runtime->program;
  unsigned chunk = p->modules[1].init;
  unsigned init = empty_initializer(f, 1);
  ZxFunction *fn = &p->functions[init];
  zx_dispose_function(fn);
  *fn =
      (ZxFunction){.module = 1, .name = p->modules[1].id, .registers = 3, .locals = 1};
  CodeBuffer buffer = {0};
  emit(&buffer, fn, ZX_OP_UNDEFINED, NULL, 0, 1, 0);
  emit(&buffer, fn, ZX_OP_LOCAL_NEW, (uint32_t[]){0, 0}, 2, 0, 0);
  emit(&buffer, fn, ZX_OP_CELL_LOCAL, (uint32_t[]){0}, 1, 1, 1);
  emit(&buffer, fn, ZX_OP_CLOSURE, (uint32_t[]){chunk, 1}, 2, 1, 2);
  emit(&buffer, fn, ZX_OP_GLOBAL_SET, (uint32_t[]){1, 0, 2}, 3, 0, 0);
  emit(&buffer, fn, ZX_OP_RETURN, (uint32_t[]){0}, 1, 0, 0);
  p->modules[1].init = init;
}

#include "live.h"
#include "trace.h"

static int compile_chunk(Frontend *f, SourceModule *m, int live) {
  jmp_buf failure;
  f->arena.script_syntax = &failure;
  if (setjmp(failure)) {
    return 0;
  }
  m->lua = lua_parse(f, m, NULL);
  LuaModule *lua = m->lua;
  lua->dumpable = live == 1;
  if (live && m->source.length >= 6 && m->source.text[0] == 27 && m->source.text[5]) {
    LuaNode *n = lua->chunk->body;
    while (n && n->kind == LUA_LOCAL_STATEMENT && !n->list) {
      n = n->next;
    }
    if (!n || n->kind != LUA_RETURN || !n->list || n->list->kind != LUA_FUNCTION ||
        n->list->next || n->next) {
      source_error(&m->source, 0, "invalid binary function");
    }
  }
  library_stub(f, m);
  lua_lower(f, m, 1);
  if (!live) {
    chunk_initializer(f);
  }
  return 1;
}

/* [verified ZX01 bytes, undefined], or [undefined, syntax diagnostic]. */
static ZxValue compile(ZxRuntime *r, const ZxValue *args, size_t count, int live) {
  if (!count || args[0].type != ZX_STRING ||
      (count > 1 && args[1].type != ZX_VOID && args[1].type != ZX_STRING)) {
    zx_error("lua.compile expects source bytes and an optional chunk name");
  }
  size_t length = args[0].heap->length;
  const char *text = zx_byte_view(r, args[0]);
  if (!text) {
    zx_error("lua.compile expects source bytes");
  }
  char *name = count > 1 && args[1].type == ZX_STRING ? zx_to_utf8(r, args[1]) : NULL;
  ZxRuntime compiler = {0};
  struct FrontendStringPool pool = {0};
  Frontend f = {.runtime = &compiler, .string_pool = &pool};
  SourceModule m = {0};
  m.path = chunkid(&f.arena, name, text, length);
  m.source = (Source){.path = m.path,
                      .text = source_text(&f.arena, text, length),
                      .length = length,
                      .arena = &f.arena};
  f.modules = &m;
  ZxValue result[2] = {zx_void(), zx_void()};
  if (!compile_chunk(&f, &m, live)) {
    result[1] = zx_utf8(r, f.arena.script_error);
  } else if (live == 2) {
    zx_raise_runtime(r);
    result[0] = inspect_chunk(r, &compiler.program, m.lua,
                              length >= 6 && text[0] == 27 && text[5]);
  } else if (live) {
    zx_raise_runtime(r);
    int binary = length >= 6 && text[0] == 27;
    result[0] = attach_chunk(r, &compiler.program, args[2], args[3], binary && text[5]);
    size_t size;
    char *bytes = binary ? NULL : lua_dump_tokens(&m.source, NULL, &size);
    ZxValue dump = binary ? args[0] : zx_byte_string(r, bytes, size);
    free(bytes);
    zx_set(r, result[0], zx_utf8(r, LUA_DUMP_KEY), dump);
  } else {
    CompilerImage image = zx_encode_graph(&compiler.program, &compiler, zx_void());
    zx_raise_runtime(r);
    result[0] = zx_byte_string(r, (const char *)image.data, image.length);
    free(image.data);
  }
  free(name);
  free(pool.slots);
  free(f.arena.script_error);
  source_free(&f.arena);
  for (uint32_t i = 0; i < compiler.program.function_count; i++) {
    free(compiler.program.functions[i].debug_info);
    free(compiler.program.functions[i].debug_scope);
  }
  zx_dispose(&compiler);
  zx_raise_runtime(r);
  return zx_array(r, result, 2);
}

static ZxValue compile_source(ZxRuntime *r, ZxValue self, const ZxValue *args,
                              size_t count) {
  (void)self;
  return compile(r, args, count, 0);
}

static ZxValue load_source(ZxRuntime *r, ZxValue self, const ZxValue *args,
                           size_t count) {
  (void)self;
  if (count != 4 || args[3].type != ZX_ARRAY || args[3].heap->length != LUA_LIB_COUNT) {
    zx_error("invalid Lua runtime bindings");
  }
  return compile(r, args, count, 1);
}

static ZxValue inspect_source(ZxRuntime *r, ZxValue self, const ZxValue *args,
                              size_t count) {
  (void)self;
  return compile(r, args, count, 2);
}

void ziran_lua_compiler_register(ZxRuntime *r, void *platform) {
  (void)platform;
  zx_register_native(r, "lua.compile", compile_source);
  zx_register_native(r, "lua.inspect", inspect_source);
  zx_register_native(r, "lua.trace", compile_trace);
  zx_register_native(r, "lua.address", code_address);
  Loader *loader = calloc(1, sizeof *loader);
  if (!loader) {
    zx_error("out of memory");
  }
  ZxValue state = zx_userdata(r, &loader_class, loader, zx_void());
  zx_register_native_with_captures(r, "lua.load", load_source, &state, 1);
}
