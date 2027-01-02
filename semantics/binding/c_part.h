/* A trusted, same-compiler prelink of the second C input. The first unit is
 * parsed on every invocation. Check the actual C declarations across that
 * boundary, not their much less specific host-value export descriptors. */
#include "../../frontends/c99/scope_lookup.h"
#include "../../../zx/wire.h"

/* Most registers and instruction counts fit in a byte. Keep the same bounded
 * integer representation as the final image, including for source lines. */
static uint32_t part_integer(LibraryRecord *r, uint32_t value) {
  if (r->reading) {
    size_t n = zx01_read_u32((unsigned char *)r->data + r->at, r->size - r->at, &value);
    if (!n) {
      zx_error("invalid C part operand");
    }
    r->at += n;
  } else {
    unsigned char bytes[5];
    size_t n = zx01_write_u32(bytes, value);
    record_bytes(r, bytes, n);
  }
  return value;
}

static void part_shape(LibraryRecord *r, CType *t, CRecord **parents, unsigned depth) {
  if (depth >= 128 || t->length || t->lengths) {
    zx_error("unsupported variable or deeply nested C part type");
  }
  record_word(r, t->kind);
  record_word(r, t->qualifiers);
  record_word(r, t->is_unsigned);
  if (t->kind == C_ARRAY) {
    record_bytes(r, &t->count, sizeof t->count);
  } else if (t->kind == C_FUNCTION) {
    record_word(r, t->variadic);
    record_word(r, t->param_count);
    for (size_t i = 0; i < t->param_count; i++) {
      part_shape(r, t->params[i], parents, depth + 1);
    }
  } else if (t->kind == C_RECORD) {
    CRecord *rec = t->record;
    for (unsigned i = 0; i < depth; i++) {
      if (parents[i] == rec) {
        record_word(r, i + 1);
        return;
      }
    }
    record_word(r, 0);
    parents[depth] = rec;
    record_name(r, rec->tag && !strncmp(rec->tag, "<anonymous.", 11) ? NULL : rec->tag);
    record_word(r, rec->is_union);
    record_word(r, rec->complete);
    record_bytes(r, &rec->size, sizeof rec->size);
    record_bytes(r, &rec->align, sizeof rec->align);
    for (CMember *m = rec->members; m; m = m->next) {
      record_word(r, 1);
      record_name(r, m->name);
      record_bytes(r, &m->offset, sizeof m->offset);
      record_word(r, m->bit_field);
      record_word(r, m->bit_width);
      record_word(r, m->bit_offset);
      part_shape(r, m->type, parents, depth + 1);
    }
    record_word(r, 0);
    parents[depth] = NULL;
  } else if (t->kind == C_ENUM) {
    record_name(r, t->enumeration->tag);
    record_word(r, t->enumeration->count);
    for (CEnumerator *e = t->enumeration->members; e; e = e->next) {
      record_name(r, e->name);
      record_bytes(r, &e->value, sizeof e->value);
    }
  }
  if (t->kind == C_ARRAY || t->kind == C_POINTER || t->kind == C_FUNCTION) {
    part_shape(r, t->base, parents, depth + 1);
  }
}

static void part_signature(LibraryRecord *r, const char *name, CType *type) {
  char digest[65] = {0}, saved[65];
  if (type) {
    LibraryRecord shape = {0};
    CRecord *parents[128] = {0};
    part_shape(&shape, type, parents, 0);
    compiler_host_sha256(shape.data, shape.at, digest);
    free(shape.data);
  }
  memcpy(saved, digest, sizeof saved);
  record_bytes(r, saved, sizeof saved);
  if (type && memcmp(saved, digest, sizeof saved)) {
    zx_error("incompatible C part declaration of '%s'", name);
  }
}

static CVar *part_symbol(LibraryRecord *r, const char *name) {
  C99 *program = r->program;
  CVar *v = scope_var(program, program->file_scope, name);
  return v && v->storage == 2 ? v : NULL;
}

