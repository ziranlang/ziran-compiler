/* Link only graphs produced by the local frontend. No caller-supplied image
 * or instruction stream is ever interpreted by this service. */
#include "../../../zx/link_strings.h"
#include "../../../zx/ops01.h"

typedef struct LoaderAllocation {
  void *data;
  struct LoaderAllocation *next;
} LoaderAllocation;

typedef struct {
  size_t strings, modules, functions;
  uint32_t kernels[16]; /* One slot per arithmetic op, operand order and direction. */
  LoaderAllocation *owned;
} Loader;

static void retain(Loader *loader, void *data) {
  if (data) {
    LoaderAllocation *item = malloc(sizeof *item);
    if (!item) {
      zx_error("out of memory");
    }
    *item = (LoaderAllocation){data, loader->owned};
    loader->owned = item;
  }
}

static void dispose_loader(void *data) {
  Loader *loader = data;
  while (loader->owned) {
    LoaderAllocation *item = loader->owned;
    loader->owned = item->next;
    free(item->data);
    free(item);
  }
  free(loader);
}

static const ZxClass loader_class = {"chunk compiler", dispose_loader, NULL};

/* Suspended callers can still hold pointers into the old arrays. Keep
 * their storage alive, sharing the same module globals and code buffers. */
static void *reserve(Loader *loader, void *old, size_t *capacity, uint32_t used,
                     uint32_t add, size_t width) {
  if (add > UINT32_MAX - used || used + add > SIZE_MAX / width) {
    zx_error("chunk too large");
  }
  size_t needed = used + add;
  if (needed <= *capacity) {
    return old;
  }
  *capacity = needed <= SIZE_MAX / width / 2 ? needed * 2 : needed;
  void *array = calloc(*capacity, width);
  if (!array) {
    zx_error("out of memory");
  }
  if (used) {
    memcpy(array, old, used * width);
  }
  retain(loader, old);
  return array;
}

static ZxValue attach_chunk(ZxRuntime *r, ZxProgram *q, ZxValue env, ZxValue library,
                            int function) {
  ZxValue native = zx_native(r, zx_utf8(r, "lua.load"));
  Loader *loader = zx_userdata_data(native.heap->items[0], &loader_class);
  ZxProgram *p = &r->program;
  uint32_t first = p->function_count, base = p->module_count;
  p->strings = reserve(loader, p->strings, &loader->strings, p->string_count,
                       q->string_count, sizeof *p->strings);
  p->modules = reserve(loader, p->modules, &loader->modules, base, q->module_count,
                       sizeof *p->modules);
  p->functions = reserve(loader, p->functions, &loader->functions, first,
                         q->function_count, sizeof *p->functions);
  uint32_t *map = calloc(q->string_count, sizeof *map);
  if (!map) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < q->string_count; i++) {
    ZxHeap *s = q->strings[i].heap;
    map[i] = p->string_count;
    p->strings[p->string_count++] = zx_string(r, s->text, s->length);
  }
  for (uint32_t i = 0; i < q->module_count; i++) {
    ZxModule *m = &p->modules[p->module_count++];
    *m = q->modules[i];
    q->modules[i] = (ZxModule){0};
    m->source = m->id = map[m->id];
    m->init += first;
    for (uint32_t j = 0; j < m->export_count; j++) {
      m->exports[j].name = map[m->exports[j].name];
    }
  }
  memcpy(p->modules[base].globals, library.heap->items,
         LUA_LIB_COUNT * sizeof(ZxValue));
  p->modules[base + 1].globals[1] = env;
  for (uint32_t i = 0; i < q->function_count; i++) {
    ZxFunction *fn = &p->functions[p->function_count++];
    *fn = q->functions[i];
    fn->name = map[fn->name];
    fn->module += base;
    retain(loader, fn->debug_info);
    retain(loader, fn->debug_scope);
    zx_link_debug_strings(fn, map, q->string_count, 1);
    for (uint32_t j = 0; j < fn->length; j++) {
      ZxInstruction op = fn->code[j];
      zx_link_strings(op, map, q->string_count, 1);
      uint32_t *callee = zx_function_operand(op.op, op.args, op.count);
      if (callee) {
        *callee += first;
      }
      if (op.op == ZX_OP_GLOBAL_GET || op.op == ZX_OP_GLOBAL_SET) {
        op.args[op.op == ZX_OP_GLOBAL_GET] += base;
      }
    }
  }
  free(map);
  q->function_count = 0;
  r->interpreted = 1;
  /* A validated function envelope contains only uninitialized local
   * declarations and one function. Never execute code during load. */
  uint32_t index = p->modules[base + 1].init + function;
  if (index >= p->function_count || !p->functions[index].captures) {
    zx_error("invalid chunk closure");
  }
  uint32_t count = p->functions[index].captures;
  ZxValue *cells = calloc(count, sizeof *cells);
  if (!cells) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < count; i++) {
    cells[i] = zx_cell(r, i + 1 == count ? env : zx_void());
  }
  ZxValue closure = zx_closure(r, index, cells, count);
  free(cells);
  return closure;
}
