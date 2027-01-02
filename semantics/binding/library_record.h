/* Private, same-compiler prelink records. The explicit test directories are
 * trusted inputs from a single build, never searched as a persistent cache.
 * Discovery restores declarations, prepare reserves numbers, and lower interns
 * strings in program order. No package or ZX reader goes through this path. */
#ifdef ZIRAN_HOST_SHA256
void compiler_host_sha256(const char *data, size_t length, char digest[65]);
#else
#include "../../../zx/sha256.h"
#define compiler_host_sha256 zx_sha256_hex
#endif
#include "../../core/library_records.h"

typedef struct LibraryName {
  struct LibraryName *next;
  char *name;
  uint32_t offset, typed_offset, slot, number_entry;
  CType *type;
} LibraryName;

typedef struct LibraryImport {
  struct LibraryImport *next;
  uint32_t original;
  SourceModule *target;
} LibraryImport;

struct LibraryRecord {
  Frontend *frontend;
  char *data;
  size_t size, at;
  int reading;
  uint32_t original, base, count, module;
  LibraryName *names, *tentative, *imports_data;
  C99 *program;
  uint32_t initializer;
  uint32_t json_module;
  LibraryImport *imports;
  int uses_value_api;
};
typedef struct LibraryRecord LibraryRecord;

static void record_bytes(LibraryRecord *r, void *data, size_t n) {
  if (!n) {
    return;
  }
  if (n > UINT32_MAX || r->at > UINT32_MAX - n || r->at + n > SIZE_MAX - 4096) {
    zx_error("library record too large");
  }
  if (r->reading) {
    if (n > r->size - r->at) {
      zx_error("short library record");
    }
    memcpy(data, r->data + r->at, n);
  } else {
    if (r->at + n > r->size) {
      r->size = r->at + n + 4096;
      r->data = grow(r->data, r->size, 1);
    }
    memcpy(r->data + r->at, data, n);
  }
  r->at += n;
}

static uint32_t record_word(LibraryRecord *r, uint32_t value) {
  record_bytes(r, &value, sizeof value);
  return value;
}

static char *record_name(LibraryRecord *r, const char *name) {
  uint32_t n = record_word(r, name ? strlen(name) : 0);
  char *text =
      r->reading ? source_alloc(&r->frontend->arena, (size_t)n + 1) : (char *)name;
  record_bytes(r, text, n);
  return text;
}

#include "c_part.h"

/* These SDK helpers live outside packages. Their public module IDs are
 * entry-relative, but the prelink identity must survive a different entry. */
static const char *library_id(Frontend *f, const char *path) {
  if (f->compiler_root && *f->compiler_root) {
    size_t n = strlen(f->compiler_root);
    if (!strncmp(path, f->compiler_root, n) && path[n] == '/') {
      for (size_t i = 0; library_variants[i].id; i++) {
        if (!strcmp(path + n, library_variants[i].id)) {
          return path + n;
        }
      }
    }
  }
  return module_id(f, path);
}

