/* Source-side adapter for link.c. Resolve packages, language-owned symbols and
 * roots here. Only the prepared graph and its liveness metadata reach link_graph. */
#include "../core/language.h"
#include "../driver/packages/packages.h"
#include "../frontends/c99/c99.h"

struct PackageBinding {
  uint32_t module;
  SourceModule *target;
  struct PackageBinding *next;
};

SourceModule **frontend_package_imports(Frontend *f, ZxRuntime *input) {
  ZxProgram *p = &input->program;
  SourceModule **targets = source_alloc(&f->arena, p->module_count * sizeof *targets);
  for (uint32_t i = 0; i < p->module_count; i++) {
    char *id = zx_to_utf8(input, p->strings[p->modules[i].id]);
    if (!strncmp(id, EXTERNAL, sizeof(EXTERNAL) - 1)) {
      const char *name = id + sizeof(EXTERNAL) - 1;
      if (i == p->root || !package_subpath(name)) {
        zx_error("invalid external package reference: %s", name);
      }
      targets[i] = frontend_load_path(f, package_resolve(f, name, PACKAGE_SOURCE), 1);
    }
    free(id);
  }
  return targets;
}

/* Whether MODULE is a file of another package inside an image to import. Two
 * packages can hold the same file, and an app merges their copies only when they
 * are equal: what such a file compiles to must not depend on the rest of its
 * image. */
int frontend_shared_file(const Frontend *f, uint32_t module) {
  static const char scheme[] = "package://";
  const ZxProgram *p = &f->runtime->program;
  const ZxHeap *id = p->strings[p->modules[module].id].heap;
  size_t i = 0;
  while (scheme[i] && i < id->length && id->text[i] == (unsigned char)scheme[i]) {
    i++;
  }
  return !scheme[i] && frontend_library_entry(f);
}

/* The imported image that brought MODULE into the program. An image's own root
 * comes after the modules it holds. */
const char *frontend_image_of(Frontend *f, uint32_t module) {
  const SourceModule *image = NULL;
  for (const SourceModule *m = f->modules; m; m = m->next) {
    const char *extension = strrchr(m->path, '.');
    if (m->index >= (int64_t)module && extension && !strcmp(extension, ".zx") &&
        (!image || m->index < image->index)) {
      image = m;
    }
  }
  return image ? image->path : "another image";
}

void frontend_bind_package(Frontend *f, uint32_t module, SourceModule *target) {
  struct PackageBinding *binding = source_alloc(&f->arena, sizeof *binding);
  *binding = (struct PackageBinding){module, target, f->bindings};
  f->bindings = binding;
}

/* Images carry no source-language types. A package stub matches its source
 * host by export name and, when the stub has one, its static slot tag. */
static int compatible_export(ZxExport old, ZxExport current) {
  return old.type == UINT8_MAX || old.type == current.type;
}

/* Parameters of the function that EXPORT publishes, or -1 when none has its name. */
static int64_t export_arity(const ZxProgram *p, uint32_t module, ZxExport export) {
  for (uint32_t i = 0; i < p->function_count; i++) {
    if (p->functions[i].module == module && p->functions[i].name == export.name) {
      return p->functions[i].arity;
    }
  }
  return -1;
}

/* An image can hold a copy of a file from another version of its package. */
static void stale_image(Frontend *f, Link *link, struct PackageBinding *b,
                        ZxExport export, const char *problem) {
  ZxProgram *p = link->program;
  zx_error("%s holds another version of %s, whose %s %s here; update the package",
           frontend_image_of(f, b->module),
           zx_to_utf8(f->runtime, p->strings[p->modules[b->module].id]),
           zx_to_utf8(f->runtime, p->strings[export.name]), problem);
}

