#ifndef ZIRAN_COMPILER_AOT_CACHE_H
#define ZIRAN_COMPILER_AOT_CACHE_H

/* Linux ZX01 sidecars share the private native cache and its per-key locks.
 * Never put host instructions, profile data or cache paths in the image. */
static int aot_checksum(const char *path, char digest[65]) {
  FILE *file = host_fopen(path, "rb");
  if (!file) {
    return 0;
  }
  ZxSha256 hash = zx_sha256_begin();
  char buffer[65536];
  size_t n;
  while ((n = fread(buffer, 1, sizeof buffer, file))) {
    zx_sha256_update(&hash, buffer, n);
  }
  int failed = ferror(file);
  if (fclose(file) || failed) {
    return 0;
  }
  zx_sha256_finish(hash, digest);
  return 1;
}

static void aot_key_file(Driver *d, ZxValue key, const char *path, const char *name) {
  char digest[65];
  if (!aot_checksum(path, digest)) {
    zx_error("cannot hash AOT input %s", path);
  }
  key_text(d, key, name);
  key_text(d, key, digest);
}

static const char *aot_cache_path(Driver *d, Driver *cc, const char *scratch,
                                  const char *digest, const char **bodies) {
  const char *setting = driver_environment(d, "ZIRAN_ZX01_AOT_CACHE");
  if (setting && !strcmp(setting, "0")) {
    return NULL;
  }
  /* User toolchain wrappers and include overrides may have hidden inputs. */
  if (strcmp(cc->args[0], "clang") || getenv("CPATH") || getenv("C_INCLUDE_PATH") ||
      getenv("GCC_EXEC_PREFIX") || getenv("COMPILER_PATH") || getenv("LIBRARY_PATH")) {
    return NULL;
  }
  char *compiler = host_find_program(cc->args[0]);
  if (!compiler) {
    return NULL;
  }
  ZxValue key = zx_array(d->runtime, NULL, 0);
  if (d->gpu) {
    /* GPU AOT always selects every body. The image and running compiler
     * (including embedded shaders) identify the object before generating it. */
    key_text(d, key, "zx-gpu-aot-1");
    key_text(d, key, digest);
    char compiler_id[65];
    if (!aot_checksum("/proc/self/exe", compiler_id)) {
      zx_error("cannot hash running compiler");
    }
    key_text(d, key, "ziran-compile");
    key_text(d, key, compiler_id);
    if (bodies) {
      /* One previous generation per compiler and program shape. Only the
       * per-function checks in x86_gpu.c can authorize reusing code. */
      char shape[100], hash[65], filename[80];
      snprintf(shape, sizeof shape, "%s:%u:%u", compiler_id,
               d->runtime->program.module_count, d->runtime->program.function_count);
      zx_sha256_hex(shape, strlen(shape), hash);
      snprintf(filename, sizeof filename, "aot-%s.code", hash);
      *bodies = driver_path(d, cache_directory(d), filename);
    }
  } else {
    key_text(d, key, "zx-llvm-aot-2");
  }
  aot_key_file(d, key, compiler, compiler);
  free(compiler);
  Driver probe = {0};
  driver_argument(&probe, cc->args[0]);
  driver_argument(&probe, "-dumpmachine");
  key_text(d, key, driver_capture(&probe));
  /* Include the target's enabled ISA macros and toolchain version. The AOT
   * command never uses -march=native. Runtime-dispatched kernels stay portable. */
  driver_argument(&probe, cc->args[0]);
  driver_argument(&probe, "-dM");
  driver_argument(&probe, "-E");
  driver_argument(&probe, "-x");
  driver_argument(&probe, "c");
  driver_argument(&probe, "/dev/null");
  key_text(d, key, driver_capture(&probe));
  /* Only compiled.c includes SDK headers. Use its actual preprocessor inputs
   * (including system headers), not the provider search tree. The other
   * translation unit is generated IR or a GPU object. */
  const char *adapter = driver_path(d, d->root, "src/zx/compiled.c");
  const char *expanded = driver_path(d, scratch, "compiled.i");
  size_t i = 0;
  for (; i < cc->count && strcmp(cc->args[i], adapter); ++i) {
    driver_argument(&probe, cc->args[i]);
  }
  if (i == cc->count) {
    zx_error("missing AOT runtime adapter");
  }
  driver_argument(&probe, "-E");
  driver_argument(&probe, "-dD");
  driver_argument(&probe, "-Wno-unused-command-line-argument");
  driver_argument(&probe, adapter);
  driver_argument(&probe, "-o");
  driver_argument(&probe, expanded);
  driver_run(&probe);
  aot_key_file(d, key, expanded, "compiled.i");
  host_unlink(expanded);
  source_free(&probe.arena);
  free(probe.args);
  /* The IR contains both image and training digests. The runtime adapter
   * is also an input even when its ABI headers have not changed. */
  aot_key_file(d, key, adapter, "compiled.c");
  aot_key_file(d, key, driver_path(d, d->root, "src/zx/instructions.def"),
               "instructions.def");
  size_t prefix = strlen(scratch);
  for (size_t i = 0; i < cc->count; ++i) {
    const char *arg = cc->args[i];
    if (!strncmp(arg, scratch, prefix) && arg[prefix] == '/') {
      if (d->gpu && !strcmp(arg + prefix + 1, "program.o")) {
        key_text(d, key, "program.o");
      } else {
        aot_key_file(d, key, arg, arg + prefix + 1);
      }
    } else {
      key_text(d, key, arg);
    }
  }
  char name[80];
  snprintf(name, sizeof name, "aot-%s.so", key_digest(d, key));
  return driver_path(d, cache_directory(d), name);
}