static const char *record_path(Frontend *f, SourceModule *m, const char *option) {
  ModuleEntry *entry = (ModuleEntry *)m;
  if (entry->part_read || entry->part_write) {
    return !strcmp(option, "ZIRAN_PRELINK_READ") ? entry->part_read : entry->part_write;
  }
  const char *dir = getenv(option);
#ifdef ZIRAN_WITHOUT_C99
  if ((!dir || !*dir) && f->compiler_root && !strcmp(option, "ZIRAN_PRELINK_READ")) {
    dir = package_path(&f->arena, f->compiler_root, "build/library-records");
  }
#endif
  if (!dir || !*dir || !m->next || f->package_entry || f->module_lines || f->overlays ||
      (f->c_defines && *f->c_defines)) {
    return NULL;
  }
  const char *id = library_id(f, m->path);
  const char *variant = NULL;
  if (!strncmp(id, PACKAGE_ID, sizeof(PACKAGE_ID) - 1)) {
    SourceModule *entry = m;
    while (entry->next) {
      entry = entry->next;
    }
    if (entry->language && entry->language->record_prefix) {
      variant = entry->language->record_prefix(id + sizeof(PACKAGE_ID) - 1);
      if (variant && entry->language->record_layout) {
        const char *first = id, *second = NULL;
        for (SourceModule *prior = m->next; prior; prior = prior->next) {
          if (prior->c99 || ((ModuleEntry *)prior)->library) {
            second = first;
            first = library_id(f, prior->path);
          }
        }
        if (!strncmp(first, PACKAGE_ID, sizeof(PACKAGE_ID) - 1)) {
          const size_t n = sizeof(PACKAGE_ID) - 1;
          const char *layout = entry->language->record_layout(
              first + n, second && !strncmp(second, PACKAGE_ID, n) ? second + n : NULL);
          if (layout) {
            variant = layout;
          }
        }
      }
    }
  }
  for (size_t i = 0; !variant && library_variants[i].id; i++) {
    if (strcmp(id, library_variants[i].id)) {
      continue;
    }
    const char *required = library_variants[i].prior;
    SourceModule *prior = m->next;
    while (required && prior && strcmp(library_id(f, prior->path), required)) {
      prior = prior->next;
    }
    /* Modules are prepended. An older string-number unit already owns the
     * tentative globals even when object.c also precedes this consumer. */
    if (prior && required &&
        !strcmp(required, PACKAGE_ID "ziran/javascript/object.c")) {
      for (SourceModule *older = prior->next; older; older = older->next) {
        if (!strcmp(library_id(f, older->path),
                    PACKAGE_ID "ziran/javascript/string-number.c")) {
          prior = NULL;
          break;
        }
      }
    }
    if (!required || prior) {
      variant = library_variants[i].prefix;
      break;
    }
  }
  if (!variant) {
    return NULL;
  }
  const char *leaf = strrchr(m->path, '/') + 1;
  if (f->console_without_json && !strcmp(leaf, "console.c")) {
    leaf = "console-no-json.c";
  }
  char *path =
      source_alloc(&f->arena, strlen(dir) + strlen(variant) + strlen(leaf) + 7);
  sprintf(path, "%s/%s%s.zlib", dir, variant, leaf);
  return path;
}

/* frontend_import prepends each edge. Replay in original discovery order
 * because the first translation unit owns shared tentative definitions. */
static void library_imports(LibraryRecord *r, SourceModule *m) {
  Frontend *f = r->frontend;
  uint32_t n = 0;
  for (ModuleImport *edge = m->c99_imports; edge; edge = edge->next) {
    n++;
  }
  n = record_word(r, n);
  SourceModule **ordered = source_alloc(&f->arena, (n + 1) * sizeof *ordered);
  uint32_t at = n;
  for (ModuleImport *edge = m->c99_imports; edge; edge = edge->next) {
    ordered[--at] = edge->target;
  }
  for (uint32_t i = 0; i < n; i++) {
    SourceModule *target = ordered[i];
    LibraryImport *item = source_alloc(&f->arena, sizeof *item);
    item->original = record_word(r, target ? (uint32_t)target->index : 0);
    const char *leaf = record_name(r, target ? strrchr(target->path, '/') + 1 : NULL);
    const char *id = record_name(r, target ? module_id(f, target->path) : NULL);
    if (r->reading) {
      const char *request;
      const char *from = module_id(f, m->path);
      const char *slash = strrchr(id, '/');
      if (slash && !strncmp(id, PACKAGE_ID, sizeof(PACKAGE_ID) - 1) &&
          strncmp(from, id, (size_t)(slash + 1 - id))) {
        request = id + sizeof(PACKAGE_ID) - 1;
      } else {
        char *relative = source_alloc(&f->arena, strlen(leaf) + 3);
        sprintf(relative, "./%s", leaf);
        request = relative;
      }
      target = frontend_import(f, m, request);
      if (strcmp(module_id(f, target->path), id)) {
        zx_error("different library import %s", leaf);
      }
    }
    item->target = target;
    item->next = r->imports;
    r->imports = item;
  }
}

/* Inferred exports include records, arrays and function signatures. */
static Type *library_type(LibraryRecord *r, Type *type, unsigned depth) {
  if (depth > 16 || (type && type->syntax)) {
    zx_error("unsupported library type at depth %u", depth);
  }
  uint32_t kind = record_word(r, type ? type->kind : 0);
  if (r->reading) {
    type = frontend_primitive(r->frontend, kind);
  }
  type->takes_arguments = record_word(r, type->takes_arguments);
  type->arity = record_word(r, type->arity);
  type->required = record_word(r, type->required);
  if (r->reading && type->arity) {
    type->parameters =
        source_alloc(&r->frontend->arena, type->arity * sizeof *type->parameters);
  }
  for (size_t i = 0; i < type->arity; i++) {
    type->parameters[i] = library_type(r, type->parameters[i], depth + 1);
  }
  if (record_word(r, type->element != NULL)) {
    type->element = library_type(r, type->element, depth + 1);
  }
  if (record_word(r, type->result != NULL)) {
    type->result = library_type(r, type->result, depth + 1);
  }
  Symbol **field = &type->properties;
  while (record_word(r, *field != NULL)) {
    if (r->reading) {
      *field = source_alloc(&r->frontend->arena, sizeof **field);
    }
    (*field)->name = record_name(r, (*field)->name);
    (*field)->type = library_type(r, (*field)->type, depth + 1);
    field = &(*field)->next;
  }
  return type;
}

