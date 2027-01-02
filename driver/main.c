#define _GNU_SOURCE
#include "../core/language.h"
#include "c_program.h"
#include "json.h"
#include "memory.h"
#include "parts.h"
#include "../core/profile.h"
#include "../gpu/build.h"
#include "../../platform/image.h"
#include "../codegen/native/native_emit.h"
#include "../../zx/opcodes.h"
#include "providers.h"
#ifndef ZX_PORTABLE
#include "checkout.h"
#include "../../zx/sha256.h"
#include "../../zx/host_bindings.h"
#endif
#include "../core/path.h"
#include "../core/source.h"
#include "packages/old_cache.h"
#include "packages/packages.h"
#include "../../platform/files.h"
#include "../../platform/streams.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static SourceOverlay *read_overlays(Arena *arena) {
  CompilerImage bytes = zx_read_stream(stdin, "source overlay");
  ZxRuntime parser = {0};
  ZxValue buffers = compiler_json_read(
      &parser, zx_utf8_bytes(&parser, (const char *)bytes.data, bytes.length),
      "compiler driver/main.c");
  free(bytes.data);
  if (buffers.type != ZX_OBJECT) {
    zx_error("--overlay-stdin expects a JSON object mapping absolute paths to text");
  }
  SourceOverlay *head = NULL;
  for (size_t i = 0; i < buffers.heap->length; i++) {
    char *path = package_string(&parser, arena, buffers.heap->keys[i], "source path");
    char *resolved = host_absolute(path) ? host_realpath(path) : NULL;
    if (!resolved) {
      zx_error("expected an existing absolute source path: %s", path);
    }
    SourceOverlay *item = source_alloc(arena, sizeof *item);
    item->path = source_text(arena, resolved, strlen(resolved));
    free(resolved);
    item->text =
        package_string(&parser, arena, buffers.heap->items[i], "source buffer");
    item->length = strlen(item->text);
    item->next = head;
    head = item;
  }
  zx_dispose(&parser);
  return head;
}

static CompilerImage read_image(Driver *d, const char *input) {
  if (!strcmp(input, "-")) {
    return zx_read_stream(stdin, "ZX");
  }
  CompilerImage bytes = {0};
  bytes.data = (unsigned char *)driver_read(d, input, &bytes.length);
  return bytes;
}

#if defined(__linux__) && !defined(ZX_PORTABLE) && !defined(__ANDROID__)
/* Retain only function membership. The executable still reads each selected
 * body from the current image and resolves providers against the live SDK. */
static void record_providers(const ZxProgram *program, const char digest[65]) {
  size_t size = (size_t)program->function_count / 8 + 1;
  unsigned char *index = calloc(size, 1);
  if (!index) {
    return;
  }
  for (uint32_t i = 0; i < program->function_count; i++) {
    const ZxFunction *fn = program->functions + i;
    for (uint32_t j = 0; j < fn->length; j++) {
      unsigned op = fn->code[j].op;
      if (op == ZX_OP_NATIVE || op == ZX_OP_SERVICE || op == ZX_OP_VALUE_SERVICE ||
          (op == ZX_OP_BUILTIN && driver_builtin_provider(fn->code[j].args[1]))) {
        index[i / 8] |= 1u << (i % 8);
        break;
      }
    }
  }
  zx_kept_write("scan", digest, index, size);
  free(index);
}
#endif

#if defined(__linux__) && !defined(ZX_PORTABLE) && !defined(__ANDROID__)
enum { REFERENCE_WORDS = 1 << 16 };

/* Words of a list under construction. A list that has no room left keeps no words. */
typedef struct {
  uint32_t *words;
  size_t length;
} References;

static void add_word(References *list, uint32_t word) {
  if (list->words && list->length < REFERENCE_WORDS) {
    list->words[list->length++] = word;
  } else {
    free(list->words);
    list->words = NULL;
  }
}

static void add_name(References *list, const ZxHeap *name) {
  add_word(list, name ? name->length : 0);
  for (uint32_t i = 0; name && i < name->length; i++) {
    /* The names are kept for making UTF-8 text again. */
    add_word(list, name->text[i]);
    if (!name->text[i] || name->text[i] >= 128) {
      free(list->words);
      list->words = NULL;
    }
  }
}

/* What provider discovery reads of a program: whether it has a view, and its distinct
 * references to services, native modules and builtin providers. Discovery also reads
 * the module that calls a native function. It looks at more than that in a program with
 * another image inside or with a reference to the HTML document, which keep no list. */