static int aot_valid(const char *path, const char *receipt) {
  HostFileInfo st;
  if (host_stat(path, 0, &st) || st.kind != HOST_FILE || !st.size ||
      host_stat(receipt, 0, &st) || st.kind != HOST_FILE || st.size != 64) {
    return 0;
  }
  FILE *file = host_fopen(receipt, "rb");
  if (!file) {
    return 0;
  }
  char expected[64], actual[65];
  size_t n = fread(expected, 1, sizeof expected, file);
  return !fclose(file) && n == sizeof expected && aot_checksum(path, actual) &&
         !memcmp(expected, actual, sizeof expected);
}

static char *aot_stage(Driver *d, const char *path) {
  size_t size = strlen(path) + sizeof ".XXXXXX";
  char *temporary = source_alloc(&d->arena, size);
  snprintf(temporary, size, "%s.XXXXXX", path);
  FILE *file = host_temp_file(temporary);
  if (!file || fclose(file)) {
    zx_error("cannot stage AOT library %s", path);
  }
  return temporary;
}

static int aot_compile(Driver *d, Driver *cc, const char *scratch, const char *output,
                       CompilerImage image, const char *input, const char *digest) {
  const char *bodies = NULL;
  const char *path = aot_cache_path(d, cc, scratch, digest, &bodies);
  char *receipt = NULL;
  HostLock *lock = NULL;
  if (path) {
    size_t size = strlen(path) + sizeof ".sha256";
    receipt = source_alloc(&d->arena, size);
    snprintf(receipt, size, "%s.sha256", path);
    lock = lock_provider(d, path);
  }
  int hit = path && aot_valid(path, receipt);
#ifdef ZIRAN_GPU
  if (d->gpu && !hit) {
    x86_native(d->gpu, &d->runtime->program, image, NULL, input, bodies);
  }
#else
  (void)image;
  (void)input;
#endif
  if (!path) {
    driver_argument(cc, "-o");
    driver_argument(cc, output);
    return driver_run_status(cc);
  }
  char *temporary = NULL;
  int status = 0;
  if (!hit) {
    temporary = aot_stage(d, path);
    size_t count = cc->count;
    driver_argument(cc, "-o");
    driver_argument(cc, temporary);
    status = driver_run_status(cc);
    cc->count = count;
  }
  /* Inputs may change while compiling or waiting for a concurrent builder.
   * Verify both newly built libraries and cache hits before publication. */
  const char *now = aot_cache_path(d, cc, scratch, digest, NULL);
  cc->count = 0;
  if (!status && (!now || strcmp(now, path))) {
    if (temporary) {
      host_unlink(temporary);
    }
    host_unlock(lock);
    zx_error("AOT inputs changed while preparing program.so, run the build again");
  }
  if (temporary) {
    char digest[65];
    if (status || !aot_checksum(temporary, digest) || host_rename(temporary, path)) {
      host_unlink(temporary);
      host_unlock(lock);
      return status ? status : 1;
    }
    char *next = aot_stage(d, receipt);
    FILE *file = host_fopen(next, "wb");
    int failed = !file || fwrite(digest, 1, 64, file) != 64;
    if ((file && fclose(file)) || failed || host_rename(next, receipt)) {
      host_unlink(next);
      host_unlock(lock);
      return 1;
    }
  }
  if (hit && d->gpu) {
    fprintf(stderr, "gpu: reused AOT machine code for %u functions\n",
            d->runtime->program.function_count);
  }
  char *copy = aot_stage(d, output);
  int failed = host_copy(path, copy, 1) || host_rename(copy, output);
  if (failed) {
    host_unlink(copy);
  }
  host_unlock(lock);
  return failed;
}
#endif