static Type *library_declared_type(SourceModule *types, const char *name) {
  if (!types) {
    return NULL;
  }
  Symbol *s = frontend_find(types->scope, name, 0);
  if (s && s->scope != types->scope) {
    s = NULL;
  }
  if (!s && types->scope->queries) {
    s = frontend_find(types->scope->queries, name, 0);
  }
  return s ? s->type : NULL;
}

static void library_declarations(LibraryRecord *r, SourceModule *m) {
  Frontend *f = r->frontend;
  C99 *c = m->c99;
  char source_digest[65];
  compiler_host_sha256(m->source.text, m->source.length, source_digest);
  uint32_t magic = r->program ? 0x5a435002 : 0x5a4c5206;
  if (record_word(r, magic) != magic ||
      strcmp(record_name(r, source_digest), source_digest) ||
      strcmp(record_name(r, strrchr(m->path, '/') + 1), strrchr(m->path, '/') + 1) ||
      strcmp(record_name(r, library_id(f, m->path)), library_id(f, m->path))) {
    zx_error("different library identity");
  }
  if (r->program) {
    part_headers(r);
    if (r->program->follows_jumps || (c && c->follows_jumps)) {
      zx_error("C part does not support nonlocal jumps");
    }
  }
  library_imports(r, m);
  r->json_module = record_word(
      r, m->javascript_json ? (uint32_t)m->javascript_json->index : UINT32_MAX);
  if (r->reading && r->json_module != UINT32_MAX) {
    m->required_libraries[LIBRARY_JSON] = 1;
    require_javascript_library(f, m, f->builtins, &m->javascript_json,
                               "javascript/json");
  }
  /* Restore the unbound declaration tree alongside inferred exports. */
  SourceModule *types = NULL;
  DeclarationBytes *saved = &((ModuleEntry *)m)->saved_declarations;
  if (record_word(r, saved->length != 0)) {
    char *path = source_alloc(&f->arena, strlen(m->path) + sizeof "#types");
    sprintf(path, "%s#types", m->path);
    if (c) {
      for (types = f->modules; types && strcmp(types->path, path);
           types = types->next) {
      }
      if (!types) {
        zx_error("missing library declarations for %s", m->path);
      }
      /* declared_types interns public names during discovery, before
       * appending the synthetic module and before any function lowering. */
      for (CExport *e = c->declared_public ? c->exports : NULL; e; e = e->next) {
        if (library_declared_type(types, e->name)) {
          record_name(r, e->name);
        }
      }
      record_name(r, "");
      record_word(r, (uint32_t)saved->length);
      record_bytes(r, saved->data, saved->length);
      free(saved->data);
      *saved = (DeclarationBytes){0};
    } else {
      const char *name;
      while (*(name = record_name(r, NULL))) {
        frontend_name(f, name);
      }
      uint32_t size = record_word(r, 0);
      if (size > r->size - r->at) {
        zx_error("short library declarations");
      }
      Source *source = source_alloc(&f->arena, sizeof *source);
      *source = (Source){path, "", 0, &f->arena};
      const unsigned char *data = (const unsigned char *)r->data + r->at;
      DeclarationReader reader = {data, data + size, source};
      Node *tree = declaration_read(&reader, 0);
      if (reader.at != reader.end || tree->kind != N_BLOCK || tree->next) {
        zx_error("invalid library declarations");
      }
      r->at += size;
      ((ModuleEntry *)m)->declarations = tree;
      types = load_sources(f, path, f->builtins, 0, "", NULL, 0, NULL, tree);
      frontend_check(f, types);
      m->scope->parent = types->scope;
    }
  }
  r->uses_value_api = record_word(r, c ? c->uses_value_api : 0);
  r->module = record_word(r, m->index);
  r->original = record_word(r, c ? c->function_base : 0);
  r->count = record_word(r, r->count);
  r->initializer = record_word(r, c ? c->function_count : 0);
  if (c) {
    for (CVar *v = r->program ? NULL : c->file_scope->vars; v; v = v->next) {
      if (v->storage != 2 || !v->defined || v->type->kind == C_FUNCTION) {
        continue;
      }
      if (!v->tentative || v->init) {
        zx_error("unsupported shared definition");
      }
      record_word(r, 1);
      record_name(r, v->name);
      record_word(r, v->slot);
    }
    record_word(r, 0);
    for (CFn *fn = c->functions; fn; fn = fn->next) {
      if (!fn->defined) {
        continue;
      }
      record_word(r, 1);
      record_name(r, fn->name);
      record_word(r, fn->index - r->original);
      if (r->program && record_word(r, !fn->is_static)) {
        part_signature(r, fn->name, fn->type);
        record_word(r, fn->typed_index - r->original);
        record_word(r, fn->slot);
        record_word(r, fn->number_entry);
      }
    }
    record_word(r, 0);
  } else {
    while (record_word(r, 0)) {
      LibraryName *item = source_alloc(&f->arena, sizeof *item);
      item->name = record_name(r, NULL);
      item->offset = record_word(r, 0);
      item->next = r->tentative;
      r->tentative = item;
    }
    LibraryName **tail = &r->names;
    while (record_word(r, 0)) {
      LibraryName *item = *tail = source_alloc(&f->arena, sizeof *item);
      item->name = record_name(r, NULL);
      item->offset = record_word(r, 0);
      if (r->program && record_word(r, 0)) {
        CVar *decl = part_symbol(r, item->name);
        if (decl && decl->function && decl->function->defined) {
          zx_error("duplicate C part definition of '%s'", item->name);
        }
        item->type = decl ? decl->type : NULL;
        part_signature(r, item->name, item->type);
        item->typed_offset = record_word(r, 0);
        item->slot = record_word(r, 0);
        item->number_entry = record_word(r, 0);
      }
      if (item->offset >= r->count) {
        zx_error("invalid library function");
      }
      tail = &item->next;
    }
  }
  ZxModule *z = c ? &f->runtime->program.modules[m->index] : NULL;
  uint32_t count = record_word(r, z ? z->export_count : 0);
  for (uint32_t i = 0; i < count; i++) {
    if (z) {
      /* frontend_declare prepends symbols. Undo frontend_exports traversal
       * so namespace imports observe the original declaration order. */
      ZxExport *e = &z->exports[c->exports ? count - 1 - i : i];
      char *name = zx_to_utf8(f->runtime, f->runtime->program.strings[e->name]);
      Type *t = frontend_find(m->scope, name, 0)->type;
      record_name(r, name);
      if (record_word(r, library_declared_type(types, name) != NULL)) {
        record_word(r, t->takes_arguments);
      } else {
        library_type(r, t, 0);
      }
      record_word(r, e->slot);
      free(name);
    } else {
      Node *n = source_node(&m->source, N_NAME, 0);
      n->text = record_name(r, NULL);
      n->flags = F_EXPORT;
      Symbol *s = frontend_declare(f, m->scope, n->text, n, 0);
      s->module = m;
      if (record_word(r, 0)) {
        Type *declared = library_declared_type(types, n->text);
        if (!declared) {
          zx_error("missing declared library export %s", n->text);
        }
        s->type = source_alloc(&f->arena, sizeof *s->type);
        *s->type = *declared;
        s->type->takes_arguments = record_word(r, 0);
      } else {
        s->type = library_type(r, NULL, 0);
      }
      s->slot = record_word(r, 0);
    }
  }
}