static void record_references(const ZxProgram *program, const char digest[65]) {
  for (uint32_t i = 0; i < program->resource_count; i++) {
    if (!strcmp(program->resources[i].mime, "application/vnd.ziran.zx")) {
      return;
    }
  }
  References list = {malloc(REFERENCE_WORDS * sizeof(uint32_t)), 0};
  add_word(&list, program->view >= 0);
  for (uint32_t i = 0; list.words && i < program->function_count; i++) {
    const ZxFunction *fn = program->functions + i;
    for (uint32_t j = 0; list.words && j < fn->length; j++) {
      const ZxInstruction *code = fn->code + j;
      int builtin = code->op == ZX_OP_BUILTIN;
      int native = code->op == ZX_OP_NATIVE;
      if (builtin ? !driver_builtin_provider(code->args[1])
                  : !native && code->op != ZX_OP_SERVICE &&
                        code->op != ZX_OP_VALUE_SERVICE) {
        continue;
      }
      const ZxHeap *name = builtin ? NULL : program->strings[code->args[1]].heap;
      if (native && zx_html_binding(name)) {
        free(list.words);
        return;
      }
      size_t start = list.length;
      add_word(&list, 0);
      add_word(&list, code->op);
      add_word(&list, builtin ? code->args[1] : 0);
      add_name(&list, name);
      add_name(&list,
               native ? program->strings[program->modules[fn->module].id].heap : NULL);
      if (!list.words) {
        return;
      }
      size_t length = list.length - start;
      list.words[start] = (uint32_t)length;
      for (size_t at = 1; at < start; at += list.words[at]) {
        if (!memcmp(list.words + at, list.words + start, length * sizeof *list.words)) {
          list.length = start;
          break;
        }
      }
    }
  }
  if (list.words) {
    zx_kept_write("references", digest, list.words, list.length * sizeof *list.words);
    free(list.words);
  }
}

static void *zeroed(size_t count, size_t size) {
  void *result = calloc(count, size);
  if (!result) {
    zx_error("out of memory");
  }
  return result;
}

static const uint32_t *read_name(ZxRuntime *runtime, const uint32_t *words,
                                 ZxValue *name) {
  uint32_t length = *words++;
  char *text = zeroed((size_t)length + 1, 1);
  for (uint32_t i = 0; i < length; i++) {
    text[i] = (char)words[i];
  }
  *name = zx_utf8(runtime, text);
  free(text);
  return words + length;
}

/* Makes a program that has only the references of the image: a function and a module
 * for each. zx_kept_read has checked that this executable wrote the list. */
static int load_references(ZxRuntime *runtime, const char digest[65]) {
  size_t size;
  uint32_t *words = (uint32_t *)(void *)zx_kept_read(
      "references", digest, REFERENCE_WORDS * sizeof(uint32_t), &size);
  if (!words) {
    return 0;
  }
  size_t length = size / sizeof *words;
  uint32_t count = 0;
  for (size_t at = 1; at < length; at += words[at]) {
    count++;
  }
  ZxProgram *program = &runtime->program;
  program->view = words[0] ? 0 : -1;
  program->entry = -1;
  program->functions = zeroed((size_t)count + 1, sizeof *program->functions);
  program->modules = zeroed((size_t)count + 1, sizeof *program->modules);
  program->strings = zeroed(2 * (size_t)count + 1, sizeof *program->strings);
  program->function_count = program->module_count = count;
  program->string_count = 2 * count;
  const uint32_t *next = words + 1;
  for (uint32_t i = 0; i < count; i++) {
    ZxInstruction *code = zeroed(1, sizeof *code);
    code->op = next[1];
    code->args = zeroed(2, sizeof *code->args);
    code->args[1] = next[1] == ZX_OP_BUILTIN ? next[2] : 2 * i;
    next = read_name(runtime, next + 3, &program->strings[2 * i]);
    next = read_name(runtime, next, &program->strings[2 * i + 1]);
    program->modules[i].id = 2 * i + 1;
    program->functions[i].module = i;
    program->functions[i].length = 1;
    program->functions[i].code = code;
  }
  free(words);
  return 1;
}

#endif

/* Only a full decode by this executable can authorize selective discovery.
   The runner keeps its own validation records and still checks called bodies.
   Hash the same immutable bytes we pass on, never a path or timestamp. */
static void load_for_run(ZxRuntime *runtime, CompilerImage image,
                         char image_digest[65]) {
  (void)image_digest;
#if defined(__linux__) && !defined(ZX_PORTABLE) && !defined(__ANDROID__)
  if (image.length >= ZX_KEPT_IMAGE) {
    /* driver_snapshot has hashed the bytes that it copied and sealed. */
    if (!image_digest[0]) {
      zx_sha256_hex((const char *)image.data, image.length, image_digest);
    }
    if (load_references(runtime, image_digest)) {
      return;
    }
    size_t size;
    unsigned char *index =
        zx_kept_read("scan", image_digest, image.length / 8 + 1, &size);
    if (index) {
      zx_load_indexed_providers(runtime, image.data, image.length);
      uint32_t count = runtime->program.function_count;
      for (uint32_t i = 0; i < count; i++) {
        if (size != count / 8 + 1 || (index[i / 8] & (1u << (i % 8)))) {
          zx_ready_function(runtime, i);
        }
      }
      free(index);
      record_references(&runtime->program, image_digest);
      return;
    }
    zx_load_static(runtime, image.data, image.length);
    record_providers(&runtime->program, image_digest);
    record_references(&runtime->program, image_digest);
    return;
  }
#endif
  zx_load(runtime, image.data, image.length);
}

