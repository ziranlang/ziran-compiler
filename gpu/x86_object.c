/* The object file with machine code, which links with the ZX runtime. See x86.h. */
#include "x86.h"
#ifdef ZIRAN_GPU
#include "../../zx/heap.h"
#include "shaders/x86_layout.glsl"
#include <elf.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  char *data;
  size_t length, capacity;
} Bytes;

/* Adds BYTES of DATA, or of zeros, and returns their offset. */
static size_t append(Bytes *to, const void *data, size_t bytes) {
  if (to->length + bytes > to->capacity) {
    to->capacity = 2 * (to->length + bytes) + 256;
    to->data = realloc(to->data, to->capacity);
    if (!to->data) {
      zx_error("out of memory");
    }
  }
  size_t offset = to->length;
  if (data) {
    memcpy(to->data + offset, data, bytes);
  } else {
    memset(to->data + offset, 0, bytes);
  }
  to->length += bytes;
  return offset;
}

static void align(Bytes *to, size_t boundary) {
  append(to, NULL, (boundary - to->length % boundary) % boundary);
}

enum {
  TEXT = 1,
  TABLE,
  CONSTANTS,
  TEXT_RELOCATIONS,
  TABLE_RELOCATIONS,
  SYMBOLS,
  STRINGS,
  NAMES,
  STACK,
  PLACES,
  SECTIONS,
  PLACES_SYMBOL = 1 /* the first symbol */
};

typedef struct {
  Bytes symbols, strings;
} Symbols;

static uint32_t symbol(Symbols *s, const char *name, unsigned char binding,
                       unsigned char type, uint16_t section, uint64_t value,
                       uint64_t size) {
  Elf64_Sym made = {.st_name = (uint32_t)append(&s->strings, name, strlen(name) + 1),
                    .st_info = ELF64_ST_INFO(binding, type),
                    .st_other = section ? STV_HIDDEN : STV_DEFAULT,
                    .st_shndx = section,
                    .st_value = value,
                    .st_size = size};
  return (uint32_t)(append(&s->symbols, &made, sizeof made) / sizeof made);
}

/* A value that the runtime reads by its name. */
static void constant(Bytes *constants, Symbols *symbols, const char *name,
                     const void *data, size_t bytes, size_t boundary) {
  align(constants, boundary);
  size_t offset = append(constants, data, bytes);
  symbol(symbols, name, STB_GLOBAL, STT_OBJECT, CONSTANTS, offset, bytes);
}

/* The runtime functions in the order of CALL_TYPED_CALLS and so on. */
static const char *const runtime_functions[] = {"zx_ir_typed_calls",
                                                "zx_ir_typed_memory",
                                                "zx_ir_typed_i32",
                                                "zx_ir_typed_i64",
                                                "zx_ir_typed_failure",
                                                "zx_ir_typed_call",
                                                "zx_ir_memory",
                                                "zx_ir_memory_copy",
                                                "zx_ir_missing_return",
                                                "fmod",
                                                "fmodf",
                                                "floor",
                                                "ceil",
                                                "trunc",
                                                "floorf",
                                                "ceilf",
                                                "truncf",
                                                "zx_same_value"};
_Static_assert(sizeof runtime_functions / sizeof *runtime_functions == CALL_COUNT &&
                   CODE_HELPERS >= CODE_STUBS + STUB_BYTES * CALL_COUNT,
               "a runtime function has no name or no place");

/* The functions for dynamic values. That of an operation has the operation's number. */
static const char *const helpers[HELPER_COUNT] = {
#define ZX_COMPILED_OPS
#define ZX_INSTRUCTION(name, number, ...) [number] = "zx_op_" #name,
#include "../../zx/instructions.def"
#undef ZX_INSTRUCTION
#undef ZX_COMPILED_OPS
    [HELPER_TRUTH] = "zx_ir_truth",
    [HELPER_BACKEDGE] = "zx_ir_backedge",
    [HELPER_POLL] = "zx_ir_poll",
    [HELPER_CALL] = "zx_ir_call",
    [HELPER_RESULT_TYPE] = "zx_ir_result_type",
    [HELPER_CALL_ID] = "zx_ir_call_id",
    [HELPER_GET_ITEM] = "zx_ir_get_item",
    [HELPER_SET_ITEM] = "zx_ir_set_item",
    [HELPER_GET_LENGTH] = "zx_ir_get_length",
    [HELPER_GET_FIELD] = "zx_ir_get_field",
    [HELPER_SET_FIELD] = "zx_ir_set_field"};

