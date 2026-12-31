#define _GNU_SOURCE
#include "zx/native_abi.h"
#include "zx/execution_profile.h"
#include "zx/sha256.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The production AOT binder imports this TLS slot from the host. */
_Thread_local ZxExecutionProfile *zx_execution_profile;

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