static const char *const *assembly_target(const char *arch) {
  static const char *const arm[] = {"--target=armv7-linux-gnueabihf", NULL};
  /* Clang defaults to ARM state even for a thumbv7 Linux triple. */
  static const char *const thumb[] = {"--target=armv7-linux-gnueabihf", "-mthumb",
                                      NULL};
  /* The triple selects base AAPCS. ThinLTO consumes IR, so pass the software
   * arithmetic and register constraints to the final code generator too. */
#define ARM_SOFT_FLAGS                                                                 \
  "--target=armv7-linux-gnueabi", "-mfloat-abi=soft", "--start-no-unused-arguments",   \
      "-Xlinker", "--plugin-opt=-mattr=+soft-float,-fpregs",                           \
      "--end-no-unused-arguments"
  static const char *const armel[] = {ARM_SOFT_FLAGS, NULL};
  static const char *const thumb_soft[] = {ARM_SOFT_FLAGS, "-mthumb", NULL};
#undef ARM_SOFT_FLAGS
  static const char *const aarch64[] = {"--target=aarch64-linux-gnu", NULL};
  static const char *const x86[] = {"--target=x86_64-linux-gnu", NULL};
  if (!strcmp(arch, "armel") || !strcmp(arch, "arm32-soft") ||
      !strcmp(arch, "armv7-soft")) {
    return armel;
  }
  if (!strcmp(arch, "thumb2-soft") || !strcmp(arch, "thumbv7-soft")) {
    return thumb_soft;
  }
  if (!strcmp(arch, "thumb2") || !strcmp(arch, "thumb-2") || !strcmp(arch, "thumbv7")) {
    return thumb;
  }
  if (!strcmp(arch, "arm32") || !strcmp(arch, "arm") || !strcmp(arch, "armv7") ||
      !strcmp(arch, "armv7l") || !strcmp(arch, "armhf")) {
    return arm;
  }
  if (!strcmp(arch, "aarch64") || !strcmp(arch, "arm64")) {
    return aarch64;
  }
  if (!strcmp(arch, "x86_64") || !strcmp(arch, "x86-64") || !strcmp(arch, "amd64")) {
    return x86;
  }
  zx_error("unsupported --arch %s (expected arm32, thumb2, armel, thumb2-soft, aarch64 "
           "or x86_64)",
           arch);
  return NULL;
}

static int image_target(const char *target) {
  return !strcmp(target, "zx") || !strcmp(target, "zx01");
}

static void usage(void) {
  puts("ZX images use ZX01.\n"
       "usage: ziran update | install\n"
       "       ziran link PACKAGE DIRECTORY | unlink PACKAGE\n"
       "       ziran clean [DIRECTORY]\n"
       "       ziran check SOURCE\n"
       "       ziran build|check|encode MAIN.kt [SAME_PACKAGE.kt ...]\n"
       "       ziran build|check|encode MAIN.c [UNIT.c ...] [-DNAME[=VALUE] ...]\n"
       "       ziran build|check|encode MAIN.asm [UNIT.asm ...]\n"
       "       ziran bindings MODULE.c\n"
       "       ziran cc FILE.c|FILE.o ... [-O2] [-c] [-lNAME ...] [-o OUTPUT] [--gpu]\n"
       "       ziran run [DIRECTORY|SOURCE|IMAGE.zx] [--] [ARGUMENT...]\n"
       "       ziran run --target zx|zx01 [DIRECTORY|SOURCE] [--] [ARGUMENT...]\n"
       "       ziran build IMAGE.zx --target asm [--arch "
       "arm32|thumb2|armel|thumb2-soft|aarch64|x86_64] "
       "[-o FILE.s]\n"
       "       ziran build IMAGE.zx --target aot -o FILE.so [--gpu|--no-gpu]\n"
       "       ziran package SOURCE|IMAGE.zx -o DIRECTORY [--gpu|--no-gpu]\n"
       "       ziran build SOURCE|IMAGE.zx [--target zx|zx01|native|web|windows] "
       "[-o "
       "PATH]\n"
       "         [--sdk-from SOURCE] [--overlay-stdin] [--external-packages] [--gpu]\n"
       "       ziran encode SOURCE [--overlay-stdin] [-o IMAGE.zx]\n"
       "       ziran emit-native SOURCE|IMAGE.zx|- [-o FILE.ll]\n"
       "         [--functions-only] [--units -o DIRECTORY]\n"
       "       ziran inspect IMAGE.zx|- [--details] [--graph]\n"
       "       ziran inspect-html DOCUMENT.html|-\n"
       "       ziran --version");
}

static const char *root(Driver *d, const char *executable) {
  const char *configured = driver_environment(d, "ZIRAN_ROOT");
  if (configured) {
    return configured;
  }
  char *path = host_executable_path();
  (void)executable;
  if (!path) {
    zx_error("cannot resolve compiler location");
  }
  char *slash = strrchr(path, '/');
  if (slash) {
    *slash = 0;
  }
  slash = strrchr(path, '/');
  if (!slash || strcmp(slash, "/build")) {
    zx_error("compiler must be in ROOT/build");
  }
  *slash = 0;
  char *result = source_text(&d->arena, path, strlen(path));
  free(path);
  return result;
}

/* Builds every [entries] source of a project folder into the project's flat
   build folder as NAME.zx (or the NAME stem for other targets), running
   this compiler once per entry. */