static int read_library(Frontend *f, SourceModule *m) {
  const char *path = record_path(f, m, "ZIRAN_PRELINK_READ");
  if (!path) {
    return 0;
  }
  CompilerProfile phase;
  compiler_profile_enter(&phase, "library.read", m->path);
  LibraryRecord *r = ((ModuleEntry *)m)->library = source_alloc(&f->arena, sizeof *r);
  r->frontend = f;
  r->reading = 1;
  r->program = ((ModuleEntry *)m)->part_read ? m->next->c99 : NULL;
  CompilerProfile io;
  compiler_profile_enter(&io, "library.input", m->path);
  r->data = frontend_read_source(f, path, &r->size);
  compiler_profile_leave(&io);
  char digest[65];
  if (r->size < sizeof digest) {
    zx_error("short library record");
  }
  r->size -= sizeof digest;
  compiler_profile_enter(&io, "library.digest", m->path);
  compiler_host_sha256(r->data, r->size, digest);
  compiler_profile_leave(&io);
  if (memcmp(digest, r->data + r->size, sizeof digest)) {
    zx_error("damaged library record");
  }
  library_declarations(r, m);
  /* Keep this unit in the C linker's shared static and jump state. Only
   * local lookup needs its definitions, never the parser or their bodies. */
  C99 *unit = m->c99 = source_alloc(&f->arena, sizeof *unit);
  unit->frontend = f;
  unit->module = m;
  unit->uses_value_api = r->uses_value_api;
  unit->file_scope = source_alloc(&f->arena, sizeof *unit->file_scope);
  if (r->program) {
    part_data(r, unit);
  }
  append_module(f, m);
  m->state = 2;
  f->import_cache->has_records = 1;
  compiler_profile_count("library.records.read", 1);
  compiler_profile_leave(&phase);
  return 1;
}

