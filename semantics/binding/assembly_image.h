#ifndef ZIRAN_ASSEMBLY_IMAGE_H
#define ZIRAN_ASSEMBLY_IMAGE_H
#include "../../codegen/asm_flow.h"

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <pthread.h>

/* One consumer per link. The caller owns include resolution and waits for
 * each batch before reusing its storage. Only one side waits at a time. */
typedef struct {
  pthread_t thread;
  pthread_mutex_t lock;
  pthread_cond_t changed;
  ZiranAsmTask consume;
  void *current;
  int started, stop;
} AssemblyWork;

static void *assembly_consume(void *data) {
  AssemblyWork *work = data;
  pthread_mutex_lock(&work->lock);
  for (;;) {
    while (!work->consume && !work->stop) {
      pthread_cond_wait(&work->changed, &work->lock);
    }
    if (work->stop) {
      break;
    }
    pthread_mutex_unlock(&work->lock);
    work->consume(work->current);
    pthread_mutex_lock(&work->lock);
    work->consume = NULL;
    pthread_cond_signal(&work->changed);
  }
  pthread_mutex_unlock(&work->lock);
  return NULL;
}

static void assembly_pair(void *host, ZiranAsmTask consume, void *current,
                          ZiranAsmTask expand, void *next) {
  AssemblyWork *work = host;
  if (!work->started) {
    if (pthread_create(&work->thread, NULL, assembly_consume, work)) {
      consume(current);
      expand(next);
      return;
    }
    work->started = 1;
  }
  pthread_mutex_lock(&work->lock);
  work->consume = consume;
  work->current = current;
  pthread_cond_signal(&work->changed);
  pthread_mutex_unlock(&work->lock);
  expand(next);
  pthread_mutex_lock(&work->lock);
  while (work->consume) {
    pthread_cond_wait(&work->changed, &work->lock);
  }
  pthread_mutex_unlock(&work->lock);
}

static void assembly_stop(void *host) {
  AssemblyWork *work = host;
  if (work->started) {
    pthread_mutex_lock(&work->lock);
    work->stop = 1;
    pthread_cond_signal(&work->changed);
    pthread_mutex_unlock(&work->lock);
    pthread_join(work->thread, NULL);
  }
  pthread_cond_destroy(&work->changed);
  pthread_mutex_destroy(&work->lock);
}
#endif

/* The assembler can declare another helper while building a body. Keep the
 * builders at stable addresses until the function table is sealed. */
typedef struct AssemblyBody {
  struct AssemblyBody *previous;
  IrFunction ir;
  ZxFunction function;
} AssemblyBody;

typedef struct {
  Frontend *frontend;
  Arena bodies;
  AssemblyBody *last;
} AssemblyImage;

static void assembly_release_sources(void *context) {
  AssemblyImage *image = context;
  source_free(&image->frontend->arena);
}

static uint32_t assembly_string(void *context, const uint16_t *units, uint32_t n) {
  AssemblyImage *image = context;
  ZxProgram *p = &image->frontend->runtime->program;
  if (p->string_count == UINT32_MAX) {
    zx_error("too many assembly constants");
  }
  uint32_t id = p->string_count++;
  p->strings = grow(p->strings, p->string_count, sizeof *p->strings);
  p->strings[id] = zx_string(image->frontend->runtime, units, n);
  return id;
}

static IrFunction *assembly_function(void *context, IrSignature signature,
                                     uint32_t result, uint32_t *id) {
  AssemblyImage *image = context;
  Arena *arena = &image->bodies;
  if (image->frontend->runtime->program.function_count == UINT32_MAX) {
    zx_error("too many assembly functions");
  }
  *id = image->frontend->runtime->program.function_count++;
  AssemblyBody *body = source_alloc(arena, sizeof *body);
  *body = (AssemblyBody){.previous = image->last};
  image->last = body;
  ZxFunction *fn = &body->function;
  fn->arity = signature.count;
  if (signature.count) {
    fn->parameters = grow(NULL, signature.count, sizeof *fn->parameters);
    for (uint32_t i = 0; i < signature.count; ++i) {
      fn->parameters[i] = ZX01_TYPED_TAG | signature.types[i];
    }
  }
  fn->result = ZX01_TYPED_TAG | result;
  return &body->ir;
}