static void build_entries(Driver *d, const char *folder, const char *target,
                          const char *executable, int gpu) {
  char *project = host_realpath(folder);
  if (!project) {
    zx_error("cannot read input: %s", folder);
  }
  const char *root = source_text(&d->arena, project, strlen(project));
  free(project);
  ZxRuntime manifest_runtime = {0};
  ZxValue entries = package_build_entries(&manifest_runtime, &d->arena, root);
  const char *build = driver_path(d, root, "build");
  const char *extension = image_target(target) ? ".zx"
                          : (!strcmp(target, "windows")
#ifdef _WIN32
                             || !strcmp(target, "native")
#endif
                                 )
                              ? ".exe"
                              : "";
  for (size_t i = 0; i < entries.heap->length; i++) {
    const char *name = package_string(&manifest_runtime, &d->arena,
                                      entries.heap->keys[i], "entry name");
    const char *source = package_string(&manifest_runtime, &d->arena,
                                        entries.heap->items[i], "entry source");
    char *file = source_alloc(&d->arena, strlen(name) + strlen(extension) + 1);
    strcpy(file, name);
    strcat(file, extension);
    driver_argument(d, executable);
    driver_argument(d, "build");
    driver_argument(d, driver_path(d, root, source));
    driver_argument(d, "--target");
    driver_argument(d, target);
    driver_argument(d, "-o");
    driver_argument(d, driver_path(d, build, file));
    if (gpu) {
      driver_argument(d, "--gpu");
    }
    driver_run(d);
  }
  zx_dispose(&manifest_runtime);
}

static void emit(Driver *d, const char *native_input, const char *output,
                 int functions_only, int units, CompilerImage input) {
  if (units) {
    driver_directory(driver_path(d, output, "units.list"));
    compiler_llvm_units(output, &d->runtime->program, input, functions_only, NULL, NULL,
                        0);
    return;
  }
  if (output) {
    driver_directory(output);
  }
  if (output && !native_input) {
    CompilerImage image = input.data ? input : driver_encode_zx01(d);
    driver_publish_image(output, image);
    if (!input.data) {
      free(image.data);
    }
    return;
  }
  FILE *out = zx_open_output(native_input, output);
  if (native_input) {
    compiler_llvm(out, &d->runtime->program, input, functions_only, NULL, NULL, NULL);
  } else {
    CompilerImage image = input.data ? input : driver_encode_zx01(d);
    if (fwrite(image.data, 1, image.length, out) != image.length) {
      zx_error("cannot write ZX output");
    }
    if (!input.data) {
      free(image.data);
    }
  }
  zx_finish_output(out);
}