static void part_headers(LibraryRecord *r) {
  Frontend *f = r->frontend;
  if (!r->reading && !f->include_inputs) {
    zx_error("cannot track C part headers");
  }
  SourceOverlay *h = r->reading ? NULL : *f->include_inputs;
  while (record_word(r, h != NULL)) {
    const char *path = record_name(r, h ? h->path : NULL);
    size_t length = h ? h->length : 0;
    const char *data = h ? h->text : frontend_read_source(f, path, &length);
    char digest[65];
    compiler_host_sha256(data, length, digest);
    if (strcmp(record_name(r, digest), digest)) {
      zx_error("changed C part header %s", path);
    }
    if (h) {
      h = h->next;
    }
  }
}

/* An address in another unit uses its base accessor and a constant byte
 * offset. Program-owned data must therefore retain its original position. */
static void part_data(LibraryRecord *r, C99 *library) {
  CVar *v = r->reading ? NULL : library->file_scope->vars;
  for (; v; v = v->next) {
    if (v->storage != 2 || v->type->kind == C_FUNCTION || !v->definition) {
      continue;
    }
    CVar *owner = v->definition;
    record_word(r, 1);
    record_name(r, v->name);
    record_word(r, owner->unit == library);
    record_word(r, owner->slot);
    record_word(r, owner->init != NULL);
    /* link_data already checked this pair for C compatibility. The program
     * may only see a forward declaration of a struct behind a pointer (for
     * example FILE's filesystem state). Check its own view on later edits. */
    CVar *declaration = part_symbol(r, v->name);
    part_signature(r, v->name, declaration ? declaration->type : v->type);
  }
  while (record_word(r, 0)) {
    char *name = record_name(r, NULL);
    int local = record_word(r, 0);
    int slot = (int)record_word(r, 0);
    int initialized = record_word(r, 0);
    CVar *decl = part_symbol(r, name);
    part_signature(r, name, decl ? decl->type : NULL);
    if (!local) {
      if (!decl || !decl->defined) {
        zx_error("missing program definition of '%s'", name);
      }
      LibraryName *item = source_alloc(&r->frontend->arena, sizeof *item);
      item->name = name;
      item->offset = slot;
      item->next = r->imports_data;
      r->imports_data = item;
    } else if (decl) {
      if (decl->init) {
        zx_error("changed C part ownership of '%s'", name);
      }
      CVar *var = source_alloc(&r->frontend->arena, sizeof *var);
      *var = (CVar){.name = name,
                    .type = decl->type,
                    .unit = library,
                    .slot = slot,
                    .defined = 1,
                    .tentative = !initialized,
                    .is_global = 1,
                    .storage = 2,
                    .next = library->file_scope->vars};
      library->file_scope->vars = var;
    }
  }
}

/* Both direct calls and function pointers can cross back into the program.
 * Its function numbers and closure slots change when another body is added. */
static void part_callback(LibraryRecord *r, uint32_t *target, int closure) {
  CFn *fn = NULL;
  if (!r->reading) {
    for (fn = r->program->functions; fn; fn = fn->next) {
      if (fn->defined && !fn->is_static &&
          *target == (closure ? (uint32_t)fn->slot : fn->typed_index)) {
        break;
      }
    }
    if (!fn) {
      zx_error("unsupported external C part reference %u", *target);
    }
  }
  const char *name = record_name(r, fn ? fn->name : NULL);
  if (r->reading) {
    CVar *v = part_symbol(r, name);
    fn = v ? v->function : NULL;
    if (!fn || !fn->defined || fn->is_static) {
      zx_error("missing C part callback '%s'", name);
    }
    *target = closure ? (uint32_t)fn->slot : fn->typed_index;
  }
  part_signature(r, name, fn->type);
  if (record_word(r, fn->number_entry) != fn->number_entry) {
    zx_error("changed C part calling convention for '%s'", name);
  }
}