/* As in C main, a nonzero return invokes normal process termination.
 * Keep this outside the guest body so internal calls still return values. */
static uint32_t assembly_entry(AssemblyImage *image, IrWords *types, uint32_t callee) {
  IrSignature blocks[3] = {0};
  uint32_t id;
  IrFunction *fn = assembly_function(image, blocks[0], ZX01_I32, &id);
  image->last->function.name = 1;
  IrBuilder b = ir_begin(&fn->body, types, ZX01_I32, blocks, 3);
  ir_position(&b, 0);
  uint32_t result = ir_append(&b, ZX01_CALL, ZX01_I32, &callee, 1);
  uint32_t zero = asm_ir_const(&b, 0);
  uint32_t success =
      ir_append(&b, ZX01_COMPARE, ZX01_BOOL, (uint32_t[]){0, result, zero}, 3);
  ir_transfer(&b, success, (IrEdge){2, 0, NULL}, (IrEdge){1, 0, NULL});
  ir_position(&b, 1);
  uint32_t terminate = asm_builtin(&b, ZX_BUILTIN_C_TERMINATE);
  uint32_t status = ir_append(&b, ZX01_CONVERT, ZX01_F64, (uint32_t[]){3, result}, 2);
  uint32_t boxed = ir_append(&b, ZX01_BOX, ZX01_DYN, &status, 1);
  asm_invoke2(&b, terminate, boxed, asm_box_unsigned(&b, zero));
  ir_transfer(&b, UINT32_MAX, (IrEdge){2, 0, NULL}, (IrEdge){0});
  ir_position(&b, 2);
  ir_return(&b, result);
  fn->values = ir_finish(&b);
  return id;
}

/* Read directly into the expander's mutable storage. Report any size change
 * through the ordered link so the preceding consumer always gets joined. */
static int assembly_read_unit(const ZiranAsmIncludes *includes, char *bytes,
                              size_t length) {
  AssemblyInputs *inputs = includes->context;
  FILE *in = frontend_open(inputs->frontend, includes->path);
  if (!in) {
    return 0;
  }
  int ok = fread(bytes, 1, length, in) == length && fgetc(in) == EOF && !ferror(in);
  if (fclose(in) || !ok) {
    return 0;
  }
  compiler_profile_count("assembly.stream.units", 1);
  compiler_profile_count("assembly.stream.bytes", length);
  return 1;
}