static void relocation(Bytes *relocations, uint64_t offset, uint32_t to,
                       uint32_t kind) {
  Elf64_Rela entry = {
      .r_offset = offset, .r_info = ELF64_R_INFO((uint64_t)to, kind), .r_addend = -4};
  append(relocations, &entry, sizeof entry);
}

/* The number of a helper's symbol after the first one of the runtime. */
static uint32_t symbol_of_helper(uint32_t helper) {
  uint32_t number = CALL_COUNT;
  for (uint32_t i = 0; i < helper; i++) {
    number += helpers[i] != NULL;
  }
  return number;
}

/* Calls a helper with the context first, and with the number of the operands or with
 * the remembered places after the operands. */
static void helper_stub(Bytes *text, Bytes *relocations, uint32_t helper,
                        uint32_t function) {
  static const unsigned char context[] = {0x48, 0x89, 0xdf}, /* mov rdi, rbx */
      count[] = {0x8b, 0x56, 0xfc},                          /* mov edx, [rsi - 4] */
      places[] = {0x48, 0x8d, 0x15, 0, 0, 0, 0},             /* lea rdx, [rip + 0] */
      jump[] = {0xe9, 0, 0, 0, 0};
  append(text, context, sizeof context);
  if (helper >= HELPER_GET_FIELD) {
    size_t at = append(text, places, sizeof places);
    relocation(relocations, at + 3, PLACES_SYMBOL, R_X86_64_PC32);
  } else if (helper < HELPER_TRUTH || helper >= HELPER_GET_ITEM) {
    append(text, count, sizeof count);
  }
  size_t at = append(text, jump, sizeof jump);
  relocation(relocations, at + 1, function, R_X86_64_PLT32);
}

/* The numbers that code reads at fixed places, and a jump to each runtime function. */
static void code_start(Bytes *text, Bytes *relocations, uint32_t first_function) {
  static const uint64_t constants[CODE_STUBS / 8] = {
      [CODE_SIGN64 / 8] = UINT64_C(1) << 63,
      [CODE_SIGN32 / 8] = UINT64_C(1) << 31,
      [CODE_TWO63 / 8] = UINT64_C(0x43e0000000000000),
      [CODE_TWO32 / 8] = UINT64_C(0x41f0000000000000),
      [CODE_LOW63 / 8] = UINT64_C(0xc3e0000000000000),
      [CODE_ONE / 8] = UINT64_C(0x3ff0000000000000)};
  append(text, constants, sizeof constants);
  for (uint32_t i = 0; i < CALL_COUNT; i++) {
    static const unsigned char jump[STUB_BYTES] = {0xe9, 0, 0, 0, 0, 0xcc, 0xcc, 0xcc};
    size_t at = append(text, jump, sizeof jump);
    relocation(relocations, at + 1, first_function + i, R_X86_64_PLT32);
  }
  for (uint32_t i = 0; i < HELPER_COUNT; i++) {
    append(text, NULL, CODE_HELPERS + HELPER_BYTES * i - text->length);
    if (helpers[i]) {
      helper_stub(text, relocations, i, first_function + symbol_of_helper(i));
    }
  }
  append(text, NULL, x86_data_base() - text->length);
}

static void write_bytes(FILE *out, const void *data, size_t bytes) {
  if (bytes && fwrite(data, 1, bytes, out) != bytes) {
    zx_error("cannot write the object file");
  }
}

/* Private dynamic bodies read all arguments before writing the sole result
 * in item_answer. A descriptor of 2 also promises no parameter checks, so
 * zx_ir_call may use the caller's output slot even when it aliases an input.
 * Older runtimes treat both descriptors as ordinary frameless bodies. */
static uint8_t private_entry(const ZxFunction *fn) {
  for (uint32_t i = 0; i < fn->arity; i++) {
    if (fn->parameters[i] != 255) {
      return 1;
    }
  }
  return 2;
}