static void resolve_packages(Frontend *f, Link *link) {
  ZxProgram *p = link->program;
  for (struct PackageBinding *b = f->bindings; b; b = b->next) {
    Module *m = &link->modules[b->module];
    m->target = b->target->index;
    ZxModule *stub = &p->modules[b->module], *host = &p->modules[m->target];
    m->target_slots =
        source_alloc(&f->arena, (stub->slots + (size_t)1) * sizeof(uint32_t));
    for (uint32_t i = 0; i < stub->export_count; i++) {
      ZxExport e = stub->exports[i];
      uint32_t j = 0;
      while (j < host->export_count && host->exports[j].name != e.name) {
        j++;
      }
      if (j == host->export_count) {
        stale_image(f, link, b, e, "does not exist");
      }
      if (!compatible_export(e, host->exports[j])) {
        stale_image(f, link, b, e, "has another type");
      }
      int64_t before = export_arity(p, b->module, e);
      int64_t now = export_arity(p, m->target, host->exports[j]);
      if (before != now && before >= 0 && now >= 0) {
        stale_image(f, link, b, e, "takes another number of arguments");
      }
      m->target_slots[e.slot] = host->exports[j].slot + 1;
    }
  }
  if (!f->bindings) {
    return;
  }
  for (uint32_t i = 0; i < p->function_count; i++) {
    ZxFunction *fn = &p->functions[i];
    if (link->modules[fn->module].target_slots) {
      continue; /* The replaced initializer and its private globals are discarded. */
    }
    for (uint32_t j = 0; j < fn->length; j++) {
      ZxInstruction op = fn->code[j];
      if (op.op != ZX_OP_GLOBAL_GET && op.op != ZX_OP_GLOBAL_SET) {
        continue;
      }
      uint32_t *a = op.args + (op.op == ZX_OP_GLOBAL_GET);
      if (a[0] >= p->module_count || a[1] >= p->modules[a[0]].slots) {
        zx_error("invalid global reference");
      }
      Module *m = &link->modules[a[0]];
      if (m->target_slots) {
        if (!m->target_slots[a[1]]) {
          zx_error("external reference to a private global");
        }
        a[0] = m->target;
        a[1] = m->target_slots[a[1]] - 1;
      }
    }
  }
}

static void package_edge(Frontend *f, Link *link, SourceModule *dep,
                         const char *identity, int effect) {
  Module *m = &link->modules[dep->index];
  ZxValue imports = package_field(f->runtime, f->package_snapshot, "imports");
  ZxValue target = package_field(f->runtime, imports, identity);
  m->package = target.type == ZX_STRING
                   ? package_string(f->runtime, &f->arena, target, "import target")
                   : identity;
  m->effect |= effect;
}

/* Follow relative imports until a package boundary. Resource imports have no
 * SourceModule. They stay with the source file that owns the reference. */
static void local_imports(Frontend *f, Link *link, SourceModule *source) {
  Module *current = &link->modules[source->index];
  if (current->local) {
    return;
  }
  current->local = 1;
  for (LibraryRequest *edge = source->libraries; edge; edge = edge->next) {
    if (edge->target->index >= 0) {
      package_edge(f, link, edge->target, edge->identity, 1);
    }
  }
  if (!source->tree) {
    return;
  }
  for (Node *n = source->tree->items; n; n = n->next) {
    if (n->kind != N_IMPORT || !n->a || (n->flags & F_TYPE_ONLY)) {
      continue;
    }
    Node *binding = n->items;
    while (binding && (binding->flags & F_TYPE_ONLY)) {
      binding = binding->next;
    }
    if (n->items && !binding) {
      continue;
    }
    for (SourceModule *dep = f->modules; dep; dep = dep->next) {
      if (dep->index < 0 || strcmp(dep->path, n->a->text)) {
        continue;
      }
      if (n->text[0] == '.' || n->text[0] == '/') {
        local_imports(f, link, dep);
      } else {
        package_edge(f, link, dep, n->text, !n->items);
      }
      break;
    }
  }
}