CompilerImage compiler_assembly_image(ZxRuntime *runtime, const char *input,
                                      const char *root, SourceOverlay *overlays,
                                      const char **files, size_t count,
                                      ZxValue android) {
  CompilerProfile phase;
  compiler_profile_enter(&phase, ends(input, ".asm") ? "nasm" : "assembly", input);
  CompilerProfile stage;
  compiler_profile_enter(&stage, "assembly.inputs", NULL);
  char *path = host_realpath(input);
  if (!path) {
    zx_error("source does not exist: %s", input);
  }
  Frontend f = {.runtime = runtime, .compiler_root = root, .overlays = overlays};
  char *dir = source_text(&f.arena, path, strlen(path));
  host_parent(dir);
  f.entry_dir = dir;
  f.import_cache = source_alloc(&f.arena, sizeof *f.import_cache);
  package_source_roots(&f);
  package_library_entry(&f, path);
  Source entry = {.path = path, .arena = &f.arena};
  entry.text = frontend_read_source(&f, path, &entry.length);
  int intel = ends(path, ".asm");
  if (count && !intel) {
    zx_error("only NASM supports multiple assembly inputs");
  }
  AsmInputMode mode = count ? ASM_LINK_NASM : intel ? ASM_INTEL : ASM_GNU;
  ZxExport *entry_export = grow(NULL, 1, sizeof *entry_export);
  ZxModule *module = grow(NULL, 1, sizeof *module);
  *module = (ZxModule){.slots = 1, .export_count = 1, .exports = entry_export};
  AssemblyImage image = {.frontend = &f};
  ZxProgram *p = &runtime->program;
  *p = (ZxProgram){.module_count = 1,
                   .modules = module,
                   .view = -1,
                   .string_count = 2,
                   .strings = grow(NULL, 2, sizeof *p->strings)};
  p->strings[0] = zx_utf8(runtime, module_id(&f, path));
  p->strings[1] = zx_utf8(runtime, "main");
  Type number = {.kind = ZX_NUMBER};
  Type callable = {.kind = ZX_FUNCTION, .result = &number};
  SourceModule source = {.source = entry};
  TypeRecorder *records = type_records_start(runtime);
  *entry_export = (ZxExport){
      .name = 1,
      .descriptor = type_records_export(records, &f, &source, &callable, NULL)};
  type_records_finish(records);
  attach_application_settings(&f);
  IrWords types = {0};
  IrSignature empty = {0};
  uint32_t main_id;
  IrFunction *init = assembly_function(&image, empty, ZX01_VOID, &module->init);
  IrFunction *main = assembly_function(&image, empty, ZX01_I32, &main_id);
  image.last->function.name = 1;
  char error[512] = {0};
  AsmOutput output = {.fn = main,
                      .types = &types,
                      .strings = {&image, assembly_string},
                      .functions = {&image, assembly_function},
                      .read_unit = assembly_read_unit,
                      .release_sources = assembly_release_sources,
                      .compact = 1};
  AssemblyInputs inputs = {.frontend = &f, .stream = !overlays};
  ZiranAsmIncludes includes = {&inputs, path, assembly_include};
  ZiranNasmSource single = {entry.text, entry.length, &includes};
  const ZiranNasmSource *units =
      count ? assembly_units(&inputs, &entry, files, count) : &single;
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
  AssemblyWork work = {0};
  if (count >= 3 && !pthread_mutex_init(&work.lock, NULL)) {
    if (!pthread_cond_init(&work.changed, NULL)) {
      output.pair = assembly_pair;
      output.finish_pairs = assembly_stop;
      output.pair_host = &work;
      inputs.lookahead = 1;
    } else {
      pthread_mutex_destroy(&work.lock);
    }
  }
#endif
  compiler_profile_leave(&stage);
  compiler_profile_enter(&stage, "assembly.lower", NULL);
  int ok = asm_ir_sources(&output, units, count + 1, mode, error, sizeof error);
  compiler_profile_leave(&stage);
  if (!ok) {
    zx_error("%s: %s", path, *error ? error : "cannot lower assembly to IR");
  }
  if (!output.process) {
    main_id = assembly_entry(&image, &types, main_id);
  }
  IrBuilder b = ir_begin(&init->body, &types, ZX01_VOID, &empty, 1);
  ir_position(&b, 0);
  uint32_t closure = ir_append(&b, ZX01_CLOSURE, ZX01_FN, &main_id, 1);
  uint32_t dyn = ir_append(&b, ZX01_BOX, ZX01_DYN, &closure, 1);
  ir_append(&b, ZX01_GLOBAL_SET, ZX01_VOID, (uint32_t[]){0, 0, dyn}, 3);
  ir_return(&b, UINT32_MAX);
  init->values = ir_finish(&b);
  free(path);
  free(types.words);
  p->functions = grow(NULL, p->function_count, sizeof *p->functions);
  IrFunction *ir = grow(NULL, p->function_count, sizeof *ir);
  AssemblyBody *body = image.last;
  for (uint32_t i = p->function_count; i; --i, body = body->previous) {
    p->functions[i - 1] = body->function;
    ir[i - 1] = body->ir;
  }
  /* The sealed tables now own the parameters and IR buffers. */
  source_free(&image.bodies);
  source_free(&f.arena);
  compiler_profile_leave(&phase);
  compiler_profile_enter(&phase, "encode", NULL);
  CompilerImage result = zx_encode_owned_ir(p, runtime, android, ir);
  compiler_profile_count("image.bytes", result.length);
  compiler_profile_leave(&phase);
  free(ir);
  return result;
}
#endif