void x86_object(FILE *out, const X86Plan *plan, const X86Code *code,
                CompilerImage image, const char *digest, const char *app_root) {
  const ZxProgram *p = plan->program;
  Bytes text = {0}, text_relocations = {0}, table = {0}, table_relocations = {0};
  Bytes constants = {0};
  Symbols symbols = {0};
  uint32_t code_base = x86_code_base(plan);
  symbol(&symbols, "", STB_LOCAL, STT_NOTYPE, 0, 0, 0);
  symbol(&symbols, "", STB_LOCAL, STT_SECTION, PLACES, 0, 0);

  /* Local symbols come first. */
  append(&table, NULL, p->function_count * sizeof(uint64_t));
  uint8_t *frameless = calloc(p->function_count + (size_t)1, 1);
  uint8_t *guarded = calloc(p->function_count + (size_t)1, 1);
  if (!frameless || !guarded) {
    zx_error("out of memory");
  }
  for (uint32_t id = 0; id < p->function_count; id++) {
    if (plan->heads[id]) {
      char name[32];
      snprintf(name, sizeof name, "fn_zx_%u", id);
      uint32_t index = plan->heads[id] - 1;
      uint32_t place = code->entries[index];
      uint32_t size = code->entries[index + 1] - place;
      uint32_t function =
          symbol(&symbols, name, STB_LOCAL, STT_FUNC, TEXT, place, size);
      Elf64_Rela entry = {.r_offset = id * sizeof(uint64_t),
                          .r_info = ELF64_R_INFO((uint64_t)function, R_X86_64_64)};
      append(&table_relocations, &entry, sizeof entry);
      uint32_t head =
          plan->functions.words[(size_t)index * FUNCTION_WORDS + FUNCTION_HEAD];
      if (plan->dynamic[id] && plan->items.words[(size_t)head * ITEM_WORDS + ITEM_Z]) {
        guarded[id] = (uint8_t)p->functions[id].registers;
        /* The high bit lets try_guarded omit the initial clear. Older
         * runtimes reject counts above 32 and use a managed frame. */
        if (!plan->items.words[(size_t)head * ITEM_WORDS + ITEM_DATA]) {
          guarded[id] |= 128;
        }
      }
      if (!plan->dynamic[id]) {
        frameless[id] = 1;
      } else if (plan->items.words[(size_t)head * ITEM_WORDS + ITEM_Y]) {
        frameless[id] = private_entry(&p->functions[id]);
      }
    }
  }
  uint32_t locals = (uint32_t)(symbols.symbols.length / sizeof(Elf64_Sym));
  for (uint32_t i = 0; i < CALL_COUNT; i++) {
    symbol(&symbols, runtime_functions[i], STB_GLOBAL, STT_NOTYPE, 0, 0, 0);
  }
  for (uint32_t i = 0; i < HELPER_COUNT; i++) {
    if (helpers[i]) {
      symbol(&symbols, helpers[i], STB_GLOBAL, STT_NOTYPE, 0, 0, 0);
    }
  }
  code_start(&text, &text_relocations, locals);
  append(&text, plan->data.words, plan->data.count * 4);
  if (text.length != code_base) {
    zx_error("the code section does not start as planned");
  }

  symbol(&symbols, "zx_bodies", STB_GLOBAL, STT_OBJECT, TABLE, 0, table.length);
  const uint32_t count = p->function_count, no_leaves = 0;
  const uint64_t image_size = image.length, no_leaf[2] = {0};
  constant(&constants, &symbols, "zx_body_count", &count, sizeof count, 4);
  constant(&constants, &symbols, "zx_leaf_count", &no_leaves, sizeof no_leaves, 4);
  constant(&constants, &symbols, "zx_leaves", no_leaf, sizeof no_leaf, 8);
  constant(&constants, &symbols, "zx_frameless", frameless, count, 1);
  uint32_t(*sizes)[2] = malloc((count ? count : 1) * sizeof *sizes);
  if (!sizes) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < count; i++) {
    sizes[i][0] = p->functions[i].registers;
    sizes[i][1] = p->functions[i].locals;
  }
  constant(&constants, &symbols, "zx_frame_sizes", sizes, count * sizeof *sizes, 4);
  free(sizes);
  constant(&constants, &symbols, "zx_image_digest", digest, strlen(digest) + 1, 1);
  if (app_root) {
    constant(&constants, &symbols, "zx_app_root", app_root, strlen(app_root) + 1, 1);
    constant(&constants, &symbols, "zx_image_size", &image_size, sizeof image_size, 8);
    constant(&constants, &symbols, "zx_image", image.data, image.length, 16);
  }
  constant(&constants, &symbols, "zx_guarded_slots", guarded, count, 1);
  free(guarded);
  free(frameless);

  static const struct {
    const char *name;
    uint32_t type, link, info;
    uint64_t flags, boundary, entry;
  } kinds[SECTIONS] = {
      [TEXT] = {".text", SHT_PROGBITS, 0, 0, SHF_ALLOC | SHF_EXECINSTR, 64, 0},
      [TABLE] = {".data.rel.ro", SHT_PROGBITS, 0, 0, SHF_ALLOC | SHF_WRITE, 8, 0},
      [CONSTANTS] = {".rodata", SHT_PROGBITS, 0, 0, SHF_ALLOC, 16, 0},
      [TEXT_RELOCATIONS] = {".rela.text", SHT_RELA, SYMBOLS, TEXT, SHF_INFO_LINK, 8,
                            sizeof(Elf64_Rela)},
      [TABLE_RELOCATIONS] = {".rela.data.rel.ro", SHT_RELA, SYMBOLS, TABLE,
                             SHF_INFO_LINK, 8, sizeof(Elf64_Rela)},
      [SYMBOLS] = {".symtab", SHT_SYMTAB, STRINGS, 0, 0, 8, sizeof(Elf64_Sym)},
      [STRINGS] = {".strtab", SHT_STRTAB, 0, 0, 0, 1, 0},
      [NAMES] = {".shstrtab", SHT_STRTAB, 0, 0, 0, 1, 0},
      [STACK] = {".note.GNU-stack", SHT_PROGBITS, 0, 0, 0, 1, 0},
      [PLACES] = {".bss", SHT_NOBITS, 0, 0, SHF_ALLOC | SHF_WRITE, 16, 0}};

  Bytes names = {0};
  Elf64_Shdr headers[SECTIONS] = {0};
  for (uint32_t i = 0; i < SECTIONS; i++) {
    const char *name = kinds[i].name ? kinds[i].name : "";
    headers[i].sh_name = (uint32_t)append(&names, name, strlen(name) + 1);
  }
  const Bytes *contents[SECTIONS] = {[TEXT] = &text,
                                     [TABLE] = &table,
                                     [CONSTANTS] = &constants,
                                     [TEXT_RELOCATIONS] = &text_relocations,
                                     [TABLE_RELOCATIONS] = &table_relocations,
                                     [SYMBOLS] = &symbols.symbols,
                                     [STRINGS] = &symbols.strings,
                                     [NAMES] = &names};
  uint64_t offset = sizeof(Elf64_Ehdr);
  for (uint32_t i = 1; i < SECTIONS; i++) {
    offset = (offset + kinds[i].boundary - 1) & ~(kinds[i].boundary - 1);
    headers[i].sh_type = kinds[i].type;
    headers[i].sh_flags = kinds[i].flags;
    headers[i].sh_link = kinds[i].link;
    headers[i].sh_info = i == SYMBOLS ? locals : kinds[i].info;
    headers[i].sh_addralign = kinds[i].boundary;
    headers[i].sh_entsize = kinds[i].entry;
    headers[i].sh_offset = offset;
    headers[i].sh_size =
        (contents[i] ? contents[i]->length : 0) + (i == TEXT ? code->bytes : 0);
    offset += headers[i].sh_size;
  }
  headers[PLACES].sh_size = plan->place_count * (uint64_t)4;
  offset = (offset + 7) & ~UINT64_C(7);
  Elf64_Ehdr header = {.e_type = ET_REL,
                       .e_machine = EM_X86_64,
                       .e_version = EV_CURRENT,
                       .e_shoff = offset,
                       .e_ehsize = sizeof(Elf64_Ehdr),
                       .e_shentsize = sizeof(Elf64_Shdr),
                       .e_shnum = SECTIONS,
                       .e_shstrndx = NAMES};
  memcpy(header.e_ident, ELFMAG, SELFMAG);
  header.e_ident[EI_CLASS] = ELFCLASS64;
  header.e_ident[EI_DATA] = ELFDATA2LSB;
  header.e_ident[EI_VERSION] = EV_CURRENT;
  static const char zeros[64];
  write_bytes(out, &header, sizeof header);
  uint64_t written = sizeof header;
  for (uint32_t i = 1; i < SECTIONS; i++) {
    write_bytes(out, zeros, headers[i].sh_offset - written);
    if (contents[i]) {
      write_bytes(out, contents[i]->data, contents[i]->length);
    }
    if (i == TEXT) {
      write_bytes(out, code->words, code->bytes);
    }
    written = headers[i].sh_offset;
    if (i != PLACES) {
      written += headers[i].sh_size;
    }
  }
  write_bytes(out, zeros, offset - written);
  write_bytes(out, headers, sizeof headers);
  Bytes *all[] = {&text,  &text_relocations, &table,           &table_relocations,
                  &names, &constants,        &symbols.symbols, &symbols.strings};
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
    free(all[i]->data);
  }
}
#else
typedef int x86_object_unused;
#endif