static void find_adapters(Frontend *f, Link *link) {
  static const char scheme[] = "package://ziran/javascript/";
  /* The boundary copies only the dictionaries that Python gives it, and its own
   * dictionaries come with the code for them. The parents of plain values are made
   * from a Map that nobody gets. */
  static const char *const own[] = {"package://ziran/python/typed_import.c",
                                    "package://ziran/python/dictionary.c",
                                    "package://ziran/javascript/parents.c"};
  const ZxProgram *p = link->program;
  for (uint32_t i = 0; i < p->module_count; i++) {
    const ZxHeap *id = p->strings[p->modules[i].id].heap;
    size_t length = 0;
    while (length < sizeof scheme - 1 && length < id->length &&
           id->text[length] == (unsigned char)scheme[length]) {
      length++;
    }
    link->modules[i].adapter = length == sizeof scheme - 1;
    link->modules[i].image = 1;
    char *name = zx_to_utf8(link->runtime, p->strings[p->modules[i].id]);
    size_t end = strlen(name);
    link->modules[i].library = !link->modules[i].adapter && end > 2 &&
                               !strncmp(name, "package://ziran/", 16) &&
                               !strcmp(name + end - 2, ".c");
    for (size_t at = 0; at < sizeof own / sizeof *own; at++) {
      link->modules[i].tracks_maps |= !strcmp(name, own[at]);
    }
    free(name);
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    size_t end = strlen(m->path);
    if (m->index >= 0) {
      link->modules[m->index].tracks_maps |= m->language && m->language->tracks_maps;
      link->modules[m->index].image = end > 3 && !strcmp(m->path + end - 3, ".zx");
    }
  }
  link->json_mark = link_name(link, "$zx_json");
}

/* Prepares the choice of the RegExp class's parts. A library's image can be used
 * by code that is not known yet, so it keeps them all, as does reflection. */
static void regexp_demands(Frontend *f, Link *link, int library) {
  ZxProgram *p = link->program;
  if (!f->regexp) {
    return;
  }
  link->regexp = (uint32_t)f->regexp->index;
  if (link->modules[link->regexp].target_slots) {
    link->regexp = link->modules[link->regexp].target;
  }
  link->regexp_parts = f->regexp_parts | (library ? REGEXP_ALL : 0);
  uint32_t names[REGEXP_NAMES], exports[REGEXP_EXPORTS];
  for (size_t i = 0; i < REGEXP_NAMES; i++) {
    names[i] = frontend_name(f, regexp_names[i].name);
  }
  for (size_t i = 0; i < REGEXP_EXPORTS; i++) {
    exports[i] = frontend_name(f, regexp_exports[i].name);
  }
  link->text_method = frontend_name(f, "toString");
  link->regexp_strings =
      source_alloc(&f->arena, p->string_count * sizeof *link->regexp_strings);
  int reflect_patterns = 0;
  for (SourceModule *source = f->modules; source; source = source->next) {
    reflect_patterns |= source->javascript_regexp && language_reflects_patterns(source);
  }
  for (size_t i = 0; i < REGEXP_NAMES; i++) {
    unsigned parts = regexp_names[i].parts;
    link->regexp_strings[names[i]] =
        (uint16_t)(!reflect_patterns &&
                           (parts & (REGEXP_CONSTRUCTOR | REGEXP_TRANSLATOR))
                       ? 0
                       : parts);
  }
  const ZxModule *module = &p->modules[link->regexp];
  link->regexp_slots =
      source_alloc(&f->arena, module->slots * sizeof *link->regexp_slots);
  for (uint32_t i = 0; i < module->export_count; i++) {
    const ZxHeap *name = p->strings[module->exports[i].name].heap;
    int installs = name->length > 7;
    for (size_t j = 0; installs && j < 7; j++) {
      installs = name->text[j] == (unsigned char)"install"[j];
    }
    link->regexp_slots[module->exports[i].slot] = installs ? 0 : REGEXP_BASE;
    for (size_t j = 0; j < REGEXP_EXPORTS; j++) {
      if (module->exports[i].name == exports[j]) {
        link->regexp_slots[module->exports[i].slot] |=
            (uint16_t)regexp_exports[j].parts;
      }
    }
  }
  for (SourceModule *source = f->modules; source; source = source->next) {
    link->regexp_parts |=
        source->reflects_prototypes && language_reflects_patterns(source)
            ? REGEXP_ALL & ~REGEXP_OBJECTS
            : 0;
  }
}

