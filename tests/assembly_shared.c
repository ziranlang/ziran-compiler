#define _GNU_SOURCE
#include "zx/native_abi.h"
#include "zx/execution_profile.h"
#include "zx/sha256.h"
#include "zx/typed.h"
#include "assembly_mixed.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The production AOT binder imports these TLS slots from the host. */
_Thread_local ZxExecutionProfile *zx_execution_profile;
_Thread_local ZxHeapProfile *zx_heap_profile;

typedef int (*Bind)(ZxRuntime *, const char *, const uint32_t *, size_t);

typedef struct {
  ZxRuntime runtime;
  unsigned char *image;
  unsigned id;
  char digest[65];
  const char *path;
  void *handle;
  Bind bind;
} App;

static App apps[2];

static int open_app(App *app, char **args) {
  FILE *file = fopen(args[0], "rb");
  if (!file || fseek(file, 0, SEEK_END)) {
    return 1;
  }
  long size = ftell(file);
  rewind(file);
  if (size <= 0 || !(app->image = malloc(size)) ||
      fread(app->image, 1, size, file) != (size_t)size) {
    return 2;
  }
  fclose(file);
  zx_sha256_hex((const char *)app->image, size, app->digest);
  zx_load(&app->runtime, app->image, size);
  app->id = atoi(args[2]);
  app->path = args[1];
  app->handle = dlopen(app->path, RTLD_NOW | RTLD_LOCAL);
  if (!app->handle || !(app->bind = dlsym(app->handle, "zx_bind_aot_v2"))) {
    fprintf(stderr, "%s\n", dlerror());
    return 3;
  }
  return 0;
}

static int bind_app(App *app, App *other) {
  ZxRuntime *r = &app->runtime;
  uint32_t incompatible[sizeof zx_native_layout / sizeof *zx_native_layout];
  memcpy(incompatible, zx_native_layout, sizeof incompatible);
  incompatible[0]++;
  if (app->bind(r, app->digest, incompatible, sizeof incompatible) ||
      app->bind(r, other->digest, zx_native_layout, sizeof zx_native_layout) ||
      app->bind(r, app->digest, zx_native_layout, sizeof zx_native_layout - 4) ||
      !app->bind(r, app->digest, zx_native_layout, sizeof zx_native_layout)) {
    return 4;
  }
  zx_initialize(r);
  Dl_info library, body;
  if (!dladdr(app->bind, &library) ||
      !dladdr(r->program.functions[app->id].native, &body) ||
      library.dli_fbase != body.dli_fbase) {
    return 5;
  }
  return 0;
}

static int call(App *app, int i, int count, double scale) {
  double x = i * 0.125 - 11;
  ZxValue args[] = {zx_number(x), zx_number(i)};
  ZxValue v = zx_call_direct(&app->runtime, app->id, args, 2);
  double want = x + (count + (i & 1 ? -i : i)) * scale;
  if (v.type != ZX_NUMBER || v.number != want) {
    fprintf(stderr, "call %d got %g expected %g\n", i, v.number, want);
    return 6;
  }
  return 0;
}

/* Keep live values in nonvolatile registers across each external call. */
#if defined(__arm__)
#define CORE "r4"
#elif defined(__aarch64__)
#define CORE "x19"
#else
#define CORE "rbx"
#endif
#if defined(__ARM_PCS_VFP) || defined(__aarch64__)
#define GUARD() __asm__ volatile("" : "+r"(core), "+w"(low), "+w"(high) : : "memory")
#else
#define GUARD() __asm__ volatile("" : "+r"(core) : : "memory")
#endif

static __attribute__((noinline)) double external(const struct Mixed *api, ZxMemory *mem,
                                                 int single, PARAMS) {
  register uintptr_t core __asm__(CORE) = 0x752193ab;
#if defined(__ARM_PCS_VFP) || defined(__aarch64__)
  register double low __asm__("d8") = -123.75, high __asm__("d9") = 456.25;
#endif
  GUARD();
  double result =
      single ? api->single(32, mem, NULL, ARGS) : api->wide(32, mem, NULL, ARGS);
  GUARD();
  if (core != 0x752193ab) {
    abort();
  }
#if defined(__ARM_PCS_VFP) || defined(__aarch64__)
  if (low != -123.75 || high != 456.25) {
    abort();
  }
#endif
  return result;
}

/* The C function-pointer adapter boxes 64-bit arguments as low/high words. */
static long long unpack(ZxRuntime *rt, ZxValue value) {
  ZxValue lo = zx_get(rt, value, zx_byte_string(rt, "lo", 2));
  ZxValue hi = zx_get(rt, value, zx_byte_string(rt, "hi", 2));
  if (lo.type != ZX_NUMBER || hi.type != ZX_NUMBER) {
    abort();
  }
  return ((uint64_t)zx_to_uint32(hi.number) << 32) | zx_to_uint32(lo.number);
}

static const struct Mixed *active;
static int narrow;
static unsigned callbacks;

