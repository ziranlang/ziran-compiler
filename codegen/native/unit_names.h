#ifndef ZIRAN_NATIVE_UNIT_NAMES_H
#define ZIRAN_NATIVE_UNIT_NAMES_H
#include <ctype.h>
#include <errno.h>
#include <limits.h>

/* Native units use module identities and module-local function ordinals. The
 * executable's binding unit retains the reopened image's runtime indices.
 * Neither a different image digest nor an unrelated module's indices belong
 * in a dependency unit's LLVM symbols. */
typedef struct {
  const ZxProgram *program;
  char (*modules)[65];
  uint32_t *ordinals;
} NativeUnitNames;

enum {
  NATIVE_UNIT_BODY = 1,
  NATIVE_UNIT_SCALAR = 2,
  NATIVE_UNIT_TYPED = 4,
  NATIVE_UNIT_RUNTIME = 8,
  NATIVE_UNIT_CALLER = 16,
  NATIVE_UNIT_CALLBACK = 32
};

static NativeUnitNames native_unit_names(const ZxProgram *p) {
  NativeUnitNames names = {.program = p};
  names.modules = calloc(p->module_count ? p->module_count : 1, sizeof *names.modules);
  names.ordinals =
      calloc(p->function_count ? p->function_count : 1, sizeof *names.ordinals);
  uint32_t *counts = calloc(p->module_count ? p->module_count : 1, sizeof *counts);
  if (!names.modules || !names.ordinals || !counts) {
    zx_error("out of memory");
  }

  typedef struct {
    char digest[65];
    uint32_t occurrences;
  } Identity;

  size_t capacity = 1;
  while (capacity / 2 <= p->module_count) {
    if (capacity > SIZE_MAX / 2 / sizeof(Identity)) {
      zx_error("too many native modules");
    }
    capacity *= 2;
  }
  Identity *identities = calloc(capacity, sizeof *identities);
  if (!identities) {
    zx_error("out of memory");
  }
  for (uint32_t m = 0; m < p->module_count; m++) {
    const ZxHeap *text = p->strings[p->modules[m].id].heap;
    if (text->length > SIZE_MAX / 2) {
      zx_error("native module identity too long");
    }
    size_t length = text->length * 2;
    unsigned char *utf16 = malloc(length ? length : 1);
    if (!utf16) {
      zx_error("out of memory");
    }
    for (size_t i = 0; i < text->length; i++) {
      utf16[i * 2] = (unsigned char)text->text[i];
      utf16[i * 2 + 1] = (unsigned char)(text->text[i] >> 8);
    }
    char digest[65], key[80];
    zx_sha256_hex((const char *)utf16, length, digest);
    free(utf16);
    size_t bucket = 0;
    for (unsigned i = 0; i < 8; i++) {
      bucket = bucket * 33 + (unsigned char)digest[i];
    }
    bucket &= capacity - 1;
    while (identities[bucket].occurrences &&
           strcmp(identities[bucket].digest, digest)) {
      bucket = (bucket + 1) & (capacity - 1);
    }
    Identity *identity = identities + bucket;
    if (!identity->occurrences) {
      memcpy(identity->digest, digest, sizeof digest);
    }
    /* Valid images may contain distinct modules with the same identity. Keep
     * their symbols separate without incorporating unrelated module indices. */
    snprintf(key, sizeof key, "%s:%u", digest, identity->occurrences++);
    zx_sha256_hex(key, strlen(key), names.modules[m]);
  }
  free(identities);
  for (uint32_t f = 0; f < p->function_count; f++) {
    uint32_t m = p->functions[f].module;
    if (m >= p->module_count) {
      zx_error("invalid native function module");
    }
    names.ordinals[f] = counts[m]++;
  }
  free(counts);
  return names;
}

static void native_unit_names_dispose(NativeUnitNames *names) {
  free(names->modules);
  free(names->ordinals);
}

static void native_unit_function_name(FILE *out, const NativeUnitNames *names,
                                      const char *prefix, uint32_t id) {
  if (id >= names->program->function_count) {
    zx_error("invalid native unit function reference");
  }
  fprintf(out, "%s%s_%u", prefix, names->modules[names->program->functions[id].module],
          names->ordinals[id]);
}

/* Rewrite only generated global identifier tokens. Quoted LLVM strings and
 * comments are copied verbatim, including any text resembling a symbol. */
