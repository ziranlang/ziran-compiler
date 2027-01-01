#ifndef ZIRAN_COMPILER_AOT_LIBRARY_H
#define ZIRAN_COMPILER_AOT_LIBRARY_H

/* A library of machine code stays in its place while a note in the parts of the program
 * says that nothing it was made from has changed.
 * Never put host instructions, profile data or local paths in the image. */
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

/* Stands for everything the library is made from, or NULL when that isn't known. The
 * machine code of a GPU build can also come from the previous one that SHAPE names. */
static const char *aot_key(Driver *d, Driver *cc, const char *scratch,
                           const char *digest, char shape[65]) {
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
    /* Only the per-function checks in x86_gpu.c can authorize reusing code. */
    char text[100];
    snprintf(text, sizeof text, "%s:%u:%u", compiler_id,
             d->runtime->program.module_count, d->runtime->program.function_count);
    zx_sha256_hex(text, strlen(text), shape);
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
  return key_digest(d, key);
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
  const char *parts = driver_program_parts(d, output, "linux");
  char shape[65] = "";
  HostLock *lock = parts ? driver_parts_lock(parts) : NULL;
  const char *key = parts ? aot_key(d, cc, scratch, digest, shape) : NULL;
  const char *note = parts ? driver_path(d, parts, "library.from") : NULL;
  int hit = key && driver_part_current(d, output, note, key);
#ifdef ZIRAN_GPU
  if (d->gpu && !hit) {
    const char *bodies = key ? driver_path(d, parts, "library.code") : NULL;
    const char *from = key ? driver_part_note(d, bodies) : NULL;
    if (key && !driver_part_current(d, bodies, from, shape)) {
      host_unlink(bodies);
    }
    x86_native(d->gpu, &d->runtime->program, image, NULL, input, bodies);
    if (key && host_exists(bodies)) {
      driver_part_record(d, bodies, from, shape);
    }
  }
#else
  (void)image;
  (void)input;
#endif
  char *staged = NULL;
  int status = 0;
  if (!hit) {
    staged = aot_stage(d, output);
    size_t count = cc->count;
    driver_argument(cc, "-o");
    driver_argument(cc, staged);
    status = driver_run_status(cc);
    cc->count = count;
  }
  /* Inputs may change while compiling or waiting for another build. */
  const char *now = key && !status ? aot_key(d, cc, scratch, digest, shape) : NULL;
  cc->count = 0;
  if (now && strcmp(now, key)) {
    if (staged) {
      host_unlink(staged);
    }
    zx_error("AOT inputs changed while preparing %s, run the build again", output);
  }
  if (status) {
    host_unlink(staged);
  } else if (staged && key) {
    driver_part_replace(d, staged, output, note, key);
  } else if (staged && host_rename(staged, output)) {
    host_unlink(staged);
    zx_error("cannot replace %s: %s", output, strerror(errno));
  }
  if (hit && d->gpu) {
    fprintf(stderr, "gpu: reused AOT machine code for %u functions\n",
            d->runtime->program.function_count);
  }
  host_unlock(lock);
  return status;
}
#endif