static ZxValue reenter(ZxRuntime *rt, ZxValue self, const ZxValue *v, size_t count) {
#if defined(__arm__) || defined(__aarch64__)
  uintptr_t sp;
  __asm__ volatile("mov %0, sp" : "=r"(sp));
  if (sp % (2 * sizeof(void *))) {
    abort();
  }
#endif
  if (count != 20) {
    abort();
  }
  for (unsigned i = 0; i < count; ++i) {
    if (i != 4 && i != 18 && v[i].type != ZX_NUMBER) {
      abort();
    }
  }
  ++callbacks;
  return zx_number(external(
      active, &rt->memory, narrow, v[0].number, v[1].number, zx_to_uint32(v[2].number),
      v[3].number, unpack(rt, v[4]), v[5].number, v[6].number,
      zx_to_uint32(v[7].number), v[8].number, v[9].number, v[10].number, v[11].number,
      v[12].number, v[13].number, v[14].number, zx_to_uint32(v[15].number),
      v[16].number, v[17].number, unpack(rt, v[18]), v[19].number));
}

static int mixed_calls(App *app, double scale) {
  const struct Mixed *api = dlsym(app->handle, "mixed");
  ZxRuntime *rt = &app->runtime;
  if (!api) {
    return 9;
  }
  const unsigned ids[] = {api->wide_id, api->single_id, api->indirect, api->narrow};
  for (unsigned i = 0; i < 4; ++i) {
    ZxFunction *fn = &rt->program.functions[ids[i]];
    if (!fn->native || fn->native == zx_interpret) {
      return 14;
    }
  }
  active = api;
  callbacks = 0;
  zx_memory_stack_start(&rt->memory);
  unsigned stack = rt->memory.stack;
  for (int t = 0; t < 64; ++t) {
    float a = t * 0.25f, c = -3.5f, e = 4.25f, g = -5.75f, i = 6.125f, k = 7.5f,
          q = t - 8.625f;
    double b = -9.75, d = 10.125, f = 11.25, h = -12.5, j = 13.75, l = 14.125,
           p = 15.625, s = t * 0.0625 + 0x1p-30;
    unsigned n = 0xfedcba98u - t, m = 0xfedcb000u + t, o = t * 17;
    long long w = (1LL << 40) + t, r = -(1LL << (t % 2 ? 39 : 40)) + t * 3;
    double want = a - b + n + c + (double)w - d + e - m + f - g + h - i + j - k + l -
                  o + p - q + (double)r - s + scale;
    ZxValue args[] = {{0},          zx_number(a),         zx_number(b),
                      zx_number(n), zx_number(c),         {ZX_WORD, .word = w},
                      zx_number(d), zx_number(e),         zx_number(m),
                      zx_number(f), zx_number(g),         zx_number(h),
                      zx_number(i), zx_number(j),         zx_number(k),
                      zx_number(l), zx_number(o),         zx_number(p),
                      zx_number(q), {ZX_WORD, .word = r}, zx_number(s)};
    ZxRoots roots = {rt->roots, args, 21};
    rt->roots = &roots;
    for (int single = 0; single < 2; ++single) {
      double expected = single ? (float)want : want;
      double actual = external(api, &rt->memory, single, ARGS);
      args[0] = zx_direct_closure(rt, single ? api->single_id : api->wide_id);
      ZxValue result =
          zx_call_direct(rt, single ? api->narrow : api->indirect, args, 21);
      if (actual != expected || result.type != ZX_NUMBER || result.number != expected) {
        fprintf(stderr,
                "case %d single %d external %a indirect %a type %d expected %a\n", t,
                single, actual, result.number, result.type, expected);
        return 10;
      }
      narrow = single;
      args[0] = zx_native_closure(rt, reenter, NULL, 0);
      result = zx_call_direct(rt, single ? api->narrow : api->indirect, args, 21);
      if (result.type != ZX_NUMBER || result.number != expected) {
        fprintf(stderr, "host case %d single %d got %a expected %a\n", t, single,
                result.number, expected);
        return 12;
      }
      if (rt->memory.stack != stack || rt->frame || rt->depth || rt->roots != &roots) {
        return 11;
      }
    }
    rt->roots = roots.parent;
  }
  active = NULL;
  return callbacks == 128 ? 0 : 13;
}

static void close_app(App *app) {
  zx_dispose(&app->runtime);
  free(app->image);
  if (dlclose(app->handle) || dlopen(app->path, RTLD_NOLOAD | RTLD_NOW)) {
    abort();
  }
  memset(app, 0, sizeof *app);
}

int main(int argc, char **argv) {
  if (argc != 7) {
    return 7;
  }
  App *a = &apps[0], *b = &apps[1];
  int status;
  if ((status = open_app(a, argv + 1)) || (status = open_app(b, argv + 4)) ||
      (status = bind_app(a, b)) || (status = bind_app(b, a))) {
    return status;
  }
  if (a->bind == b->bind || dlsym(RTLD_DEFAULT, "zx_bind_aot_v2") ||
      dlsym(a->handle, "zx_bodies") || dlsym(b->handle, "zx_bodies")) {
    return 8;
  }
  if ((status = mixed_calls(a, 1.25)) || (status = mixed_calls(b, 3.75))) {
    return status;
  }
  for (int i = 0; i < 32; ++i) {
    if ((status = call(a, i, i + 1, 1.25)) || (status = call(b, i + 3, i + 1, 3.75))) {
      return status;
    }
  }
  close_app(a);
  if ((status = call(b, 8, 33, 3.75)) || (status = open_app(a, argv + 1)) ||
      (status = bind_app(a, b)) || (status = call(a, 9, 1, 1.25))) {
    return status;
  }
  close_app(b);
  close_app(a);
  return 0;
}