/* Tentative definitions from the C headers share storage in the first
 * translation unit. Use the matching declaration of a source consumer so
 * its layout and static accessor agree with an all-source link. */
static void library_statics(Frontend *f, SourceModule *m) {
  C99 *unit = m->c99;
  for (SourceModule *other = f->modules; other; other = other->next) {
    LibraryRecord *r = other->c99 ? ((ModuleEntry *)other)->library : NULL;
    if (!r || other->index >= m->index) {
      continue;
    }
    C99 *owner = other->c99;
    for (CVar *v = unit->file_scope->vars; v; v = v->next) {
      if (v->storage != 2 || v->type->kind == C_FUNCTION) {
        continue;
      }
      for (LibraryName **at = &r->tentative; *at; at = &(*at)->next) {
        LibraryName *item = *at;
        if (strcmp(item->name, v->name)) {
          continue;
        }
        *at = item->next;
        CVar *var = source_alloc(&f->arena, sizeof *var);
        *var = (CVar){.name = item->name,
                      .type = v->type,
                      .unit = owner,
                      .slot = (int)item->offset,
                      .defined = 1,
                      .tentative = 1,
                      .is_global = 1,
                      .storage = 2,
                      .next = owner->file_scope->vars};
        owner->file_scope->vars = var;
        break;
      }
    }
  }
}

static void prepare_library(Frontend *f, SourceModule *m, int early) {
  ZxProgram *p = &f->runtime->program;
  LibraryRecord *r = ((ModuleEntry *)m)->library;
  if (!r) {
    uint32_t before = p->function_count;
    if (f->import_cache->has_records) {
      library_statics(f, m);
    }
    c99_prepare(m->c99, early);
    /* C numbers its own slots from zero. The object for import() comes after them. */
    if (m->dynamic_target) {
      m->namespace_slot = ((C99 *)m->c99)->reserved_slots++;
    }
    ((ModuleEntry *)m)->reserved = p->function_count - before;
    return;
  }
  r->base = p->function_count;
  C99 *unit = m->c99;
  unit->function_base = r->base;
  unit->function_count = r->initializer;
  p->modules[m->index].init = r->base + r->initializer;
  /* Flow checking can query the empty local table before reservation. */
  unit->local_functions = NULL;
  CFn **tail = &unit->functions;
  for (LibraryName *name = r->names; name; name = name->next) {
    CFn *fn = *tail = source_alloc(&f->arena, sizeof *fn);
    fn->name = name->name;
    fn->is_static = fn->defined = 1;
    fn->index = r->base + name->offset;
    if (name->type) {
      fn->is_static = 0;
      fn->type = name->type;
      fn->typed = fn->needs_closure = 1;
      fn->typed_index = r->base + name->typed_offset;
      fn->slot = name->slot;
      fn->file = m->path;
      fn->line = 1;
      fn->number_entry = name->number_entry;
    }
    tail = &fn->next;
  }
  for (LibraryName *name = r->names; name; name = name->next) {
    if (c99_function_index(unit, name->name) != (int)(r->base + name->offset)) {
      zx_error("lost library function %s", name->name);
    }
    compiler_profile_count("library.functions.restored", 1);
  }
  p->function_count += r->count;
  p->functions = grow(p->functions, p->function_count, sizeof *p->functions);
  memset(p->functions + r->base, 0, r->count * sizeof *p->functions);
}

