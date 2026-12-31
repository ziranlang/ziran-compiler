/* The object file of a unit: its code, data, symbols and relocations. */
#include "../gpu/shaders/machine_layout.glsl"
#include "machine.h"
#include "plan.h"

/* Numbers of ELF */
enum {
  SHT_PROGBITS = 1,
  SHT_NOBITS = 8,
  SHF_WRITE = 1,
  SHF_ALLOC = 2,
  SHF_EXECINSTR = 4,
  SHF_TLS = 0x400,
  STB_LOCAL = 0,
  STB_GLOBAL = 1,
  STB_WEAK = 2,
  STT_NOTYPE = 0,
  STT_OBJECT = 1,
  STT_FUNC = 2,
  STT_SECTION = 3,
  STT_TLS = 6,
  STV_HIDDEN = 2
};

enum { TEXT, CONSTANTS, POINTERS, DATA, ZEROS, THREAD_DATA, THREAD_ZEROS, SECTIONS };

typedef struct {
  const char *name;
  uint32_t type;
  uint64_t flags;
} Kind;

static const Kind kinds[SECTIONS] = {
    {".text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR},
    {".rodata", SHT_PROGBITS, SHF_ALLOC},
    {".data.rel.ro", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE},
    {".data", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE},
    {".bss", SHT_NOBITS, SHF_ALLOC | SHF_WRITE},
    {".tdata", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE | SHF_TLS},
    {".tbss", SHT_NOBITS, SHF_ALLOC | SHF_WRITE | SHF_TLS},
};

typedef struct {
  const MachineUnit *u;
  size_t size[SECTIONS];
  size_t align[SECTIONS];
  unsigned char *data[SECTIONS];
  uint32_t number[SECTIONS]; /* of the section in the object, or 0 */
  uint64_t *offset;          /* of each symbol of the unit */
  uint32_t *symbol;          /* its number in the object, or 0 */
  ziran_elf_symbol *symbols;
  size_t symbol_count;
  ziran_elf_reloc *relocs;
  size_t reloc_count;
} Object;

static void *room(size_t count, size_t size) {
  void *made = calloc(count + 1, size);
  if (!made) {
    zx_error("out of memory");
  }
  return made;
}

static int section_of(const MachineSymbol *s) {
  switch (s->place) {
  case MD_CODE:
    return TEXT;
  case MD_CONST:
    return s->address_count ? POINTERS : CONSTANTS;
  case MD_DATA:
    return DATA;
  case MD_ZERO:
    return ZEROS;
  case MD_TLS_DATA:
    return THREAD_DATA;
  default:
    return THREAD_ZEROS;
  }
}

/* The symbol of the object for symbol S of the unit, and what to add to it. */
static uint32_t symbol_for(Object *o, uint32_t s, int64_t *addend) {
  const MachineSymbol *from = o->u->symbols + s;
  if (from->place != MD_UNDEFINED && from->place != MD_CODE &&
      from->binding == MB_LOCAL) {
    *addend += (int64_t)o->offset[s];
    return o->number[section_of(from)];
  }
  if (!o->symbol[s]) {
    /* Only what the unit uses of other files. */
    o->symbols[o->symbol_count++] =
        (ziran_elf_symbol){.name = from->name,
                           .bind = from->binding == MB_WEAK ? STB_WEAK : STB_GLOBAL,
                           .type = from->is_thread_local ? STT_TLS : STT_NOTYPE};
    o->symbol[s] = (uint32_t)o->symbol_count;
  }
  return o->symbol[s];
}

static void relocate(Object *o, int section, uint64_t offset, uint32_t type,
                     uint32_t to, int64_t addend) {
  uint32_t symbol = symbol_for(o, to, &addend);
  o->relocs[o->reloc_count++] = (ziran_elf_reloc){.section = o->number[section],
                                                  .symbol = symbol,
                                                  .type = type,
                                                  .offset = offset,
                                                  .addend = addend};
}

void machine_object_file(const MachineUnit *u, const MachineItems *items,
                         MachineCode *code, ziran_elf_object *out) {
  Object o = {.u = u};
  size_t relocations = items->relocation_count;
  o.offset = room(u->symbol_count, sizeof *o.offset);
  o.symbol = room(u->symbol_count, sizeof *o.symbol);
  o.size[TEXT] = code->size;
  o.align[TEXT] = START_BYTES;
  for (size_t k = 0; k < u->symbol_count; k++) {
    const MachineSymbol *s = u->symbols + k;
    if (s->place == MD_UNDEFINED) {
      continue;
    }
    int section = section_of(s);
    if (section == TEXT) {
      o.offset[k] = code->sizes[items->function_item[s->function]];
      continue;
    }
    size_t align = s->alignment ? s->alignment : 1;
    o.align[section] = align > o.align[section] ? align : o.align[section];
    o.offset[k] = o.size[section] = (o.size[section] + align - 1) & ~(align - 1);
    o.size[section] += s->size;
    relocations += s->address_count;
  }
  ziran_elf_section *sections = room(SECTIONS, sizeof *sections);
  uint32_t count = 0;
  o.symbols = room(SECTIONS + u->symbol_count, sizeof *o.symbols);
  o.relocs = room(relocations, sizeof *o.relocs);
  for (int k = 0; k < SECTIONS; k++) {
    if (!o.size[k] && k != TEXT) {
      continue;
    }
    if (k == TEXT) {
      o.data[k] = code->code;
      code->code = NULL;
    } else if (kinds[k].type != SHT_NOBITS) {
      o.data[k] = room(o.size[k], 1);
    }
    sections[count++] = (ziran_elf_section){.name = kinds[k].name,
                                            .data = o.data[k],
                                            .size = o.size[k],
                                            .flags = kinds[k].flags,
                                            .align = o.align[k],
                                            .type = kinds[k].type};
    o.number[k] = count;
    o.symbols[o.symbol_count++] = (ziran_elf_symbol){
        .name = "", .section = count, .bind = STB_LOCAL, .type = STT_SECTION};
  }
  for (size_t k = 0; k < u->symbol_count; k++) {
    const MachineSymbol *s = u->symbols + k;
    if (s->place == MD_UNDEFINED || !s->name) {
      continue;
    }
    int section = section_of(s);
    uint64_t size = s->size;
    if (section == TEXT) {
      size_t next = s->function + (size_t)1;
      size = (next < u->function_count ? code->sizes[items->function_item[next]]
                                       : code->size) -
             o.offset[k];
    }
    o.symbols[o.symbol_count++] =
        (ziran_elf_symbol){.name = s->name,
                           .value = o.offset[k],
                           .size = size,
                           .section = o.number[section],
                           .bind = s->binding == MB_LOCAL  ? STB_LOCAL
                                   : s->binding == MB_WEAK ? STB_WEAK
                                                           : STB_GLOBAL,
                           .type = section == TEXT          ? STT_FUNC
                                   : section >= THREAD_DATA ? STT_TLS
                                                            : STT_OBJECT,
                           .visibility = s->hidden ? STV_HIDDEN : 0};
    o.symbol[k] = (uint32_t)o.symbol_count;
    if (o.data[section] && section != TEXT && s->bytes) {
      memcpy(o.data[section] + o.offset[k], s->bytes, s->size);
    }
  }
  for (size_t k = 0; k < u->symbol_count; k++) {
    const MachineSymbol *s = u->symbols + k;
    if (s->place == MD_UNDEFINED || s->place == MD_CODE) {
      continue;
    }
    int section = section_of(s);
    if (!s->name && o.data[section] && s->bytes) {
      memcpy(o.data[section] + o.offset[k], s->bytes, s->size);
    }
    for (uint32_t n = 0; n < s->address_count; n++) {
      const MachineAddress *a = u->addresses + s->first_address + n;
      relocate(&o, section, o.offset[k] + a->offset, R_64, a->symbol, a->addend);
    }
  }
  for (size_t k = 0; k < items->relocation_count; k++) {
    const MachineRelocation *r = items->relocations + k;
    const uint32_t *place = code->places + RELOCATION_WORDS * k;
    int64_t behind = r->type == R_32S ? 0 : (int64_t)place[1];
    if (r->symbol == V_NONE) {
      o.relocs[o.reloc_count++] = (ziran_elf_reloc){.section = o.number[TEXT],
                                                    .symbol = o.number[TEXT],
                                                    .type = r->type,
                                                    .offset = place[0],
                                                    .addend = code->sizes[r->addend]};
      continue;
    }
    relocate(&o, TEXT, place[0], r->type, r->symbol, r->addend - behind);
  }
  free(o.offset);
  free(o.symbol);
  *out = (ziran_elf_object){.sections = sections,
                            .section_count = count,
                            .symbols = o.symbols,
                            .symbol_count = o.symbol_count,
                            .relocs = o.relocs,
                            .reloc_count = o.reloc_count};
}

void machine_free_object(ziran_elf_object *object) {
  for (size_t k = 0; k < object->section_count; k++) {
    free((void *)object->sections[k].data);
  }
  free((void *)object->sections);
  free((void *)object->symbols);
  free((void *)object->relocs);
  *object = (ziran_elf_object){0};
}