#ifdef _WIN32
int ziran_main(int argc, char **argv) {
#else
int main(int argc, char **argv) {
#endif
  driver_prepare_memory();
  compiler_profile_count("commands", 1);
#ifndef ZX_PORTABLE
  if (argc == 2 && !strcmp(argv[1], "--checkout-current")) {
    return checkout_current(1) ? 0 : 1;
  }
#ifndef _WIN32
  if (argc >= 3 &&
      ((!strcmp(argv[1], "--checkout-run") && !strcmp(argv[2], "run")) ||
       (!strcmp(argv[1], "--checkout-check") && !strcmp(argv[2], "check")) ||
       (!strcmp(argv[1], "--checkout-build") && !strcmp(argv[2], "build")))) {
    argv[1] = argv[0];
    argv++;
    argc--;
    checkout_run(argv, !strcmp(argv[1], "run"));
  }
#endif
#endif
  if (argc < 2 || !strcmp(argv[1], "--help")) {
    usage();
    return 0;
  }
  if (!strcmp(argv[1], "--version")) {
    Driver sdk = {0};
    size_t length;
    const char *version =
        driver_read(&sdk, driver_path(&sdk, root(&sdk, argv[0]), "VERSION"), &length);
    printf("ziran %.*s\n", (int)strcspn(version, "\r\n"), version);
    source_free(&sdk.arena);
    return 0;
  }
  if (!strcmp(argv[1], "update") || !strcmp(argv[1], "install") ||
      !strcmp(argv[1], "link") || !strcmp(argv[1], "unlink")) {
    return package_command(argc, argv);
  }
  if (!strcmp(argv[1], "cc")) {
    Driver program = {0};
    int status = driver_c_program(argc, argv, root(&program, argv[0]));
    source_free(&program.arena);
    return status;
  }
  if (!strcmp(argv[1], "inspect-html")) {
    if (argc != 3) {
      zx_error("usage: ziran inspect-html DOCUMENT.html|-");
    }
    if (!strcmp(argv[2], "-")) {
      CompilerImage bytes = zx_read_stream(stdin, "HTML");
      driver_inspect_html((const char *)bytes.data, bytes.length);
      free(bytes.data);
    } else {
      Driver d = {0};
      size_t length;
      const char *bytes = driver_read(&d, argv[2], &length);
      driver_inspect_html(bytes, length);
      source_free(&d.arena);
    }
    return 0;
  }
#if defined(__linux__) && !defined(ZX_PORTABLE)
  /* For tools/android-objects.py: --parts TARGET PROJECT ENTRY. */
  if (!strcmp(argv[1], "--parts") && argc == 5) {
    Driver parts = {.project_root = argv[3], .entry = argv[4]};
    parts.root = root(&parts, argv[0]);
    driver_list_parts(&parts, argv[2], stdin);
    source_free(&parts.arena);
    return 0;
  }
#endif
  if (!strcmp(argv[1], "clean")) {
    if (argc > 3) {
      zx_error("usage: ziran clean [DIRECTORY]");
    }
    char *project = host_realpath(argc == 3 ? argv[2] : ".");
    HostFileInfo status;
    if (!project || host_stat(project, 1, &status) || status.kind != HOST_DIRECTORY) {
      zx_error("clean requires an existing project directory");
    }
    Driver cleanup = {0};
    HostLock *guard = package_guard(project, 1);
    driver_remove_build(driver_path(&cleanup, project, "build"));
    old_cache_remove_project(&cleanup.arena, project);
    host_unlock(guard);
    source_free(&cleanup.arena);
    free(project);
    return 0;
  }
  const char *command = argv[1];
  /* A run option is recognized only before the entry. Everything after
     the entry, including a literal --target, belongs to the application. */
  int entry = 2;
  const char *target = "zx";
  if (!strcmp(command, "run") && argc > 2 && !strcmp(argv[2], "--target")) {
    if (argc < 4 || !image_target(argv[3])) {
      zx_error("run --target requires zx or zx01 before a source entry");
    }
    target = argv[3];
    entry = 4;
  }
  int run_here =
      !strcmp(command, "run") && (argc == entry || !strcmp(argv[entry], "--"));
  if (argc <= entry && !run_here) {
    zx_error("missing source or ZX image");
  }
  const char *input = run_here ? "." : argv[entry], *output = NULL;
  const char *sdk_from = NULL;
  int external_packages = 0;
  int functions_only = 0, units = 0, overlay = 0;
  int graph = 0, ops = 0, gpu = 0, cpu = 0;
  ZxImageLayout layout = {0}, *details = NULL;
  ZxRuntime runtime = {0};
  Driver d = {.runtime = &runtime};
  const char **extra_files = NULL;
  size_t extra_count = 0, define_count = 0;
  const char **defines = NULL;
  int program_first = argc;
  for (int i = run_here ? entry : entry + 1; i < argc; i++) {
    if (!strcmp(command, "run")) {
      program_first = i + !strcmp(argv[i], "--");
      break;
    }
    if (!strcmp(argv[i], "-o") && i + 1 < argc) {
      output = argv[++i];
    } else if (ends(input, ".c") &&
               (!strncmp(argv[i], "-D", 2) || !strncmp(argv[i], "-I", 2) ||
                !strcmp(argv[i], "-include")) &&
               (!strcmp(command, "build") || !strcmp(command, "check") ||
                !strcmp(command, "encode") || !strcmp(command, "source"))) {
      const char *option = argv[i];
      const char *value = option + (option[1] == 'i' ? 8 : 2);
      if (!*value && i + 1 < argc) {
        value = argv[++i];
      }
      if (!*value || (option[1] == 'D' && *value == '-')) {
        zx_error("invalid %s argument", option);
      }
      if (!defines) {
        defines = source_alloc(&d.arena, (size_t)argc * 2 * sizeof *defines);
      }
      if (option[1] != 'D') {
        defines[define_count++] = option[1] == 'I' ? "-I" : "-include";
      }
      defines[define_count++] = value;
      defines[define_count] = NULL;
    } else if (argv[i][0] != '-' && language_package_pair(input, argv[i]) &&
               (!strcmp(command, "source") || !strcmp(command, "build") ||
                !strcmp(command, "encode") || !strcmp(command, "check"))) {
      if (!extra_files) {
        extra_files = source_alloc(&d.arena, (size_t)argc * sizeof *extra_files);
      }
      extra_files[extra_count++] = argv[i];
    } else if (!strcmp(argv[i], "--external-packages")) {
      external_packages = 1;
    } else if (!strcmp(argv[i], "--target") && i + 1 < argc) {
      target = argv[++i];
    } else if (!strcmp(argv[i], "--arch") || !strncmp(argv[i], "--arch=", 7)) {
      if (d.assembly_target) {
        zx_error("specify --arch only once");
      }
      const char *arch = argv[i][6] ? argv[i] + 7 : argv[++i];
      if (!arch || !*arch || *arch == '-') {
        zx_error(
            "--arch requires arm32, thumb2, armel, thumb2-soft, aarch64 or x86_64");
      }
      d.assembly_target = assembly_target(arch);
    } else if (!strcmp(argv[i], "--sdk-from") && i + 1 < argc) {
      sdk_from = argv[++i];
    } else if (!strcmp(argv[i], "--overlay-stdin")) {
      overlay = 1;
    } else if (!strcmp(argv[i], "--details") || !strcmp(argv[i], "--graph") ||
               !strcmp(argv[i], "--ops")) {
      if (strcmp(command, "inspect") || (strcmp(input, "-") && !ends(input, ".zx"))) {
        zx_error("%s requires inspect with a ZX image", argv[i]);
      }
      graph |= !strcmp(argv[i], "--graph");
      ops |= !strcmp(argv[i], "--ops");
      details = &layout;
    } else if (!strcmp(argv[i], "--functions-only")) {
      functions_only = 1;
    } else if (!strcmp(argv[i], "--units")) {
      units = 1;
    } else if (!strcmp(argv[i], "--gpu")) {
      gpu = 1;
    } else if (!strcmp(argv[i], "--no-gpu")) {
      cpu = 1;
    } else {
      zx_error("unknown compiler option %s", argv[i]);
    }
  }
  const char *read_part = getenv("ZIRAN_C_PART_READ");
  const char *write_part = getenv("ZIRAN_C_PART_WRITE");
  const char *part = read_part ? read_part : write_part;
  if (part &&
      ((read_part && write_part) || *part != '/' || !ends(part, ".zlib") ||
       strcmp(command, "build") || !image_target(target) || !ends(input, ".c") ||
       extra_count != 1 || !ends(extra_files[0], ".c") || define_count || overlay ||
       gpu || external_packages || sdk_from || host_same_file(input, part) > 0 ||
       host_same_file(extra_files[0], part) > 0 ||
       (output && (!strcmp(output, part) || host_same_file(output, part) > 0)))) {
    zx_error("C part requires one absolute .zlib path and a two-file C build for ZX");
  }
  for (size_t i = 0; output && i < extra_count; i++) {
    if (host_same_file(extra_files[i], output) > 0) {
      zx_error("output would overwrite source %s", extra_files[i]);
    }
  }
  int overlay_target =
      !strcmp(command, "encode") ||
      (!strcmp(command, "build") && (image_target(target) || !strcmp(target, "web")));
  if (overlay && (!overlay_target || !strcmp(input, "-") || ends(input, ".zx"))) {
    zx_error("--overlay-stdin requires a source file and encode or a ZX or web build");
  }
  if (external_packages && (strcmp(command, "build") || !image_target(target) ||
                            !strcmp(input, "-") || ends(input, ".zx"))) {
    zx_error("--external-packages requires a ZX library build from source");
  }
  if (functions_only && strcmp(command, "emit-native")) {
    zx_error("--functions-only requires emit-native");
  }
  if (units && (strcmp(command, "emit-native") || !output || !*output)) {
    zx_error("--units requires emit-native with -o DIRECTORY");
  }
  if (gpu && strcmp(command, "package") &&
      (strcmp(command, "build") ||
       (!image_target(target) && strcmp(target, "native") && strcmp(target, "aot")))) {
    zx_error("--gpu requires a ZX, native or AOT build or package");
  }
  int bindings = !strcmp(command, "bindings");
  if (bindings && (argc != 3 || !ends(input, ".c"))) {
    zx_error("bindings requires a C module and writes declarations to stdout");
  }
  if (!bindings && strcmp(command, "check") && strcmp(command, "run") &&
      strcmp(command, "build") && strcmp(command, "inspect") &&
      strcmp(command, "source") && strcmp(command, "encode") &&
      strcmp(command, "emit-native") && strcmp(command, "services") &&
      strcmp(command, "package")) {
    zx_error("unknown command %s", command);
  }
  if (!strcmp(command, "package") && (!output || !strcmp(input, "-"))) {
    zx_error("package requires a source file or ZX image and -o DIRECTORY");
  }
  if (!strcmp(command, "build") && !image_target(target) && strcmp(target, "native") &&
      strcmp(target, "web") && strcmp(target, "windows") && strcmp(target, "aot") &&
      strcmp(target, "asm")) {
    zx_error("unsupported target %s", target);
  }
  int assembly = !strcmp(command, "build") && !strcmp(target, "asm");
  if (d.assembly_target && !assembly) {
    zx_error("--arch requires build IMAGE.zx --target asm");
  }
  if (assembly && !ends(input, ".zx")) {
    zx_error("assembly output requires a saved .zx image");
  }
  int aot = !strcmp(command, "build") && !strcmp(target, "aot");
  if (aot && (!ends(input, ".zx") || !output || !ends(output, ".so") ||
              host_same_file(input, output) > 0)) {
    zx_error("AOT requires a linked ZX01 image and a distinct .so output");
  }
  int package_aot = aot || !strcmp(command, "package");
  if (cpu && (!package_aot || gpu)) {
    zx_error("--no-gpu requires an AOT build or package without --gpu");
  }
#ifdef ZIRAN_GPU
  if (package_aot && !cpu && !gpu) {
    char *config = host_config_home();
    if (config) {
      gpu = host_exists(driver_path(&d, config, "ziran/gpu-aot"));
      free(config);
    }
  }
#endif
  if (gpu && package_aot && driver_environment(&d, "ZIRAN_ZX01_PROFILE")) {
    zx_error("--gpu does not support ZIRAN_ZX01_PROFILE for AOT builds");
  }
  /* Saved images contain the complete graph, even without an SDK tree. */
  int image_emission =
      !strcmp(command, "emit-native") && (!strcmp(input, "-") || ends(input, ".zx"));
  if (!image_emission) {
    d.root = root(&d, argv[0]);
  }
  HostFileInfo input_status;
  if (strcmp(input, "-") && !host_stat(input, 1, &input_status) &&
      input_status.kind == HOST_DIRECTORY) {
    if (!strcmp(command, "run")) {
      ZxRuntime manifest_runtime = {0};
      input = package_run_entry(&manifest_runtime, &d.arena, input);
      zx_dispose(&manifest_runtime);
    } else if (assembly || strcmp(command, "build")) {
      zx_error("%s is a folder; %s takes a source file or ZX image", input, command);
    } else {
      if (external_packages) {
        zx_error("--external-packages requires a single source entry");
      }
      if (overlay) {
        zx_error("--overlay-stdin requires a single source entry");
      }
      if (output || sdk_from) {
        zx_error("a project folder builds each entry into its build folder; -o and "
                 "--sdk-from take one source");
      }
      build_entries(&d, input, target, argv[0], gpu);
      source_free(&d.arena);
      free(d.args);
      return 0;
    }
  }
  /* Before compiling, so that a missing GPU stops the build at once. */
  if (gpu) {
    d.gpu = gpu_build_open(1);
  }
  int source_input =
      !strcmp(command, "source") || (strcmp(input, "-") && !ends(input, ".zx"));
  int native = assembly || !strcmp(command, "emit-native") ||
               (!strcmp(command, "build") &&
                (!strcmp(target, "native") || !strcmp(target, "windows")));
  if (strcmp(command, "build") && strcmp(command, "services") &&
      !image_target(target)) {
    zx_error("unsupported image target %s", target);
  }
  const char *sdk_input = sdk_from ? sdk_from : input;
  HostLock *package_fd = NULL;
  if (!image_emission && strcmp(sdk_input, "-")) {
    char *path = host_realpath(sdk_input);
    if (!path && sdk_from) {
      zx_error("cannot find --sdk-from path: %s", sdk_input);
    }
    if (path) {
      HostFileInfo status;
      if (host_stat(path, 1, &status)) {
        zx_error("cannot read input: %s", sdk_input);
      }
      d.entry = source_text(&d.arena, path, strlen(path));
      if (status.kind != HOST_DIRECTORY) {
        host_parent(path);
      }
      d.app_root = source_text(&d.arena, path, strlen(path));
      d.project_root = driver_project(&d, path);
      if (d.project_root && (!strcmp(command, "build") || !strcmp(command, "run") ||
                             !strcmp(command, "package"))) {
        package_warn_names(&d.arena, d.project_root);
      }
      const char *project_root = package_find_root(&d.arena, path);
      if (sdk_from && !project_root) {
        package_use_sdk_imports();
      }
      /* Only a project manifest carries the lock, stamp and [tables] that
         this guard verifies; a package checkout resolves its dependencies
         from sibling checkouts and locks nothing. */
      if (project_root &&
          package_exists(package_path(&d.arena, project_root, PACKAGE_MANIFEST)) &&
          (sdk_from || !ends(input, ".zx") || strcmp(command, "inspect"))) {
        package_fd = package_guard(project_root, 0);
        d.sdk_lock = package_path(&d.arena, project_root, PACKAGE_LOCK);
        ZxRuntime package_runtime = {0};
        package_check(&package_runtime, &d.arena, project_root,
                      !strcmp(command, "build") || !strcmp(command, "run") ||
                          !strcmp(command, "services") || !strcmp(command, "package"));
        zx_dispose(&package_runtime);
      }
      free(path);
    }
  }
  char *cwd = host_realpath(".");
  if (!cwd) {
    zx_error("cannot read working directory");
  }
  if (output) {
    output = driver_path(&d, cwd, output);
  }
  free(cwd);
  CompilerImage image = {0};
  int image_fd = -1;
  char run_digest[65] = {0};
  const char *place = NULL;
#if defined(__linux__) && !defined(__ANDROID__) && !defined(ZX_PORTABLE)
  if (!strcmp(command, "run")) {
    place = driver_run_place(&d, input);
    zx_kept_place(place);
  }
#endif
  const Language *entry_language =
      source_input && !strcmp(command, "run") ? language_of(input) : NULL;
  ScriptCache script = {.compiler_root = d.root, .language = entry_language};
  SourceOverlay snapshot = {0};
#ifdef __linux__
  /* Cache direct runs of self-contained scripts. The linker must
     see the exact bytes used for the key, even during concurrent edits. */
  if (place && entry_language && entry_language->read_script && !overlay && !sdk_from &&
      !d.sdk_lock) {
    size_t size = strlen(place) + sizeof ".zx";
    char *file = source_alloc(&d.arena, size);
    snprintf(file, size, "%s.zx", place);
    script.file = file;
    char *path = host_realpath(input);
    if (path && language_of(path) == entry_language) {
      snapshot.path = source_text(&d.arena, path, strlen(path));
      snapshot.text = driver_read(&d, path, &snapshot.length);
      script.source = (Source){snapshot.path, snapshot.text, snapshot.length, &d.arena};
      image = entry_language->read_script(&script);
    }
    free(path);
  }
#endif
  if (image.data) {
    /* Standalone cache entries need no provider discovery or UI host.
       The runner verifies and decodes the image before executing it. */
    runtime.program.view = -1;
  } else if (source_input) {
    SourceOverlay *buffers = overlay ? read_overlays(&d.arena) : NULL;
    if (script.source.path) {
      buffers = &snapshot;
    }
    /* Cached scripts use the same frame information as saved images. */
    int flags =
        (external_packages ? LINK_EXTERNAL_PACKAGES : 0) |
        (!strcmp(command, "check") ? LINK_CHECK : 0) |
        (!strcmp(command, "run") && !(entry_language && entry_language->read_script)
             ? LINK_MODULE_LINES
             : 0);
#if defined(ZIRAN_NATIVE) && !defined(ZIRAN_WITHOUT_C99)
    const char *direct = getenv("ZIRAN_ASM_IR");
    if (!direct && ends(input, ".asm")) {
      direct = getenv("ZIRAN_NASM_IR");
    }
    if (direct && *direct && strcmp(direct, "0") &&
        language_assembly(strrchr(input, '.')) && !strcmp(command, "build") &&
        image_target(target)) {
      if (strcmp(direct, "1") || defines || external_packages) {
        zx_error(
            "direct assembly builds require a value of 1 and plain assembly inputs");
      }
      ZxValue android = package_android_entries(&runtime, &d.arena, d.sdk_lock);
      image = compiler_assembly_image(&runtime, input, d.root, buffers, extra_files,
                                      extra_count, android);
    }
#endif
    if (!image.data && (extra_count || defines)) {
      compiler_source_files(&runtime, input, d.root, buffers, flags, extra_files,
                            extra_count, defines);
    } else if (!image.data) {
      compiler_source(&runtime, script.source.path ? script.source.path : input, d.root,
                      bindings ? stdout : NULL, buffers, flags,
                      script.source.path ? &script : NULL);
    }
  } else if (native || aot || !strcmp(command, "run") || !strcmp(command, "package") ||
             (!strcmp(command, "build") &&
              (image_target(target) || !strcmp(target, "web"))) ||
             !strcmp(command, "encode")) {
#if defined(__linux__) && !defined(__ANDROID__) && !defined(ZX_PORTABLE)
    if (!strcmp(command, "run") && strcmp(input, "-")) {
      image_fd = driver_snapshot(input, &image, run_digest);
    }
#endif
    if (image_fd < 0) {
      image = read_image(&d, input);
    }
    if (!strcmp(command, "run")) {
      load_for_run(&runtime, image, run_digest);
    } else {
      zx_load(&runtime, image.data, image.length);
    }
  } else if (details || !strcmp(input, "-")) {
    image = read_image(&d, input);
    zx_load_with_layout(&runtime, image.data, image.length, details);
  } else {
    zx_load_file(&runtime, input);
  }
  /* Generated functions and their embedded graph must agree on every slot. */
  if (source_input && (native || !strcmp(command, "package"))) {
    image = driver_encode_zx01(&d);
    compiler_dispose(&runtime);
    runtime = (ZxRuntime){0};
    zx_load(&runtime, image.data, image.length);
  }
  int status = 0;
  if (bindings) {
    if (fflush(stdout) || ferror(stdout)) {
      zx_error("cannot write bindings");
    }
  } else if (!strcmp(command, "check")) {
    printf("%s: types and supported constructs verified\n", input);
  } else if (!strcmp(command, "inspect")) {
    driver_inspect(&d, details, graph ? image.data : NULL, ops);
    free(layout.module_offsets);
    free(layout.function_offsets);
    free(layout.resource_payloads);
  } else if (!strcmp(command, "source") || !strcmp(command, "encode") ||
             !strcmp(command, "emit-native")) {
    emit(&d, native ? input : NULL, output, functions_only, units, image);
  } else if (!strcmp(command, "services")) {
    if (strcmp(target, "android") || !output) {
      zx_error("services requires --target android -o BUILD_DIRECTORY");
    }
    driver_services(&d, target, driver_path(&d, output, "services.h"), 0);
  } else if (!strcmp(command, "run")) {
    if (!image.data) {
      image = driver_encode_zx01(&d);
      if (script.source.path && driver_standalone(&d)) {
        entry_language->write_script(&script, image);
      }
    }
    driver_run_image(&d, input, place, image, image_fd, run_digest,
                     argv + program_first, package_fd);
  } else if (!strcmp(command, "package")) {
    driver_package_host(&d, input, output, image);
  } else if (aot) {
    driver_aot(&d, output, image);
    puts(output);
  } else {
    const char *base = strrchr(input, '/');
    base = base ? base + 1 : input;
    char *name = source_text(&d.arena, base, strlen(base));
    char *dot = strrchr(name, '.');
    if (dot) {
      *dot = 0;
    }
    const char *extension = assembly               ? ".s"
                            : image_target(target) ? ".zx"
                            : (!strcmp(target, "windows")
#ifdef _WIN32
                               || !strcmp(target, "native")
#endif
                                   )
                                ? ".exe"
                                : "";
    if (!output) {
      char *filename = source_alloc(&d.arena, strlen(name) + strlen(extension) + 1);
      strcpy(filename, name);
      strcat(filename, extension);
      output = driver_path(
          &d, driver_path(&d, d.project_root ? d.project_root : d.root, "build"),
          filename);
    } else if (!strcmp(extension, ".exe")) {
      /* Explorer and the Command Prompt start a Windows program only by its
         extension, so -o dist/app means dist/app.exe. */
      const char *file = strrchr(output, '/');
      const char *slash = strrchr(output, '\\');
      file = slash && (!file || slash > file) ? slash : file;
      if (!strchr(file ? file + 1 : output, '.')) {
        char *named = source_alloc(&d.arena, strlen(output) + 5);
        strcpy(named, output);
        strcat(named, ".exe");
        output = named;
      }
    }
    if (assembly && host_same_file(input, output) > 0) {
      zx_error("assembly output must be distinct from the ZX image");
    }
    if (native) {
      driver_native(&d, target, output, image);
      puts(output);
    } else if (!strcmp(target, "web")) {
      if (!image.data) {
        image = driver_encode_zx01(&d);
      }
      d.web_image = image;
      status = driver_web(&d, output);
      const char *inspect = driver_environment(&d, "ZIRAN_PREVIEW_INSPECT");
      if (!status && inspect && !strcmp(inspect, "1")) {
        driver_inspect(&d, NULL, NULL, 0);
      } else if (!status) {
        puts(output);
      }
    } else {
      if (!image.data) {
        image = driver_encode_zx01(&d);
      }
      if (d.runtime->program.descriptor_words) {
        driver_publish_typed_image(&d, output, image);
      } else {
        emit(&d, NULL, output, 0, 0, image);
      }
      puts(output);
    }
  }
  gpu_build_finish(d.gpu);
  /* File reads borrow driver storage. Streams and the encoder own buffers. */
  if (image.capacity) {
    free(image.data);
  }
  if (package_fd) {
    host_unlock(package_fd);
  }
  source_free(&d.arena);
  free(d.args);
  compiler_dispose(&runtime);
  return status;
}

#include "../../platform/windows/entry.h"