/* Keeps the start code of METHOD in M for the body FUNCTION or for any code that names
 * it. */
static void keep_method(Frontend *f, SourceModule *m, uint32_t method,
                        uint32_t function) {
  if (!m->method_ranges[method].end) {
    return;
  }
  SourceInitializer *span = source_alloc(&f->arena, sizeof *span);
  *span = (SourceInitializer){.function = f->runtime->program.modules[m->index].init,
                              .first = m->method_ranges[method].first,
                              .end = m->method_ranges[method].end,
                              .slot = UINT32_MAX,
                              .demanded_function = function,
                              .method = function == UINT32_MAX ? method + 1 : 0,
                              .next = m->initializers};
  m->initializers = span;
}

/* Any array or view may then need the language's function of a method, so each one that
 * the program names keeps it. */
static void demand_named_methods(Frontend *f) {
  for (SourceModule *m = f->modules; m; m = m->next) {
    for (size_t i = 0; m->method_ranges && i < SOURCE_METHOD_COUNT; i++) {
      unsigned kind = source_methods[i].core / SOURCE_METHOD_KIND;
      if (kind == SOURCE_VIEW_METHOD ||
          (kind == SOURCE_ARRAY_METHOD && f->unusual_arrays)) {
        keep_method(f, m, i, UINT32_MAX);
      }
    }
  }
}

/* A module that calls a view's method need not be the one that names views and so
 * has the library. */
static void demand_view_methods(Frontend *f, Link *link) {
  SourceModule *m = f->modules;
  while (m &&
         !(m->method_ranges && m->index >= 0 && !link->modules[m->index].target_slots &&
           m->javascript_methods[SOURCE_VIEW_METHOD])) {
    m = m->next;
  }
  for (SourceViewDemand *demand = f->view_demands; m && demand; demand = demand->next) {
    keep_method(f, m, demand->method, demand->function);
  }
}

/* A library's image registers its methods and starts what its files share in files of
 * their own, so that every other file is alike in all images. */
static uint32_t add_file(Frontend *f, const char *name) {
  ZxProgram *p = &f->runtime->program;
  uint32_t index = p->module_count++, id = frontend_name(f, name);
  p->modules = realloc(p->modules, p->module_count * sizeof *p->modules);
  p->functions = realloc(p->functions, (p->function_count + 1) * sizeof *p->functions);
  if (!p->modules || !p->functions) {
    zx_error("out of memory");
  }
  p->modules[index] = (ZxModule){.id = id, .source = id, .init = p->function_count};
  p->functions[p->function_count++] =
      start_function(index, id, ZX_OP_UNDEFINED, 1, ZX_OP_RETURN);
  return index;
}

/* The file that installs the rules for operators. */
static uint32_t add_library_start(Frontend *f) {
  uint32_t index = add_file(f, LIBRARY_START_ID);
  ZxProgram *p = &f->runtime->program;
  SourceModule *rules = f->operator_rules;
  Symbol *install = frontend_find(rules->scope, "installOperators", 0);
  if (!install) {
    source_error(&f->entry->source, 0, "ziran/javascript/operators has no installer");
  }
  ZxFunction *fn = &p->functions[p->modules[index].init];
  for (uint32_t i = 0; i < fn->length; i++) {
    free(fn->code[i].args);
  }
  free(fn->code);
  fn->code = calloc(4, sizeof *fn->code);
  if (!fn->code) {
    zx_error("out of memory");
  }
  fn->registers = 3;
  fn->length = 0;
  link_op(fn, ZX_OP_GLOBAL_GET, 3,
          (uint32_t[]){0, (uint32_t)rules->index, install->slot});
  link_op(fn, ZX_OP_CALL, 2, (uint32_t[]){1, 0});
  link_op(fn, ZX_OP_UNDEFINED, 1, (uint32_t[]){2});
  link_op(fn, ZX_OP_RETURN, 1, (uint32_t[]){2});
  return index;
}