static uint32_t library_index(LibraryRecord *r, uint32_t index) {
  if (index - r->original >= r->count) {
    zx_error("external library function %u in %u + %u", index, r->original, r->count);
  }
  return index - r->original + r->base;
}

/* A reference to a tentative global calls its owner's static base accessor,
 * the function immediately following that unit's initializer. Its absolute
 * index is different when other libraries precede this one. */
static void library_call(LibraryRecord *r, uint32_t *target) {
  if (*target - r->original < r->count) {
    if (r->reading) {
      *target = library_index(r, *target);
    }
    return;
  }
  Frontend *f = r->frontend;
  if (r->program) {
    uint32_t accessor = r->program->function_base + r->program->function_count + 1;
    if (record_word(r, *target == accessor)) {
      *target = accessor;
    } else {
      part_callback(r, target, 0);
    }
    return;
  }
  const char *id = r->reading ? record_name(r, NULL) : NULL;
  for (SourceModule *owner = f->modules; owner; owner = owner->next) {
    if (!owner->c99 || owner->index < 0) {
      continue;
    }
    uint32_t accessor = f->runtime->program.modules[owner->index].init + 1;
    if (r->reading) {
      if (!strcmp(id, library_id(f, owner->path))) {
        *target = accessor;
        return;
      }
    } else if (*target == accessor) {
      record_name(r, library_id(f, owner->path));
      return;
    }
  }
  zx_error("unresolved library static accessor");
}

static void library_function(LibraryRecord *r, SourceModule *m, ZxFunction *fn,
                             uint32_t *strings, uint32_t count) {
  fn->name = record_word(r, fn->name);
  if (r->reading) {
    fn->module = m->index;
    fn->name = zx_link_string_id(strings, count, fn->name, 1);
  }
  fn->arity = record_word(r, fn->arity);
  fn->captures = record_word(r, fn->captures);
  fn->locals = record_word(r, fn->locals);
  fn->registers = record_word(r, fn->registers);
  fn->length = record_word(r, fn->length);
  fn->source_line = record_word(r, fn->source_line);
  fn->result = record_word(r, fn->result);
  if (fn->decoded || fn->debug_info || fn->debug_scope || fn->native || fn->body) {
    zx_error("unsupported library body");
  }
  if (r->reading) {
    fn->parameters = grow(NULL, fn->arity + 1, sizeof *fn->parameters);
    if (!r->program) {
      fn->code = grow(NULL, fn->length + 1, sizeof *fn->code);
    }
  }
  record_bytes(r, fn->parameters, fn->arity);
  if (record_word(r, fn->signature != NULL)) {
    if (r->reading) {
      fn->signature = grow(NULL, fn->arity + 1, 1);
    }
    record_bytes(r, fn->signature, fn->arity + 1);
  }
  if (record_word(r, fn->types != NULL)) {
    size_t n = (size_t)fn->arity + 1 + fn->length;
    if (r->reading) {
      fn->types = grow(NULL, n, 1);
    }
    record_bytes(r, fn->types, n);
  }
  if (record_word(r, fn->code_lines != NULL)) {
    if (r->reading) {
      fn->code_lines = grow(NULL, fn->length, sizeof *fn->code_lines);
    }
    if (r->program) {
      uint32_t line = 0;
      for (uint32_t j = 0; j < fn->length; j++) {
        line ^= part_integer(r, r->reading ? 0 : line ^ fn->code_lines[j]);
        fn->code_lines[j] = line;
      }
    } else {
      record_bytes(r, fn->code_lines, fn->length * sizeof *fn->code_lines);
    }
  }
  uint32_t *args = NULL, remaining = 0;
  if (r->program) {
    if (!r->reading) {
      for (uint32_t j = 0; j < fn->length; j++) {
        remaining += fn->code[j].count;
      }
    }
    remaining = record_word(r, remaining);
    if (r->reading) {
      size_t bytes =
          (size_t)fn->length * sizeof *fn->code + (size_t)remaining * sizeof *args;
      fn->code = grow(NULL, bytes + 1, 1);
      fn->packed_operands = 1;
      args = (uint32_t *)(fn->code + fn->length);
    }
  }
  for (uint32_t j = 0; j < fn->length; j++) {
    ZxInstruction *op = fn->code + j;
    if (r->reading) {
      *op = (ZxInstruction){0};
    }
    if (r->program) {
      op->op = part_integer(r, op->op);
      op->count = part_integer(r, op->count);
      if (op->count > remaining) {
        zx_error("invalid C part operand count");
      }
      remaining -= op->count;
      if (r->reading) {
        op->args = args;
        args += op->count;
      }
      for (uint32_t k = 0; k < op->count; k++) {
        op->args[k] = part_integer(r, r->reading ? 0 : op->args[k]);
      }
    } else {
      op->op = record_word(r, op->op);
      op->count = record_word(r, op->count);
      if (r->reading && op->count) {
        op->args = grow(NULL, op->count, sizeof *op->args);
      }
      record_bytes(r, op->args, op->count * sizeof *op->args);
    }
    if (op->op == ZX_OP_RESOURCE) {
      zx_error("unsupported library resource");
    }
    uint32_t *target = zx_function_operand(op->op, op->args, op->count);
    if (target) {
      library_call(r, target);
    }
    if (r->program && (op->op == ZX_OP_GLOBAL_GET || op->op == ZX_OP_GLOBAL_SET)) {
      uint32_t *index = op->args + (op->op == ZX_OP_GLOBAL_GET);
      if (*index != r->module) {
        if (op->op != ZX_OP_GLOBAL_GET ||
            *index != (uint32_t)r->program->module->index) {
          zx_error("unsupported external C part slot");
        }
        part_callback(r, index + 1, 1);
        continue;
      }
    }
    if (!r->reading) {
      continue;
    }
    frontend_link_strings(*op, strings, count, 1);
    if (op->op == ZX_OP_GLOBAL_GET || op->op == ZX_OP_GLOBAL_SET) {
      uint32_t *index = op->args + (op->op == ZX_OP_GLOBAL_GET);
      LibraryImport *item = r->imports;
      while (item && *index != item->original) {
        item = item->next;
      }
      if (item) {
        *index = item->target->index;
        continue;
      }
      if (m->javascript_json && *index == r->json_module) {
        *index = m->javascript_json->index;
        continue;
      }
      if (*index != r->module) {
        zx_error("external library slot");
      }
      *index = m->index;
    }
  }
}

