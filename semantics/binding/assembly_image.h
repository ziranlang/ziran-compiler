#ifndef ZIRAN_ASSEMBLY_IMAGE_H
#define ZIRAN_ASSEMBLY_IMAGE_H
#include "../../codegen/asm_flow.h"

/* The assembler can declare another helper while building a body. Keep the
 * builders at stable addresses until the function table is sealed. */
typedef struct AssemblyBody {
  struct AssemblyBody *previous;
  IrFunction ir;
  ZxFunction function;
} AssemblyBody;

typedef struct {
  Frontend *frontend;
  AssemblyBody *last;
} AssemblyImage;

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
  Arena *arena = &image->frontend->arena;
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

CompilerImage compiler_nasm_image(ZxRuntime *runtime, const char *input,
                                  const char *root, SourceOverlay *overlays,
                                  const char **files, size_t count, ZxValue android) {
  CompilerProfile phase;
  compiler_profile_enter(&phase, "nasm", input);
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
  ZiranNasmSource *units = assembly_units(&f, &entry, files, count);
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
  IrBuilder b = ir_begin(&init->body, &types, ZX01_VOID, &empty, 1);
  ir_position(&b, 0);
  uint32_t closure = ir_append(&b, ZX01_CLOSURE, ZX01_FN, &main_id, 1);
  uint32_t dyn = ir_append(&b, ZX01_BOX, ZX01_DYN, &closure, 1);
  ir_append(&b, ZX01_GLOBAL_SET, ZX01_VOID, (uint32_t[]){0, 0, dyn}, 3);
  ir_return(&b, UINT32_MAX);
  init->values = ir_finish(&b);
  char error[512] = {0};
  if (!asm_ir_nasm(units, count + 1, main, &types,
                   (AsmStrings){&image, assembly_string},
                   (AsmFunctions){&image, assembly_function}, 1, error, sizeof error)) {
    zx_error("%s: %s", path, *error ? error : "cannot lower NASM to IR");
  }
  free(path);
  free(types.words);
  p->functions = grow(NULL, p->function_count, sizeof *p->functions);
  IrFunction *ir = grow(NULL, p->function_count, sizeof *ir);
  AssemblyBody *body = image.last;
  for (uint32_t i = p->function_count; i; --i, body = body->previous) {
    p->functions[i - 1] = body->function;
    ir[i - 1] = body->ir;
  }
  compiler_profile_leave(&phase);
  compiler_profile_enter(&phase, "encode", NULL);
  CompilerImage result = zx_encode_ir(p, runtime, android, ir);
  compiler_profile_count("image.bytes", result.length);
  compiler_profile_leave(&phase);
  for (uint32_t i = 0; i < p->function_count; ++i) {
    free(ir[i].body.words);
    free(ir[i].lines.words);
  }
  free(ir);
  source_free(&f.arena);
  return result;
}
#endif