/* Resolve C symbols while their frontend still owns the source units. */
static void prepare_parents(Frontend *f, Link *link) {
  size_t count = sizeof value_parents / sizeof *value_parents;
  link->makers = source_alloc(link->arena, count * sizeof *link->makers);
  for (size_t i = 0; i < count; i++) {
    const char *name = value_parents[i].maker;
    SourceModule *library =
        !strcmp(name, "promiseParent") ? f->promise_library : f->value_parents;
    int index = library ? c99_function_index(library->c99, name) : -1;
    link->makers[i] = index < 0 ? UINT32_MAX : (uint32_t)index;
  }
  if (f->value_parents) {
    count = sizeof value_parts / sizeof *value_parts;
    link->part_functions =
        source_alloc(link->arena, count * sizeof *link->part_functions);
    for (size_t i = 0; i < count; i++) {
      link->part_functions[i] =
          c99_function_index(f->value_parents->c99, value_parts[i].function);
    }
  }
}

int frontend_link(Frontend *f, int flags) {
  int external = flags & LINK_EXTERNAL_PACKAGES;
  ZxProgram *p = &f->runtime->program;
  type_records_refresh_string_refs(p);
  /* A package entry can publish only a default value and still be a library. */
  int library = zx_image_is_library(f->runtime) || f->package_entry;
  if (external && !library) {
    zx_error("--external-packages requires a library entry with named exports");
  }
  /* These add to the program before the trace, which can then not start again. */
  if (f->parents_path && (library || f->operator_rules_apart || f->bindings ||
                          f->view_demands || f->unusual_arrays || f->unusual_views)) {
    return 0;
  }
  uint32_t own_list = library ? add_file(f, METHOD_LIST_ID) : 0;
  uint32_t start = f->operator_rules_apart ? add_library_start(f) : 0;
  Link link = {
      .arena = &f->arena,
      .runtime = f->runtime,
      .strings = f->string_pool,
      .own_reads = f->own_reads,
      .own_read_count = f->own_read_count,
      .prototype_demands = f->prototype_demands,
      .dynamic_methods = f->dynamic_methods,
      .check_maps = f->python_without_maps,
      .only_asked_parents = f->only_asked_parents,
      .deferred_parents = f->parents_path != NULL,
      .script = page_script(f->entry->path),
      .website = f->website != NULL,
      .parent_module =
          f->value_parents ? (uint32_t)f->value_parents->index : UINT32_MAX,
      .own_list = own_list,
      .start = start,
      .program = p,
      .external = external,
      .modules = source_alloc(&f->arena, p->module_count * sizeof(Module)),
      .live = source_alloc(&f->arena, p->function_count),
      .omitted = source_alloc(&f->arena, p->function_count * sizeof(unsigned char *)),
      .dependencies = source_alloc(&f->arena, p->function_count * sizeof(Dependency *)),
      .queue = source_alloc(&f->arena, p->function_count * sizeof(uint32_t))};
  prepare_parents(f, &link);
  size_t groups = 0;
  for (SourceModule *m = f->modules; m; m = m->next) {
    groups += m->private_records != NULL;
    link.searches |= m->javascript_reflect != NULL;
  }
  if (groups) {
    link.records = source_alloc(link.arena, groups * sizeof *link.records);
  }
  resolve_packages(f, &link);
  if (external) {
    local_imports(f, &link, f->entry);
  }
  demand_view_methods(f, &link);
  if (f->unusual_arrays || f->unusual_views) {
    demand_named_methods(f);
  }
  uint32_t c_init = frontend_name(f, "__c_init");
  link.c_static = frontend_name(f, "__c_static");
  link.services = source_alloc(&f->arena, p->string_count);
  for (SourceModule *source = f->modules; source; source = source->next) {
    if (source->private_records) {
      link.records[link.record_groups++] = source->private_records;
    }
    if (source->index < 0 || link.modules[source->index].target_slots) {
      continue;
    }
    Module *m = &link.modules[source->index];
    m->initializers = source->initializers;
    uint32_t init = p->modules[source->index].init;
    uint32_t length = p->functions[init].length;
    if (source->libraries_end > length) {
      zx_error("invalid compiler library range");
    }
    m->needless = source_alloc(&f->arena, length);
    memset(m->needless + source->libraries_first, 1,
           source->libraries_end - source->libraries_first);
    for (SourceInitializer *span = source->initializers; span; span = span->next) {
      if (span->slot != UINT32_MAX && span->function == init && span->end <= length) {
        memset(m->needless + span->first, 1, span->end - span->first);
      }
    }
  }
  for (uint32_t i = 0; i < p->module_count; i++) {
    Module *m = &link.modules[i];
    if (m->local) {
      m->package = NULL;
    }
    m->slots = source_alloc(&f->arena, p->modules[i].slots);
    m->callbacks = source_alloc(&f->arena, p->modules[i].export_count);
    analyze_init(&link, i, c_init);
  }
  /* A C file has no effect of its own, unless a program imports it for one. */
  for (SourceModule *source = f->modules; source; source = source->next) {
    if (source->effect_target && source->index >= 0) {
      link.modules[source->index].effect = 1;
    }
  }
  for (SourceModule *source = f->modules; source; source = source->next) {
    if (source->index < 0 || link.modules[source->index].target_slots) {
      continue;
    }
    for (SourcePrivateRecord *record = source->private_records; record;
         record = record->next) {
      if (record->function >= p->function_count || record->module >= p->module_count) {
        zx_error("invalid compiler import dependency");
      }
      uint32_t module = record->module;
      if (link.modules[module].target_slots) {
        module = link.modules[module].target;
      }
      Dependency *dep = source_alloc(&f->arena, sizeof *dep);
      *dep = (Dependency){module, link.dependencies[record->function]};
      link.dependencies[record->function] = dep;
    }
    for (SourceInitializer *span = source->initializers; span; span = span->next) {
      ZxFunction *fn = &p->functions[span->function];
      uint32_t wanted = span->demanded_function;
      int valid_demand = span->slot != UINT32_MAX
                             ? span->slot < p->modules[source->index].slots
                             : wanted == UINT32_MAX || wanted < p->function_count;
      if (span->first >= span->end || span->end > fn->length || !valid_demand) {
        zx_error("invalid compiler initializer range");
      }
      if (span->slot == UINT32_MAX && wanted != UINT32_MAX &&
          p->functions[wanted].module != (uint32_t)source->index) {
        Dependency *dep = source_alloc(&f->arena, sizeof *dep);
        *dep = (Dependency){(uint32_t)source->index, link.dependencies[wanted]};
        link.dependencies[wanted] = dep;
      }
      if (!link.omitted[span->function]) {
        link.omitted[span->function] = source_alloc(&f->arena, fn->length);
      }
      memset(link.omitted[span->function] + span->first, 2, span->end - span->first);
    }
  }
  take_method_lists(&link);
  if (library) {
    link.modules[own_list].local = link.modules[own_list].effect = 1;
  }
  if (start) {
    link.modules[start].local = link.modules[start].effect = 1;
  }
  // Script entries and dynamic imports are looked up by name at runtime.
  // Keep their namespace exports even without static instruction references.
  for (SourceModule *source = f->modules; source; source = source->next) {
    if (!source->script_entry && !source->linked_target) {
      continue;
    }
    uint32_t i = source->index;
    Module *m = &link.modules[i];
    mark_module(&link, i);
    for (uint32_t j = 0; j < p->modules[i].export_count; j++) {
      m->callbacks[j] = 1;
      m->slots[p->modules[i].exports[j].slot] = 1;
      m->dirty = 1;
    }
  }
  find_adapters(f, &link);
  regexp_demands(f, &link, library);
  if (f->unusual_arrays || f->unusual_views) {
    note_methods(&link, library);
  }
  if (f->value_parents || f->parents_path) {
    parents_forget_values(p);
    omit_parts(&link);
  }
  int linked = link_graph(&link, library, external);
  f->python_maps |= link.needs_maps;
  if (!linked) {
    return 0;
  }
  /* Only the trace of the parents asks for these. */
  free(f->own_reads);
  f->own_reads = NULL;
  f->own_read_count = f->own_read_capacity = 0;
  return 1;
}