static void library_body(LibraryRecord *r, SourceModule *m) {
  for (LibraryName *item = r->imports_data; item; item = item->next) {
    CVar *v = part_symbol(r, item->name);
    if (v->definition != v || (uint32_t)v->slot != item->offset) {
      zx_error("changed program storage for '%s'", item->name);
    }
  }
  Frontend *f = r->frontend;
  ZxProgram *p = &f->runtime->program;
  ZxModule *z = p->modules + m->index;
  uint32_t count = record_word(r, p->string_count);
  uint32_t *strings = source_alloc(&f->arena, count * sizeof *strings);
  /* Interleave first hits in the old pool with newly appended strings.
   * The consumer can have a completely different set of prior hits. */
  struct LibraryStrings *log = f->string_pool->recording;
  uint32_t added = record_word(r, log ? count - log->before + log->used : 0);
  uint32_t next = log ? log->before : 0, hit = 0;
  for (uint32_t k = 0; k < added; k++) {
    uint32_t i = 0;
    if (log) {
      i = hit < log->used && log->position[log->order[hit]] == next ? log->order[hit++]
                                                                    : next++;
    }
    i = record_word(r, i);
    if (i >= count) {
      zx_error("invalid library string");
    }
    ZxHeap *text = r->reading ? NULL : p->strings[i].heap;
    uint32_t n = record_word(r, text ? text->length : 0);
    uint16_t *units =
        text ? text->text : source_alloc(&f->arena, (size_t)n * sizeof *units + 2);
    record_bytes(r, units, n * sizeof *units);
    if (r->reading) {
      strings[i] = frontend_units(f, units, n);
    }
  }
  z->init = record_word(r, z->init);
  if (r->reading) {
    z->init = library_index(r, z->init);
  }
  z->slots = record_word(r, z->slots);
  if (r->reading) {
    z->types = grow(NULL, z->slots, 1);
  }
  record_bytes(r, z->types, z->slots);
  if (r->reading && m->dynamic_target) {
    m->namespace_slot = z->slots++;
    z->types = grow(z->types, z->slots, 1);
    z->types[m->namespace_slot] = 0;
  }
  z->export_count = record_word(r, z->export_count);
  if (r->reading) {
    z->exports = grow(NULL, z->export_count, sizeof *z->exports);
  }
  for (uint32_t i = 0; i < z->export_count; i++) {
    ZxExport *e = z->exports + i;
    if (r->reading) {
      *e = (ZxExport){0};
    }
    e->name = record_word(r, e->name);
    if (r->reading) {
      e->name = zx_link_string_id(strings, count, e->name, 1);
    }
    e->slot = record_word(r, e->slot);
    e->type = record_word(r, e->type);
    e->descriptor = record_word(r, e->descriptor);
  }
  for (uint32_t i = 0; i < r->count; i++) {
    library_function(r, m, p->functions + r->base + i, strings, count);
  }
  SourceInitializer **tail = &m->initializers;
  while (record_word(r, *tail != NULL)) {
    if (r->reading) {
      *tail = source_alloc(&f->arena, sizeof **tail);
    }
    SourceInitializer *s = *tail;
    s->function = record_word(r, s->function);
    s->first = record_word(r, s->first);
    s->end = record_word(r, s->end);
    s->slot = record_word(r, s->slot);
    s->demanded_function = record_word(r, s->demanded_function);
    s->regexp_parts = record_word(r, s->regexp_parts);
    s->method = record_word(r, s->method);
    if (r->reading) {
      compiler_profile_count("library.initializers.restored", 1);
      s->function = library_index(r, s->function);
      if (s->slot == UINT32_MAX && s->demanded_function != UINT32_MAX) {
        s->demanded_function = library_index(r, s->demanded_function);
      }
    }
    tail = &s->next;
  }
#ifdef ZIRAN_NATIVE
  if (r->program) {
    compiler_c_part = (CPartCode){.program = p,
                                  .base = r->base,
                                  .count = r->count,
                                  .init = z->init,
                                  .reading = r->reading};
    if (r->reading) {
      CompilerImage *code = &compiler_c_part.code;
      code->length = record_word(r, 0);
      code->data = grow(NULL, code->length, 1);
      record_bytes(r, code->data, code->length);
    }
  }
#endif
  if (r->reading && r->at != r->size) {
    zx_error("trailing library data");
  }
}