static void native_unit_symbol(FILE *out, const NativeUnitNames *names,
                               const char *symbol, unsigned char *functions,
                               unsigned char *modules) {
  static const struct {
    const char *input, *output;
    unsigned char reference;
    int module, suffix;
  } kinds[] = {{"fn_zx_", "fn_zxu_", NATIVE_UNIT_BODY, 0, 0},
               {"scalar_zx_", "scalar_zxu_", NATIVE_UNIT_SCALAR, 0, 0},
               {"storage_zx_", "storage_zxu_", 0, 0, 0},
               {"try_zx_", "try_zxu_", 0, 0, 1},
               {"zx_t", "zx_tu_", NATIVE_UNIT_TYPED, 0, 0},
               {"typed_zx_", "typed_zxu_", NATIVE_UNIT_CALLER, 0, 0},
               {"args", "zx_args_", 0, 0, 0},
               {"path_args", "zx_path_args_", 0, 0, 0},
               {"loop_args", "zx_loop_args_", 0, 0, 0},
               {"indices", "zx_indices_", 0, 0, 0},
               {"natives", "zx_natives_", 0, 0, 0},
               {"path_indices", "zx_path_indices_", 0, 0, 0},
               {"loop_indices", "zx_loop_indices_", 0, 0, 0},
               {"path_skips", "zx_path_skips_", 0, 0, 0},
               {"leaf_zx_", "leaf_zxu_", 0, 0, 0},
               {"call_zx_", "call_zxu_", NATIVE_UNIT_CALLBACK, 0, 0},
               {"leaf_args", "zx_leaf_args_", 0, 0, 0},
               {"leaf_indices", "zx_leaf_indices_", 0, 0, 0},
               {"leaf_field_", "zx_leaf_field_", 0, 0, 1},
               {"fast_zx_", "fast_zxu_", 0, 0, 1},
               {"fast_wait_", "zx_fast_wait_", 0, 0, 1},
               {"fast_field_", "zx_fast_field_", 0, 0, 1},
               {"field_slot_", "zx_field_slot_", 0, 0, 1},
               {"loop_skips_", "zx_loop_skips_", 0, 0, 1},
               {"loop_zx_", "loop_zxu_", 0, 0, 1},
               {"zx_init_", "zx_init_u_", 0, 0, 1},
               {"zx_region_", "zx_region_u_", 0, 0, 1},
               {"zx_runtime_id_", "zx_runtime_u_", NATIVE_UNIT_RUNTIME, 0, 0},
               {"zx_module_id_", "zx_module_u_", 0, 1, 0}};

  for (size_t k = 0; k < sizeof kinds / sizeof *kinds; k++) {
    size_t length = strlen(kinds[k].input);
    if (strncmp(symbol, kinds[k].input, length) ||
        !isdigit((unsigned char)symbol[length])) {
      continue;
    }
    char *end;
    errno = 0;
    unsigned long value = strtoul(symbol + length, &end, 10);
    if ((!kinds[k].suffix && *end) || (kinds[k].suffix && *end != '_')) {
      continue;
    }
    if (errno || value > UINT32_MAX ||
        value >= (kinds[k].module ? names->program->module_count
                                  : names->program->function_count)) {
      zx_error("invalid native unit symbol %s", symbol);
    }
    uint32_t id = (uint32_t)value;
    fputc('@', out);
    if (kinds[k].module) {
      fprintf(out, "%s%s", kinds[k].output, names->modules[id]);
      modules[id] = 1;
    } else {
      native_unit_function_name(out, names, kinds[k].output, id);
      functions[id] |= kinds[k].reference;
    }
    fputs(end, out);
    return;
  }
  fprintf(out, "@%s", symbol);
}

static void native_unit_rewrite(FILE *input, FILE *out, const NativeUnitNames *names,
                                unsigned char *functions, unsigned char *modules) {
  rewind(input);
  int ch;
  while ((ch = fgetc(input)) != EOF) {
    if (ch == ';' || ch == '"') {
      int quote = ch;
      fputc(ch, out);
      while ((ch = fgetc(input)) != EOF) {
        fputc(ch, out);
        if (quote == '"' && ch == '\\') {
          ch = fgetc(input);
          if (ch != EOF) {
            fputc(ch, out);
          }
        } else if (ch == (quote == ';' ? '\n' : '"')) {
          break;
        }
      }
      continue;
    }
    if (ch == '{') {
      /* Nothing unwinds through ZX functions. Unmarked, each one would carry an
       * unwind table entry. */
      ch = fgetc(input);
      fputs(ch == '\n' ? "nounwind {" : "{", out);
      if (ch != EOF) {
        ungetc(ch, input);
      }
      continue;
    }
    if (ch != '@') {
      fputc(ch, out);
      continue;
    }
    char symbol[256];
    size_t used = 0;
    while ((ch = fgetc(input)) != EOF && (isalnum((unsigned char)ch) || ch == '_' ||
                                          ch == '.' || ch == '$' || ch == '-')) {
      if (used + 1 == sizeof symbol) {
        zx_error("native LLVM identifier too long");
      }
      symbol[used++] = (char)ch;
    }
    symbol[used] = 0;
    native_unit_symbol(out, names, symbol, functions, modules);
    if (ch != EOF) {
      ungetc(ch, input);
    }
  }
  if (ferror(input) || ferror(out)) {
    zx_error("cannot write native LLVM unit");
  }
}
#endif
