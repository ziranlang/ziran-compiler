/* Exercise the whole image writer without linking a language frontend. */
#include "../codegen/asm_flow.h"
#include "../codegen/encode.h"
#include "../../zx/ops01.h"
#include <assert.h>
#include <stdio.h>

typedef struct {
  ZxRuntime *runtime;
  ZxProgram *program;
} StringTable;

static uint32_t intern(void *context, const uint16_t *units, uint32_t count) {
  StringTable *table = context;
  ZxProgram *p = table->program;
  uint32_t index = p->string_count++;
  p->strings = realloc(p->strings, p->string_count * sizeof *p->strings);
  assert(p->strings);
  p->strings[index] = zx_string(table->runtime, units, count);
  return index;
}

typedef struct IncludeFile {
  struct IncludeFile *next;
  char *path, *text;
  size_t length;
} IncludeFile;

static char *read_source(const char *path, size_t *size) {
  FILE *input = fopen(path, "rb");
  if (!input) {
    return NULL;
  }
  assert(!fseek(input, 0, SEEK_END));
  long length = ftell(input);
  assert(length >= 0 && !fseek(input, 0, SEEK_SET));
  char *source = malloc((size_t)length + 1);
  assert(source && fread(source, 1, length, input) == (size_t)length && !fclose(input));
  source[length] = 0;
  *size = length;
  return source;
}

/* Match the Linux reference's project root and -Iinclude/ search order.
 * The assembler borrows names and bytes across translation units. */
static const char *read_include(void *context, const char *from, const char *name,
                                const char **resolved, size_t *length) {
  (void)from;
  IncludeFile **files = context;
  for (int i = 0; i < 2; ++i) {
    size_t n = strlen(name) + sizeof "include/";
    char *path = malloc(n);
    assert(path);
    snprintf(path, n, "%s%s", i ? "include/" : "", name);
    IncludeFile *file = *files;
    while (file && strcmp(file->path, path)) {
      file = file->next;
    }
    if (file) {
      free(path);
    } else {
      char *text = read_source(path, length);
      if (!text) {
        free(path);
        continue;
      }
      file = malloc(sizeof *file);
      assert(file);
      *file = (IncludeFile){*files, path, text, *length};
      *files = file;
    }
    *resolved = file->path;
    *length = file->length;
    return file->text;
  }
  return NULL;
}

int main(int argc, char **argv) {
  assert(argc >= 4);
  ZxRuntime runtime = {0};
  ZxValue *strings = malloc(2 * sizeof *strings);
  assert(strings);
  strings[0] = zx_utf8(&runtime, "scalar");
  strings[1] = zx_utf8(&runtime, "main");
  ZxExport e = {.name = 1, .slot = 0, .descriptor = UINT32_MAX};
  ZxModule module = {.slots = 1, .export_count = 1, .exports = &e};
  ZxFunction fn[4] = {{0},
                      {0},
                      {.name = 1, .result = ZX01_TYPED_TAG | ZX01_I32},
                      {.name = 1, .result = ZX01_TYPED_TAG | ZX01_I32}};
  ZxProgram p = {.string_count = 2,
                 .strings = strings,
                 .module_count = 1,
                 .modules = &module,
                 .function_count = 4,
                 .functions = fn,
                 .view = -1};
  IrFunction f[4] = {0};
  IrWords types = {0};
  IrSignature entry = {0};
  IrBuilder b = ir_begin(&f[0].body, &types, ZX01_VOID, &entry, 1);
  ir_position(&b, 0);
  uint32_t closure = ir_append(&b, ZX01_CLOSURE, ZX01_FN, (uint32_t[]){2}, 1);
  uint32_t dyn = ir_append(&b, ZX01_BOX, ZX01_DYN, &closure, 1);
  ir_append(&b, ZX01_GLOBAL_SET, ZX01_VOID, (uint32_t[]){0, 0, dyn}, 3);
  ir_return(&b, UINT32_MAX);
  f[0].values = ir_finish(&b);
  ZxInstruction wrapper[] = {{ZX_OP_DIRECT, 2, (uint32_t[]){0, 3}},
                             {ZX_OP_RETURN, 1, (uint32_t[]){0}}};
  if (atoi(argv[3]) & 1) {
    fn[2].registers = 1;
    fn[2].length = 2;
    fn[2].code = wrapper;
  } else {
    b = ir_begin(&f[2].body, &types, ZX01_I32, &entry, 1);
    ir_position(&b, 0);
    uint32_t value = ir_append(&b, ZX01_CALL, ZX01_I32, (uint32_t[]){3}, 1);
    ir_return(&b, value);
    f[2].values = ir_finish(&b);
  }
  char error[512] = {0};
  StringTable table = {&runtime, &p};
  AsmStrings pool = {&table, intern};
  int compact = (atoi(argv[3]) & 4) || getenv("ZIRAN_TEST_ASM_COMPACT");
  int ok;
  if (argc > 4) {
    size_t count = argc - 4;
    ZiranNasmSource *sources = calloc(count, sizeof *sources);
    IncludeFile *files = NULL;
    ZiranAsmIncludes *includes = calloc(count, sizeof *includes);
    assert(sources && includes);
    for (size_t i = 0; i < count; i++) {
      includes[i] = (ZiranAsmIncludes){&files, argv[4 + i], read_include};
      sources[i].source = read_source(argv[4 + i], &sources[i].length);
      assert(sources[i].source);
      sources[i].includes = &includes[i];
    }
    ok = asm_ir_nasm(sources, count, &f[3], &types, pool, compact, error, sizeof error);
    for (size_t i = 0; i < count; i++) {
      free((void *)sources[i].source);
    }
    free(sources);
    free(includes);
    while (files) {
      IncludeFile *next = files->next;
      free(files->text);
      free(files->path);
      free(files);
      files = next;
    }
  } else {
    char source[1024];
    size_t n = fread(source, 1, sizeof source, stdin);
    assert(feof(stdin));
    ok = asm_ir_flow(source, n, atoi(argv[1]), &f[3], &types, pool, compact, error,
                     sizeof error);
  }
  if (!ok) {
    fprintf(stderr, "%s\n", error);
    return 1;
  }
  if (atoi(argv[3]) & 8) {
    fprintf(stderr, "%u\n", f[3].values);
  }
  CompilerImage image = zx_encode_ir(&p, &runtime, zx_null(), f);
  ZxRuntime reader = {0};
  zx_load(&reader, image.data, image.length);
  assert(reader.program.function_count == 3);
  if (!(atoi(argv[3]) & 2)) {
    ZxValue result = zx_start(&reader);
    assert(result.type == ZX_NUMBER);
    printf("%.0f\n", result.number);
  }
  compiler_dispose(&reader);
  FILE *out = fopen(argv[2], "wb");
  assert(out && fwrite(image.data, 1, image.length, out) == image.length &&
         !fclose(out));
  free(image.data);
  for (int i = 0; i < 4; i++) {
    free(f[i].body.words);
    free(f[i].lines.words);
  }
  free(types.words);
  free(p.strings);
  compiler_dispose(&runtime);
  return 0;
}