#ifndef ZIRAN_COMPILER_ZX
static void start_recording(Frontend *f, struct LibraryStrings *log) {
  uint32_t before = f->runtime->program.string_count;
  *log = (struct LibraryStrings){
      .before = before,
      .order = source_alloc(&f->arena, before * sizeof(uint32_t)),
      .position = source_alloc(&f->arena, before * sizeof(uint32_t))};
  f->string_pool->recording = log;
}

static void publish_record(LibraryRecord r, const char *path) {
  char digest[65];
  compiler_host_sha256(r.data, r.at, digest);
  record_bytes(&r, digest, sizeof digest);
  char *temp = grow(NULL, strlen(path) + 8, 1);
  sprintf(temp, "%s.XXXXXX", path);
  FILE *out = host_temp_file(temp);
  if (!out) {
    zx_error("cannot create library record %s", path);
  }
  int failed = fwrite(r.data, 1, r.at, out) != r.at;
  free(r.data);
  if (fclose(out) || failed || host_rename(temp, path)) {
    host_unlink(temp);
    zx_error("cannot publish library record %s", path);
  }
  free(temp);
}

#ifdef ZIRAN_NATIVE
static LibraryRecord pending_part;

void publish_c_part(void) {
  CPartCode *part = &compiler_c_part;
  if (!part->reading) {
    record_word(&pending_part, part->code.length);
    record_bytes(&pending_part, part->code.data, part->code.length);
    publish_record(pending_part, getenv("ZIRAN_C_PART_WRITE"));
    pending_part = (LibraryRecord){0};
  }
  free(part->original);
  free(part->code.data);
  *part = (CPartCode){0};
}
#endif

static void save_recording(Frontend *f, SourceModule *m, const char *path) {
  LibraryRecord r = {.frontend = f,
                     .base = ((C99 *)m->c99)->function_base,
                     .count = ((ModuleEntry *)m)->reserved};
  r.program = ((ModuleEntry *)m)->part_write ? m->next->c99 : NULL;
  library_declarations(&r, m);
  if (r.program) {
    part_data(&r, m->c99);
  }
  library_body(&r, m);
  f->string_pool->recording = NULL;
#ifdef ZIRAN_NATIVE
  if (r.program) {
    pending_part = (LibraryRecord){.data = r.data, .size = r.size, .at = r.at};
    return;
  }
#endif
  publish_record(r, path);
}
#endif
