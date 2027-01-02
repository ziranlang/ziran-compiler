#define _GNU_SOURCE
#include "../../driver/json.h"
#include "../../../platform/image.h"
#include "../../../zx/image.h"
#include "../../../zx/link_strings.h"
#include "../../../zx/ops01.h"
#include "../../core/frontend.h"
#include "../../core/declaration_nodes.h"
#include "../../core/profile.h"
#include "../../core/methods.h"
#include "../../codegen/encode.h"
#include "../../codegen/parents.h"
#include "../../codegen/regexp_install.h"
#include "../../driver/web/resource_mime.h"
#include "../../core/language.h"
#include "namespace.h"
#include "../../core/tree.h"
#include "../../frontends/c99/c99.h"
#include "../../gpu/c99_tokens.h"
#include "../../gpu/build.h"
#if defined(ZIRAN_GPU) && !defined(ZIRAN_WITHOUT_C99)
#define BATCH_C_IMPORTS 1
#endif
#include "../../../../modules/asm/ziran_asm.h"
#include "../../core/path.h"
#include "../../driver/packages/packages.h"
#include "../../driver/distribution.h"
#include "../types/type_records.h"
#include "../types/type_views.h"
#include "../../../platform/streams.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static void *grow(void *data, size_t count, size_t width) {
  if (count > SIZE_MAX / width) {
    zx_error("source size overflow");
  }
  void *p = realloc(data, count * width);
  if (!p) {
    zx_error("out of memory");
  }
  return p;
}

Scope *frontend_scope(Frontend *f, Scope *parent, Node *owner) {
  Scope *s = source_alloc(&f->arena, sizeof *s);
  s->parent = parent;
  s->owner = owner;
  return s;
}

/* The receiver and type parameters remain in the factory's environment. */
Scope *frontend_field_scope(Frontend *f, Scope *parent, Node *owner) {
  Scope *scope = frontend_scope(f, parent, owner);
  Node *factory = owner->kind == N_FUNCTION ? owner : owner->declaring_class;
  scope->field_outer = factory->scope->parent;
  return scope;
}

/* Retain every declaration site for TS2428. Constraint types can depend on
 * declarations later in the file, so only merge the parameter slots here. */
static void remember_parameters(Node *first, Node *part) {
  size_t at =
      part->kind == N_INTERFACE ? part->name_start : part->annotation->name_start;
  Node *list = source_node(part->source, N_EMPTY, at);
  /* The merged list can gain trailing parameters. Keep the original arity
   * and bounds so each declaration can be compared with the final list. */
  Node **slot = &list->type_parameters;
  for (Node *param = part->type_parameters; param; param = param->next) {
    *slot = source_alloc(part->source->arena, sizeof **slot);
    **slot = *param;
    slot = &(*slot)->next;
  }
  list->next = first->c;
  first->c = list;
}

static int merge_parameters(Node *first, Node *part) {
  if (!first->c) {
    remember_parameters(first, first);
  }
  remember_parameters(first, part);
  Node **slot = &first->type_parameters;
  Node *other = part->type_parameters;
  for (; *slot && other; slot = &(*slot)->next, other = other->next) {
    if (strcmp((*slot)->text, other->text)) {
      return 0;
    }
  }
  /* Retain the longer list even after a mismatch. Consumers of the merged
   * type still need its members and arity to avoid cascading diagnostics. */
  if (other) {
    *slot = other;
  }
  Node *param = first->type_parameters;
  for (Node *p = part->type_parameters; p; p = p->next, param = param->next) {
    param->flags |= p->flags & (F_VARIANCE_IN | F_VARIANCE_OUT);
    if (!param->annotation) {
      param->annotation = p->annotation;
    }
    if (!param->a) {
      param->a = p->a;
    }
  }
  return 1;
}

static void index_symbol(Scope *scope, Symbol *s) {
  size_t bucket = symbol_bucket(scope, s->name);
  s->bucket_next = scope->buckets[bucket];
  scope->buckets[bucket] = s;
}

static void insert_symbol(Frontend *f, Scope *scope, Symbol *s) {
  s->next = scope->symbols;
  scope->symbols = s;
  size_t count = ++scope->symbol_count;
  if (count >= 16 && count > scope->bucket_count) {
    if (count > SIZE_MAX / 2 / sizeof *scope->buckets) {
      zx_error("source size overflow");
    }
    scope->bucket_count = scope->bucket_count ? 2 * scope->bucket_count : 32;
    scope->buckets =
        source_alloc(&f->arena, scope->bucket_count * sizeof *scope->buckets);
    for (Symbol *item = s; item; item = item->next) {
      index_symbol(scope, item);
    }
  } else if (scope->buckets) {
    index_symbol(scope, s);
  }
}

Symbol *frontend_declare(Frontend *f, Scope *scope, const char *name, Node *node,
                         int is_type) {
  int exported =
      node && node->kind == N_EXPORT && !(node->flags & (F_DEFAULT | F_AMBIENT));
  for (Symbol *s = scope_candidates(scope, name); s;
       s = scope->buckets ? s->bucket_next : s->next) {
    if (s->is_type == is_type && !strcmp(s->name, name) &&
        (is_type || export_name(s) == exported)) {
      Node *first = s->declaration;
      /* The module pass reports duplicate default exports at both source
       * declarations. Do not collide again on the synthetic alias. */
      if (!is_type && first && node && !strcmp(name, "default") &&
          (first->flags & node->flags & F_DEFAULT) &&
          !frontend_javascript_source(node->source)) {
        return frontend_declare(f, frontend_scope(f, scope, NULL), name, node, 0);
      }
      if (is_type && first && first->kind == N_TYPE_PARAMETER && node &&
          node->kind == N_TYPE_PARAMETER) {
        if (first != node) {
          source_diagnostic(node->source, node->start,
                            "TS2300: Duplicate identifier '%s'.", name);
        }
        return s;
      }
      /* Qualified enum aliases from reopened namespaces share the member
       * union and permit only one implicit first initializer. */
      if (is_type && first && node && first->kind == N_TYPE && node->kind == N_TYPE &&
          (first->flags & node->flags & F_ENUM)) {
        if (first != node) {
          if (first->name_start && node->name_start) {
            source_diagnostic(node->source, node->name_start,
                              "TS2432: Only one declaration of a merged enum can omit "
                              "the first initializer.");
          } else if (node->name_start) {
            first->name_start = node->name_start;
          }
          Node *both = source_node(node->source, N_TYPE_UNION, node->start);
          both->a = first->annotation;
          both->b = node->annotation;
          first->annotation = both;
        }
        return s;
      }
      /* A class and an interface with one name merge into a single type. */
      if (is_type && first && node &&
          ((first->kind == N_INTERFACE &&
            (node->kind == N_INTERFACE ||
             (node->kind == N_TYPE && (node->flags & F_TEMPLATE)))) ||
           (first->kind == N_TYPE && (first->flags & F_TEMPLATE) &&
            node->kind == N_INTERFACE))) {
        if (first == node) {
          return s;
        }
        if (first->kind == N_INTERFACE && node->kind == N_INTERFACE &&
            first->source == node->source &&
            ((first->flags ^ node->flags) & F_EXPORT) &&
            !(scope->owner && (scope->owner->flags & F_AMBIENT))) {
          const char *message = "TS2395: Individual declarations in merged declaration "
                                "'%s' must be all exported or all local.";
          source_diagnostic(first->source, first->name_start, message, name);
          source_diagnostic(node->source, node->name_start, message, name);
        }
        if (!merge_parameters(first, node)) {
          /* Check this body against its own parameters, even after an invalid
           * merge. An undeclared name in a later member still needs reporting. */
          return frontend_declare(f, frontend_scope(f, scope, NULL), name, node, 1);
        }
        Node **tail = &first->annotation->items;
        while (*tail) {
          tail = &(*tail)->next;
        }
        *tail = node->annotation->items;
        /* Call and construct signatures have a separate overload list. */
        if (node->annotation->a && node->annotation->a->kind == N_TYPE_FUNCTION) {
          Node **signature = &first->annotation->a;
          while (*signature && *signature != node->annotation->a) {
            signature = &(*signature)->next;
          }
          *signature = node->annotation->a;
        }
        /* The constructor points directly at its instance shape. If the
         * interface was bound first, share the merged members with that shape. */
        if (node->kind == N_TYPE) {
          node->annotation->items = first->annotation->items;
          node->annotation->a = first->annotation->a;
          first->annotation = node->annotation;
        }
        if (first->kind == N_TYPE && node->kind == N_INTERFACE && node->a) {
          first->name_start = node->name_start;
        }
        if (node->a && first->a) {
          Node *both = source_node(node->source, N_TYPE_INTERSECTION, node->start);
          both->a = first->a;
          both->b = node->a;
          first->a = both;
        } else if (node->a) {
          first->a = node->a;
        }
        return s;
      }
      /* An ambient namespace augments the function value. Keep all of its
       * call signatures alongside the namespace's named properties. */
      if (!is_type && first && first->kind == N_BIND && node->kind == N_BIND &&
          (first->flags & node->flags & F_AMBIENT) && (first->flags & F_TEMPLATE) &&
          first->annotation && first->annotation->kind == N_TYPE_FUNCTION &&
          node->annotation && node->annotation->kind == N_TYPE_OBJECT &&
          (node->annotation->flags & F_NAMESPACE) && !node->annotation->a) {
        node->annotation->a = first->annotation;
        first->annotation = node->annotation;
        return s;
      }
      /* Ambient function declarations repeat under one name as overloads.
       * Chain the signatures so calls consider every declaration. */
      if (!is_type && first && first->kind == N_BIND && node->kind == N_BIND &&
          (first->flags & node->flags & F_AMBIENT) &&
          (first->flags & node->flags & F_TEMPLATE) && first->annotation &&
          node->annotation && first->annotation->kind == N_TYPE_FUNCTION &&
          node->annotation->kind == N_TYPE_FUNCTION && !first->b && !node->b) {
        Node **tail = &first->annotation->next;
        while (*tail) {
          tail = &(*tail)->next;
        }
        *tail = node->annotation;
        return s;
      }
      Node *first_class =
          first && first->kind == N_BIND ? parse_class_factory(first->b) : NULL;
      Node *next_class =
          node && node->kind == N_BIND ? parse_class_factory(node->b) : NULL;
      int class_values = !is_type && first_class && next_class &&
                         (first_class->flags & next_class->flags & F_CLASS);
      if (!is_type && first && node && first->kind == N_BIND && node->kind == N_BIND &&
          (first->flags & node->flags & F_AMBIENT)) {
        Symbol *instance = frontend_find(scope, name, 1);
        Node *shape = instance && instance->declaration
                          ? instance->declaration->annotation
                          : NULL;
        class_values |=
            shape && (shape->flags & F_CLASS) && first->annotation &&
            node->annotation && first->annotation->a && node->annotation->a &&
            (first->annotation->a->flags & node->annotation->a->flags & F_CONSTRUCT);
      }
      /* Type aliases have no declaration merging. Diagnose each name and
       * retain the second body for its own independent checks. */
      if (is_type == 1 && first && node && first != node && first->kind == N_TYPE &&
          node->kind == N_TYPE && first->name_start && node->name_start &&
          !((first->flags | node->flags) & (F_ENUM | F_TEMPLATE))) {
        const char *message =
            (first->flags & F_EXPORT) && !(node->flags & F_EXPORT)
                ? "TS2395: Individual declarations in merged declaration '%s' must be "
                  "all exported or all local."
                : "TS2300: Duplicate identifier '%s'.";
        source_diagnostic(first->source, first->name_start, message, name);
        source_diagnostic(node->source, node->name_start, message, name);
        return frontend_declare(f, frontend_scope(f, scope, NULL), name, node, is_type);
      }
      /* Duplicate class declarations cannot merge, but their bodies still need
       * independent checking. Keep name lookup on the first declaration. */
      if (class_values ||
          (is_type && first && node && first->kind == N_TYPE && node->kind == N_TYPE &&
           (first->flags & node->flags & F_TEMPLATE) && first->annotation &&
           node->annotation &&
           (first->annotation->flags & node->annotation->flags & F_CLASS))) {
        source_diagnostic(first->source,
                          class_values ? first->a->start
                                       : first->annotation->name_start,
                          "TS2300: Duplicate identifier '%s'.", name);
        source_diagnostic(node->source,
                          class_values ? node->a->start : node->annotation->name_start,
                          "TS2300: Duplicate identifier '%s'.", name);
        return frontend_declare(f, frontend_scope(f, scope, NULL), name, node, is_type);
      }
      if (!is_type && node->kind == N_BIND && !(node->flags & F_VAR) &&
          !(node->b && (node->b->flags & F_CLASS))) {
        source_error(node->source, node->start,
                     "TS2451: cannot redeclare block-scoped variable %s", name);
      }
      source_error(node->source, node->start, "TS2300: duplicate binding %s", name);
    }
  }
  Symbol *s = source_alloc(&f->arena, sizeof *s);
  s->name = name;
  s->declaration = node;
  s->scope = scope;
  s->is_type = is_type;
  s->builtin = -1;
  s->slot = -1;
  /* The qualified name was predeclared in the enclosing scope. Local uses
   * must see all its reopenings, but exported signatures can mention private
   * names from the namespace body that declared them. */
  if (is_type && node && (node->kind == N_INTERFACE || node->kind == N_TYPE) &&
      node->d && (node->d->flags & F_NAMESPACE) && node->d->symbol) {
    s->alias = frontend_resolve(node->d->symbol);
    if (!(node->flags & F_NAMESPACE) && !s->alias->declaration->annotation->scope) {
      s->alias->declaration->annotation->scope = scope;
    }
  }
  insert_symbol(f, scope, s);
  return s;
}

Symbol *frontend_resolve(Symbol *s) {
  while (s && s->alias) {
    s = s->alias;
  }
  return s;
}

/* Resolve imports and diagnostics against real paths. Only the input stream
   changes for an editor buffer, including relative C includes and styles. */
FILE *frontend_open(Frontend *f, const char *path) {
  if (f->overlays) {
    char *resolved = host_realpath(path);
    if (resolved) {
      for (SourceOverlay *item = f->overlays; item; item = item->next) {
        if (!strcmp(resolved, item->path)) {
          free(resolved);
          return host_stream_input(item->text, item->length);
        }
      }
      free(resolved);
    }
  }
  return host_fopen(path, "rb");
}

/* C-only builds omit tree lowering. Share the image resource table and cache
 * across frontends, applying a stylesheet just once. */
SourceAsset *frontend_asset(Frontend *f, Source *source, size_t start, const char *file,
                            int text, int css) {
  for (SourceAsset *asset = f->assets; asset; asset = asset->next) {
    if (asset->stylesheet == css && asset->text == text && !strcmp(asset->path, file)) {
      return css ? NULL : asset;
    }
  }
  const char *mime = text                 ? NULL
                     : ends(file, ".txt") ? "text/plain"
                                          : binary_resource_mime(file);
  SourceAsset *asset = source_alloc(&f->arena, sizeof *asset);
  asset->path = file;
  asset->stylesheet = css;
  asset->text = text;
  asset->next = f->assets;
  f->assets = asset;
  FILE *in = frontend_open(f, file);
  if (!in) {
    source_error(source, start, "cannot read resource %s", file);
  }
  if (fseek(in, 0, SEEK_END) || ftell(in) < 0) {
    zx_error("cannot size resource");
  }
  long size = ftell(in);
  rewind(in);
  unsigned char *bytes = malloc(size ? size : 1);
  if (!bytes || fread(bytes, 1, size, in) != (size_t)size || fclose(in)) {
    zx_error("cannot read resource");
  }
  if (mime) {
    asset->index = zx_resource_append(f->runtime, mime, bytes, size);
  } else {
    asset->index = frontend_string(f, (const char *)bytes, size);
    free(bytes);
  }
  return asset;
}

/* A speculative include must return its I/O error to the ordered linker.
 * Other callers report the failure immediately through frontend_read_source. */
static char *read_source_stream(Frontend *f, const char *path, size_t *size,
                                const char **failure) {
  FILE *in = frontend_open(f, path);
  if (!in) {
    *failure = "open";
    return NULL;
  }
  long length = fseek(in, 0, SEEK_END) ? -1 : ftell(in);
  if (length < 0 || fseek(in, 0, SEEK_SET)) {
    fclose(in);
    *failure = "size";
    return NULL;
  }
  char *text = source_alloc(&f->arena, (size_t)length + 1);
  size_t received = fread(text, 1, length, in);
  if (fclose(in) || received != (size_t)length) {
    *failure = "read";
    return NULL;
  }
  *size = length;
  return text;
}

char *frontend_read_source(Frontend *f, const char *path, size_t *size) {
#ifdef ZIRAN_COMPILER_ZX
  if (!f->overlays) {
    char *bytes = compiler_read_bytes(path, size);
    if (!bytes) {
      zx_error("cannot open source %s", path);
    }
    char *text = source_text(&f->arena, bytes, *size);
    free(bytes);
    return text;
  }
#endif
  const char *failure = NULL;
  char *text = read_source_stream(f, path, size, &failure);
  if (!text) {
    zx_error("cannot %s source %s", failure, path);
  }
  return text;
}

#ifndef ZIRAN_WITHOUT_C99
/* Share immutable bytes within one assembly link. Resolve the path at each
 * include site and expand it independently in that unit's macro scope. */
typedef struct {
  Frontend *frontend;
  SourceOverlay *headers[64];
  int lookahead, stream;
} AssemblyInputs;

static uint32_t import_hash(const char *name);

/* Resolve nested includes beside their caller, then use the project's
 * src/ and include/ layout even for standalone, manifest-free sources. */
static const char *assembly_include(void *context, const char *from, const char *name,
                                    const char **resolved, size_t *length) {
  AssemblyInputs *inputs = context;
  Frontend *f = inputs->frontend;
  char *dir = source_text(&f->arena, from, strlen(from));
  host_parent(dir);
  char *path =
      host_realpath(host_absolute(name) ? name : package_path(&f->arena, dir, name));
  if (!path && !host_absolute(name)) {
    char *root = source_text(&f->arena, f->entry_dir, strlen(f->entry_dir));
    char *src = NULL;
    for (char *p = root; (p = strstr(p, "/src")); p += 4) {
      if (!p[4] || p[4] == '/') {
        src = p;
      }
    }
    if (src) {
      *src = 0;
    }
    path = host_realpath(package_path(&f->arena, root, name));
    if (!path) {
      char *headers = package_path(&f->arena, root, "include");
      path = host_realpath(package_path(&f->arena, headers, name));
    }
  }
  if (!path) {
    return NULL;
  }
  size_t buckets = sizeof inputs->headers / sizeof *inputs->headers;
  SourceOverlay **slot = &inputs->headers[import_hash(path) % buckets];
  for (SourceOverlay *h = *slot; h; h = h->next) {
    if (!strcmp(h->path, path)) {
      free(path);
      *resolved = h->path;
      *length = h->length;
      compiler_profile_count("assembly.includes.reused", 1);
      return h->text;
    }
  }
  *resolved = source_text(&f->arena, path, strlen(path));
  free(path);
  char *text;
#ifdef ZIRAN_NATIVE
  if (inputs->lookahead) {
    HostFileInfo info;
    const char *failure;
    if (host_stat(*resolved, 1, &info) || info.kind != HOST_FILE ||
        !(text = read_source_stream(f, *resolved, length, &failure))) {
      return NULL;
    }
  } else
#endif
  {
    text = frontend_read_source(f, *resolved, length);
  }
  SourceOverlay *snapshot = source_alloc(&f->arena, sizeof *snapshot);
  *snapshot = (SourceOverlay){*resolved, text, *length, *slot};
  *slot = snapshot;
  if (f->include_inputs) {
    SourceOverlay *h = source_alloc(&f->arena, sizeof *h);
    *h = (SourceOverlay){*resolved, text, *length, *f->include_inputs};
    *f->include_inputs = h;
  }
  return text;
}

/* Keep independent include origins and macro scopes for both NASM producers. */
static ZiranNasmSource *assembly_units(AssemblyInputs *inputs, const Source *entry,
                                       const char **files, size_t count) {
  Frontend *f = inputs->frontend;
  if (count >= SIZE_MAX / sizeof(ZiranNasmSource) ||
      count >= SIZE_MAX / sizeof(ZiranAsmIncludes)) {
    zx_error("too many NASM sources");
  }
  ZiranNasmSource *units = source_alloc(&f->arena, (count + 1) * sizeof *units);
  ZiranAsmIncludes *includes = source_alloc(&f->arena, (count + 1) * sizeof *includes);
  includes[0] = (ZiranAsmIncludes){inputs, entry->path, assembly_include};
  units[0] = (ZiranNasmSource){entry->text, entry->length, includes};
  for (size_t i = 0; i < count; i++) {
    char *resolved = host_realpath(files[i]);
    if (!resolved || !language_package_pair(entry->path, resolved)) {
      zx_error("cannot resolve NASM source: %s", files[i]);
    }
    for (size_t j = 0; j <= i; j++) {
      if (!strcmp(units[j].includes->path, resolved)) {
        zx_error("repeated NASM source: %s", files[i]);
      }
    }
    const char *path = source_text(&f->arena, resolved, strlen(resolved));
    free(resolved);
    includes[i + 1] = (ZiranAsmIncludes){inputs, path, assembly_include};
    ZiranNasmSource *unit = &units[i + 1];
    unit->includes = &includes[i + 1];
#ifdef ZIRAN_NATIVE
    if (inputs->stream) {
      HostFileInfo info;
      if (host_stat(path, 1, &info) || info.kind != HOST_FILE || info.size > SIZE_MAX) {
        zx_error("cannot size NASM source: %s", path);
      }
      unit->length = (size_t)info.size;
      unit->source = NULL;
      continue;
    }
#endif
    unit->source = frontend_read_source(f, path, &unit->length);
  }
  return units;
}

static char *assembly_program(Frontend *f, const Source *entry, const char **files,
                              size_t count) {
  char *text = NULL, error[512] = {0};
  AssemblyInputs inputs = {.frontend = f};
  ZiranAsmIncludes first = {&inputs, entry->path, assembly_include};
  int ok;
  if (!count) {
    ok = ziran_asm_lower_file(entry->text, entry->length, ends(entry->path, ".asm"),
                              &first, &text, error, sizeof error);
  } else {
    ZiranNasmSource *units = assembly_units(&inputs, entry, files, count);
    ok = ziran_asm_lower_nasm(units, count + 1, &text, error, sizeof error);
  }
  if (!ok) {
    zx_error("%s: %s", entry->path, *error ? error : "cannot lower assembly to ZX");
  }
  return text;
}
#endif

/* Keep source recognition, emitted names and import substitution in one
 * table. A translated source can use the tree parser without being a script. */
typedef enum {
  FILE_OTHER,
  FILE_TS,
  FILE_TSX,
  FILE_MTS,
  FILE_CTS,
  FILE_JS,
  FILE_JSX,
  FILE_MJS,
  FILE_CJS
} ScriptFile;

static const struct {
  const char *extension;
  unsigned kind;
  ScriptFile emitted, implementation;
} script_files[] = {[FILE_OTHER] = {NULL, 0, FILE_OTHER, FILE_OTHER},
                    [FILE_TS] = {".ts", SCRIPT_TYPED, FILE_JS, FILE_OTHER},
                    [FILE_TSX] = {".tsx", SCRIPT_TYPED, FILE_JS, FILE_OTHER},
                    [FILE_MTS] = {".mts", SCRIPT_TYPED, FILE_MJS, FILE_OTHER},
                    [FILE_CTS] = {".cts", SCRIPT_TYPED, FILE_CJS, FILE_OTHER},
                    [FILE_JS] = {".js", SCRIPT_JS, FILE_JS, FILE_TS},
                    [FILE_JSX] = {".jsx", SCRIPT_JSX, FILE_JS, FILE_TS},
                    [FILE_MJS] = {".mjs", SCRIPT_MJS, FILE_MJS, FILE_MTS},
                    [FILE_CJS] = {".cjs", SCRIPT_COMMONJS, FILE_CJS, FILE_CTS}};

static ScriptFile script_file(const char *path) {
  const char *extension = strrchr(path, '.');
  for (size_t i = 1; extension && i < sizeof script_files / sizeof *script_files; i++) {
    if (!strcmp(extension, script_files[i].extension)) {
      return (ScriptFile)i;
    }
  }
  return FILE_OTHER;
}

unsigned frontend_script_kind(const char *path) {
  return script_files[script_file(path)].kind;
}

static int plain_typed_file(ScriptFile file) {
  return file == FILE_TS || file == FILE_TSX;
}

/* import.meta names the output, while the module ID keeps its source name. */
const char *frontend_script_output(Arena *arena, const char *path) {
  ScriptFile file = script_file(path), emitted = script_files[file].emitted;
  if (file == emitted) {
    return path;
  }
  const char *suffix = script_files[emitted].extension;
  size_t prefix = strlen(path) - strlen(script_files[file].extension);
  char *out = source_alloc(arena, prefix + strlen(suffix) + 1);
  memcpy(out, path, prefix);
  strcpy(out + prefix, suffix);
  return out;
}

int frontend_relative_script(const char *name) {
  return (!strncmp(name, "./", 2) || !strncmp(name, "../", 3)) &&
         (frontend_script_kind(name) & SCRIPT_JAVASCRIPT);
}

#define PACKAGE_ID "package://"

static const char *package_id(Frontend *f, const char *package, const char *rest) {
  size_t size = sizeof(PACKAGE_ID) + strlen(package) + strlen(rest);
  char *id = source_alloc(&f->arena, size);
  snprintf(id, size, PACKAGE_ID "%s%s", package, rest);
  return id;
}

typedef enum {
  PROJECT_IMPORT,
  SDK_IMPORT,
  FILE_IMPORT,
  TYPED_FILE_IMPORT,
  IMPORTER_PATH
} ImportDomain;

typedef struct ResolvedImport {
  struct ResolvedImport *next;
  const char *name;
  char *path;
  PackageImport kind;
  ImportDomain domain;
} ResolvedImport;

/* SourceModule.state of a C file that was only read for its types. */
enum { MODULE_WAITING = 3 };

typedef struct ModuleEntry {
  SourceModule module;
  Symbol *pending_default;
  /* Discovery selects the lowering path once. A literal-only source can
   * select the neutral tree even when its language normally emits directly. */
  void (*prepare)(Frontend *, SourceModule *, int early);
  void (*lower)(Frontend *, SourceModule *);
  uint32_t reserved;
  struct LibraryRecord *library;
  const char *part_read, *part_write;
  DeclarationBytes saved_declarations;
  Node *declarations;     /* Explicit C declarations, parsed once at discovery. */
  SourceModule *types;    /* What declared_module() gives. */
  CImportCall *c_imports; /* The imports of a C file that is not complete yet. */
  struct ModuleEntry *next_waiting;
  struct ModuleEntry *next, *next_source;
} ModuleEntry;

#ifdef BATCH_C_IMPORTS
typedef struct PendingC {
  C99BatchInput *input;
  char *text;
  size_t length;
  struct PendingC *next;
} PendingC;
#endif

typedef struct ProjectFile {
  Source source;
  struct ProjectFile *next;
} ProjectFile;

typedef struct AmbientModule {
  const char *name;
  char *path;
  Node *tree, *shorthand;
  struct AmbientModule *next;
} AmbientModule;

typedef struct ImportCache {
  struct ModuleEntry *typed; /* The C file whose types are about to be loaded. */
  /* C files that were only read for their types, and how many others are not complete.
   * The next module to load is for the types of a C file when TYPES_ONLY is set. */
  struct ModuleEntry *waiting;
  unsigned incomplete;
  int types_only;
  ProjectFile *roots, *js_roots;
  Node *quoted_modules;
  AmbientModule *ambient;
  int no_emit, allow_ts_extensions;
  const char *js_query_path;
#ifdef BATCH_C_IMPORTS
  PendingC *pending[256];
#endif
  const char *project;
  int searched_project;
  int has_records;
  const char *modules;
  PackageSource *packages;
  ResolvedImport *imports[256];
  ModuleEntry *loaded[256];
  ModuleEntry *first_source, *last_source;
} ImportCache;

/* The package that owns a source file in the SDK's modules tree, by its
   manifest name. Frontends load compatibility adapters from there by path. */
static const char *sdk_package(Frontend *f, const char *path, size_t *prefix) {
  const char *root =
      f->compiler_root && *f->compiler_root ? f->compiler_root : getenv("ZIRAN_ROOT");
  if (!root || !*root) {
    return NULL;
  }
  ImportCache *cache = f->import_cache;
  if (!cache->modules) {
    char *tree = source_alloc(&f->arena, strlen(root) + sizeof "/modules");
    sprintf(tree, "%s/modules", root);
    char *modules = host_realpath(tree);
    if (!modules) {
      return NULL;
    }
    cache->modules = source_text(&f->arena, modules, strlen(modules));
    free(modules);
  }
  size_t n = strlen(cache->modules);
  const char *end = !strncmp(path, cache->modules, n) && path[n] == '/'
                        ? strchr(path + n + 1, '/')
                        : NULL;
  if (!end) {
    return NULL;
  }
  size_t length = (size_t)(end - path);
  for (PackageSource *s = cache->packages; s; s = s->next) {
    if (!strncmp(path, s->directory, length) && !s->directory[length]) {
      *prefix = length;
      return s->name;
    }
  }
  char *manifest = source_alloc(&f->arena, length + sizeof "/" PACKAGE_ROOT_MANIFEST);
  memcpy(manifest, path, length);
  strcpy(manifest + length, "/" PACKAGE_ROOT_MANIFEST);
  if (!package_exists(manifest)) {
    return NULL;
  }
  ZxValue name =
      package_field(f->runtime, package_json(f->runtime, &f->arena, manifest), "name");
  PackageSource *s = source_alloc(&f->arena, sizeof *s);
  s->name = package_string(f->runtime, &f->arena, name, "package name");
  s->directory = source_text(&f->arena, path, length);
  s->next = cache->packages;
  cache->packages = s;
  *prefix = length;
  return s->name;
}

/* Keep filesystem paths for resolution and diagnostics. Only the serialized
   identity uses the most specific package root instead of the build layout. */
static const char *module_id(Frontend *f, const char *path) {
  const char *package = NULL;
  size_t prefix = 0;
  for (PackageSource *s = f->package_sources; s; s = s->next) {
    size_t n = strlen(s->directory);
    if (n > prefix && !strncmp(path, s->directory, n) && path[n] == '/') {
      package = s->name;
      prefix = n;
    }
  }
  if (package) {
    return package_id(f, package, path + prefix);
  }
  /* A package's own files keep one identity in the images of all its entries. */
  prefix = f->package_entry ? strlen(f->package_root) : 0;
  if (prefix && !strncmp(path, f->package_root, prefix) && path[prefix] == '/') {
    return package_id(f, f->package_entry, path + prefix);
  }
  const char *base = f->entry_dir;
  size_t length = strlen(base);
  /* A package of the SDK has the same identity wherever the SDK sits, also inside the
   * entry folder. A program that belongs to the package counts from its own folder. */
  package = sdk_package(f, path, &prefix);
  int own =
      package && !strncmp(base, path, prefix) && (base[prefix] == '/' || !base[prefix]);
  if (package && !own) {
    return package_id(f, package, path + prefix);
  }
  if (!strncmp(path, base, length) && path[length] == '/') {
    return path + length + 1;
  }
  if (package) {
    return package_id(f, package, path + prefix);
  }
  size_t root = host_root_length(path);
  if (root != host_root_length(base) || strncmp(path, base, root)) {
    return path;
  }
  size_t common = 0;
  for (size_t i = 0; base[i] && path[i] && base[i] == path[i]; i++) {
    if (base[i] == '/') {
      common = i + 1;
    }
  }
  size_t parents = 0;
  for (const char *p = base + common; *p; p++) {
    if (*p == '/') {
      parents++;
    }
  }
  if (base[common]) {
    parents++;
  }
  size_t size = parents * 3 + strlen(path + common) + 1;
  char *out = source_alloc(&f->arena, size);
  for (size_t i = 0; i < parents; i++) {
    strcat(out, "../");
  }
  strcat(out, path + common);
  return out;
}

/* Unlike an entry's link ID, the source identity retains its extension. */
const char *frontend_module_file(Frontend *f, const SourceModule *module) {
  return module_id(f, module->path);
}

static uint32_t import_hash(const char *name) {
  uint32_t hash = 0;
  for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
    hash = hash * 31 + *p;
  }
  return hash;
}

/* Keep the same newest-first order as f->modules, including Lua files that
 * can be loaded both on demand and during initialization. */
static ModuleEntry **module_bucket(Frontend *f, const char *path) {
  ImportCache *cache = f->import_cache;
  size_t count = sizeof cache->loaded / sizeof *cache->loaded;
  return &cache->loaded[import_hash(path) % count];
}

/* Preserve the exact spelling, including symlink-sensitive .. components.
 * A file import may try extensions, but the importing file must exist as named. */
static ResolvedImport **import_slot(Frontend *f, const char *name, PackageImport kind,
                                    ImportDomain domain) {
  ImportCache *cache = f->import_cache;
  size_t count = sizeof cache->imports / sizeof *cache->imports;
  ResolvedImport **slot = &cache->imports[import_hash(name) % count];
  while (*slot && ((*slot)->domain != domain || (*slot)->kind != kind ||
                   strcmp((*slot)->name, name))) {
    slot = &(*slot)->next;
  }
  return slot;
}

static char *remember_import(Frontend *f, ResolvedImport **slot, const char *name,
                             char *path, PackageImport kind, ImportDomain domain) {
  ResolvedImport *item = source_alloc(&f->arena, sizeof *item);
  *item = (ResolvedImport){*slot, source_text(&f->arena, name, strlen(name)), path,
                           kind, domain};
  *slot = item;
  return path;
}

/* The SDK whose own library SOURCE is, unless the project supplies that package. */
static const char *library_sdk(Frontend *f, const char *source) {
  size_t length = 0;
  ResolvedImport **slot = import_slot(f, source, PACKAGE_SOURCE, IMPORTER_PATH);
  if (!*slot) {
    char *resolved = host_realpath(source);
    if (!resolved) {
      return NULL;
    }
    remember_import(f, slot, source, source_text(&f->arena, resolved, strlen(resolved)),
                    PACKAGE_SOURCE, IMPORTER_PATH);
    free(resolved);
  }
  const char *path = (*slot)->path;
  /* Ownership can change as package_sources grows during discovery. */
  for (PackageSource *s = f->package_sources; s; s = s->next) {
    size_t n = strlen(s->directory);
    if (!strncmp(path, s->directory, n) && path[n] == '/') {
      return NULL;
    }
  }
  if (!f->import_cache->searched_project) {
    f->import_cache->project = package_find_root(&f->arena, f->entry_dir);
    f->import_cache->searched_project = 1;
  }
  const char *project = f->import_cache->project;
  size_t n = project ? strlen(project) : 0;
  if (!project || (!strncmp(path, project, n) && path[n] == '/') ||
      !sdk_package(f, path, &length)) {
    return NULL;
  }
  return f->compiler_root && *f->compiler_root ? f->compiler_root
                                               : getenv("ZIRAN_ROOT");
}

static char *regular_file(const char *name) {
  char *resolved = host_realpath(name);
  HostFileInfo status;
  if (resolved && (host_stat(resolved, 1, &status) || status.kind != HOST_FILE)) {
    free(resolved);
    return NULL;
  }
  return resolved;
}

static char *c_module(char *candidate, size_t stem) {
  strcpy(candidate + stem, ".c");
  return regular_file(candidate);
}

/* Generated declarations describe the neighboring C module. Even a project
 * with noEmit can be run or packaged, so bind its actual exports. */
static char *declaration_or_c_module(char *candidate, size_t stem) {
  strcpy(candidate + stem, ".d.ts");
  char *declaration = regular_file(candidate);
  if (!declaration) {
    return NULL;
  }
  char *implementation = c_module(candidate, stem);
  if (!implementation) {
    return declaration;
  }
  free(declaration);
  return implementation;
}

/* A static TypeScript import can name the emitted JavaScript file. Look up
 * its implementation first, preserving the original spelling for the cache.
 * A declaration file cannot provide an executable module. */
static char *typed_implementation(char *candidate, const char *name) {
  ScriptFile source = script_file(name);
  ScriptFile replacement = script_files[source].implementation;
  if (!replacement) {
    return NULL;
  }
  char *suffix = strrchr(candidate, '.');
  if (suffix - candidate >= 2 && !strncmp(suffix - 2, ".d", 2)) {
    return NULL;
  }
  strcpy(suffix, script_files[replacement].extension);
  char *resolved = regular_file(candidate);
  if (!resolved && replacement == FILE_TS) {
    strcpy(suffix, script_files[FILE_TSX].extension);
    resolved = regular_file(candidate);
  }
  strcpy(suffix, script_files[source].extension);
  return resolved;
}

/* The entry and ambient declarations report errors normally. A checked JS
 * sibling contributes declarations only. Its syntax errors belong to its own
 * check, so restore the enclosing diagnostics and parser state on either exit. */
static Node *parse_script_source(Source *s, int website, int sibling) {
  Arena *arena = s->arena;
  jmp_buf trial, *outer = arena->trial;
  int silent = arena->trial_silent, checked = arena->check_js;
  size_t count = arena->diagnostic_count;
  Node *tree;
  if (sibling) {
    arena->trial = &trial;
    arena->trial_silent = 1;
    /* Mode 1 reads syntax only. Mode 2 also collects JSDoc declarations. */
    arena->check_js = sibling == 2 && checked;
    if (setjmp(trial)) {
      tree = NULL;
      goto restore;
    }
  }
  tree = source_parse(s, website);
  if (!sibling) {
    return tree;
  }
restore:
  arena->trial = outer;
  arena->trial_silent = silent;
  arena->check_js = checked;
  if (arena->diagnostic_count != count) {
    source_discard_diagnostics(arena, count);
  }
  return tree;
}

#include "typescript_modules.h"

static char *resolve_request(Frontend *f, SourceModule *from, Node *node,
                             const char *name, int source, int allow_missing) {
  if (name[0] != '.' && !host_absolute(name)) {
    PackageImport kind = PACKAGE_SOURCE;
    if (!source) {
      kind = PACKAGE_RESOURCE;
    } else if (node->flags & F_TYPE_ONLY) {
      kind = PACKAGE_TYPES;
    }
    const char *sdk = library_sdk(f, from->path);
    if (!source) {
      return sdk ? package_resolve_sdk(f, name, kind, sdk)
                 : package_resolve(f, name, kind);
    }
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
    int checked_js = f->arena.check_js &&
                     frontend_script_kind(from->path) == SCRIPT_JS && !from->script;
    if (!sdk && f->import_cache->no_emit &&
        (frontend_script_kind(from->path) == SCRIPT_TYPED || checked_js) &&
        !(node->flags & F_ASYNC) && !package_has_mapping(f, name)) {
      char *project = project_module(f, name);
      if (project) {
        check_import_extension(f, node, name);
        return project;
      }
      if (!strchr(name, '/') || name[0] == '@' ||
          frontend_script_kind(name) == SCRIPT_TYPED) {
        if (allow_missing && !(checked_js && node->kind == N_IMPORT)) {
          return NULL;
        }
        source_error(
            node->source, node->start,
            "TS2307: Cannot find module '%s' or its corresponding type declarations.",
            name);
      }
    }
#endif
    ImportDomain domain = sdk ? SDK_IMPORT : PROJECT_IMPORT;
    ResolvedImport **slot = import_slot(f, name, kind, domain);
    if (*slot) {
      return (*slot)->path;
    }
    char *path =
        sdk ? package_resolve_sdk(f, name, kind, sdk) : package_resolve(f, name, kind);
    return remember_import(f, slot, name, path, kind, domain);
  }
  if (name[0] != '.' && !source) {
    source_error(node->source, node->start, "module imports must be relative: %s",
                 name);
  }
  const char *slash = strrchr(from->path, '/');
  size_t dir = host_absolute(name) ? 0 : (size_t)(slash - from->path) + 1;
  size_t length = dir + strlen(name);
  size_t n = length + sizeof "/index.d.ts";
  char local[256];
  char *candidate = n <= sizeof local ? local : source_alloc(&f->arena, n);
  memcpy(candidate, from->path, dir);
  strcpy(candidate + dir, name);
  /* Dynamic requests need an exact file. Never reuse an extension search
   * for them or for resources. */
  int dynamic =
      (node->flags & F_ASYNC) && (!node->items || (node->flags & F_IMPORT_DEFER));
  int typed = frontend_script_kind(from->path) == SCRIPT_TYPED;
  /* A typed noEmit project checks the source behind a dynamic .js request
   * just as it does for a static import. Runtime requests still need the
   * exact target. */
  int substitute = source &&
                   (!(node->flags & F_ASYNC) || (typed && f->arena.check_project)) &&
                   (typed || (f->arena.check_js && frontend_javascript(from) &&
                              frontend_script_kind(from->source.path)));
  ImportDomain domain = substitute ? TYPED_FILE_IMPORT : FILE_IMPORT;
  ResolvedImport **slot = NULL;
  if (source && !dynamic) {
    slot = import_slot(f, candidate, PACKAGE_SOURCE, domain);
    if (*slot) {
      check_import_extension(f, node, name);
      return (*slot)->path;
    }
  }
  char *resolved = substitute ? typed_implementation(candidate, name) : NULL;
  if (!resolved) {
    resolved = regular_file(candidate);
  }
  /* Runtime dynamic targets require exact paths. A checked TypeScript
   * project also resolves extensionless dynamic imports against sources. */
  if (!resolved && dynamic && !(typed && f->arena.diagnostic_root)) {
    return NULL;
  }
  if (!resolved && source) {
    strcpy(candidate + length, script_files[FILE_TS].extension);
    resolved = host_realpath(candidate);
    if (!resolved) {
      strcpy(candidate + length, script_files[FILE_TSX].extension);
      resolved = host_realpath(candidate);
    }
    if (!resolved && (typed || substitute) && f->import_cache->no_emit) {
      resolved = declaration_or_c_module(candidate, length);
    }
    if (!resolved) {
      strcpy(candidate + length, "/index.ts");
      resolved = host_realpath(candidate);
    }
    if (!resolved && (typed || substitute) && f->import_cache->no_emit) {
      strcpy(candidate + length, "/index");
      resolved = declaration_or_c_module(candidate, length + strlen("/index"));
    }
    if (!resolved && substitute && f->arena.check_js && f->import_cache->no_emit) {
      strcpy(candidate + length, script_files[FILE_JS].extension);
      resolved = regular_file(candidate);
      if (!resolved) {
        strcpy(candidate + length, "/index.js");
        resolved = regular_file(candidate);
      }
    }
    if (!resolved) {
      resolved = c_module(candidate, length);
    }
    if (!resolved) {
      strcpy(candidate + length, "/index");
      resolved = c_module(candidate, length + strlen("/index"));
    }
  }
  int doc_import = f->import_cache->no_emit && f->arena.check_js &&
                   frontend_script_kind(from->path) == SCRIPT_JS &&
                   node->kind == N_IMPORT && (node->flags & F_TYPE_ONLY);
  if (!resolved && allow_missing && !doc_import) {
    return NULL;
  }
  if (!resolved && source && (typed || doc_import)) {
    source_error(
        node->source, node->start,
        "TS2307: Cannot find module '%s' or its corresponding type declarations.",
        name);
  }
  if (!resolved) {
    source_error(node->source, node->start, "module or resource does not exist: %s",
                 name);
  }
  char *path = source_text(&f->arena, resolved, strlen(resolved));
  free(resolved);
  if (source) {
    check_import_extension(f, node, name);
  }
  if (slot) {
    candidate[length] = 0;
    return remember_import(f, slot, candidate, path, PACKAGE_SOURCE, domain);
  }
  return path;
}

static char *resolve_path(Frontend *f, SourceModule *from, Node *node, const char *name,
                          int source) {
  return resolve_request(f, from, node, name, source, 0);
}

const char *frontend_asset_path(Frontend *f, Node *node, const char *name) {
  SourceModule from = {
      .path = source_text(&f->arena, node->source->path, strlen(node->source->path))};
  return resolve_path(f, &from, node, name, 0);
}

static int pattern_matches(const char *pattern, const char *name) {
  const char *star = strchr(pattern, '*');
  if (!star) {
    return !strcmp(pattern, name);
  }
  size_t before = star - pattern, after = strlen(star + 1), length = strlen(name);
  return length >= before + after && !strncmp(pattern, name, before) &&
         !strcmp(name + length - after, star + 1);
}

/* Whether a `declare module` block for NAME in FILE exports a number. */
static int declares_number(Frontend *f, const char *file, const char *name) {
  Source source = {.path = file, .arena = &f->arena};
  source.text = frontend_read_source(f, file, &source.length);
  Lexer l = {.source = &source};
  lex_next(&l);
  while (l.token.kind != TOK_END) {
    if (!token_take(&l, "declare") || !token_take(&l, "module") ||
        l.token.kind != TOK_STRING) {
      lex_next(&l);
      continue;
    }
    int matches = pattern_matches(l.token.text, name);
    lex_next(&l);
    if (!token_take(&l, "{")) {
      continue;
    }
    const char *number = NULL, *exported = NULL;
    for (size_t depth = 1; depth && l.token.kind != TOK_END;) {
      if (token_take(&l, "const")) {
        const char *binding = l.token.text;
        lex_next(&l);
        if (token_take(&l, ":") && token_take(&l, "number")) {
          number = binding;
        }
      } else if (token_take(&l, "export")) {
        if (token_take(&l, "default") || token_take(&l, "=")) {
          exported = l.token.text;
        }
      } else {
        depth += token_is(&l, "{");
        depth -= token_is(&l, "}");
        lex_next(&l);
      }
    }
    if (matches) {
      return number && exported && !strcmp(number, exported);
    }
  }
  return 0;
}

/* React Native projects describe imported files in a declaration file, and its
 * packager gives them numbers. Look beside the module and up to the folder that
 * holds the project's own configuration. */
static int number_asset(Frontend *f, SourceModule *m, const char *name) {
  static const char *const markers[] = {"tsconfig.json", "package.json", "ziran.toml"};
  char *folder = source_text(&f->arena, m->path, strlen(m->path));
  while (host_parent(folder)) {
    char **names = NULL;
    int count = host_list(folder, &names), found = 0, root = 0;
    for (int i = 0; i < count; i++) {
      for (size_t k = 0; k < sizeof markers / sizeof *markers; k++) {
        root |= !strcmp(names[i], markers[k]);
      }
      if (!found && ends(names[i], ".d.ts")) {
        size_t size = strlen(folder) + strlen(names[i]) + 2;
        char *file = source_alloc(&f->arena, size);
        snprintf(file, size, "%s/%s", folder, names[i]);
        found = declares_number(f, file, name);
      }
      free(names[i]);
    }
    free(names);
    if (found || root || count < 0) {
      return found;
    }
  }
  return 0;
}

static void prepare_c_module(Frontend *, SourceModule *, int);
static void lower_c_module(Frontend *, SourceModule *);

static void lower_tree(Frontend *f, SourceModule *m) {
  CompilerProfile phase;
  compiler_profile_enter(&phase, "frontend.lower", m->path);
  frontend_exports(f, m);
  frontend_lower(f, m);
  compiler_profile_leave(&phase);
}

static void append_module(Frontend *f, SourceModule *m) {
  ZxProgram *p = &f->runtime->program;
  m->index = p->module_count++;
  /* Registry order follows discovery. Record dependency order as indices are
   * assigned, including late imports. Binary images already contain lowered
   * code, and type-only imports join this list only if promoted to runtime. */
  ImportCache *cache = f->import_cache;
  ModuleEntry *entry = (ModuleEntry *)m; /* module is the first member. */
  if (m->c99) {
    entry->prepare = prepare_c_module;
    entry->lower = lower_c_module;
  } else if (m->tree) {
    entry->lower = lower_tree;
  } else if (language_direct(m)) {
    entry->lower = m->language->lower;
  }
  if (cache->last_source) {
    cache->last_source->next_source = entry;
  } else {
    cache->first_source = entry;
  }
  cache->last_source = entry;
  p->modules = grow(p->modules, p->module_count, sizeof *p->modules);
  memset(&p->modules[m->index], 0, sizeof *p->modules);
  const char *file = frontend_module_file(f, m), *identity = file;
  if (!m->next && !strchr(file, '/')) {
    const char *dot = strrchr(file, '.');
    if (dot && dot != file) {
      identity = source_text(&f->arena, file, dot - file);
    }
  }
  if (m->file_only) {
    /* The program can also have an ordinary module of this file. */
    char *copy = source_alloc(&f->arena, strlen(file) + sizeof "#file");
    sprintf(copy, "%s#file", file);
    identity = copy;
  }
  uint32_t id = frontend_name(f, identity);
  p->modules[m->index].id = id;
  /* Only the root has a different source spelling. Pure output entries
   * have no source frames observable by a compatibility library. */
  int traced =
      language_direct(m) || m->c99 ||
      (m->tree && !m->tree->neutral_output && m->language && m->language->trace_source);
  p->modules[m->index].source = traced ? frontend_name(f, file) : id;
  p->modules[m->index].slots = m->pending_slots;
  /* A compiled image can include a class or package file now supplied by source.
   * Keep the original module until its global references can be relocated. */
  if ((m->language && m->language->replace_binary_classes) ||
      !strncmp(file, PACKAGE_ID, sizeof(PACKAGE_ID) - 1)) {
    for (int i = 0; i < m->index; i++) {
      if (p->modules[i].id == id) {
        frontend_bind_package(f, i, m);
      }
    }
  }
}

/* Package IDs already identify the same module across independently built
 * images. Rebase only filesystem IDs, even if their source is no longer present. */
static uint32_t binary_module_id(Frontend *f, SourceModule *m, ZxValue id) {
  char *name = zx_to_utf8(f->runtime, id);
  if (!strncmp(name, PACKAGE_ID, sizeof(PACKAGE_ID) - 1)) {
    const char *package = name + sizeof(PACKAGE_ID) - 1;
    if (!strncmp(package, "ziran/lua/", 10) || !strcmp(name, METHOD_LIST_ID) ||
        !strcmp(name, LIBRARY_START_ID) ||
        !strcmp(package, "ziran/javascript/operands.c") ||
        !strcmp(package, "ziran/javascript/operators.c") ||
        !strcmp(package, "ziran/javascript/parents.c") ||
        !strcmp(package, "ziran/javascript/string-number.c")) {
      /* Each image holds only the parts of the Lua library, of the operator rules
         and of the shared parents its program uses, and lists only its own methods,
         so two copies differ. Every image keeps its own. */
      char *own = source_alloc(&f->arena, strlen(name) + strlen(m->path) + 2);
      sprintf(own, "%s?%s", name, m->path);
      uint32_t index = frontend_name(f, own);
      free(name);
      return index;
    }
    uint32_t index = frontend_name(f, name);
    free(name);
    return index;
  }
  const char *origin = m->image_origin;
  size_t base = (size_t)(strrchr(origin, '/') - origin);
  char *joined = source_alloc(&f->arena, base + strlen(name) + 2);
  if (host_absolute(name)) {
    strcpy(joined, name);
  } else {
    memcpy(joined, origin, base);
    joined[base] = '/';
    strcpy(joined + base + 1, name);
  }
  free(name);
  char *path = source_alloc(&f->arena, strlen(joined) + 2), *save;
  host_normalize(joined);
  size_t root = host_root_length(joined), length = root;
  memcpy(path, joined, root);
  for (char *part = strtok_r(joined + root, "/", &save); part;
       part = strtok_r(NULL, "/", &save)) {
    if (!strcmp(part, ".")) {
      continue;
    }
    if (!strcmp(part, "..")) {
      while (length > root && path[length - 1] != '/') {
        length--;
      }
      if (length > root) {
        length--;
      }
      continue;
    }
    if (length > root) {
      path[length++] = '/';
    }
    size_t count = strlen(part);
    memcpy(path + length, part, count);
    length += count;
  }
  path[length] = 0;
  /* A loose image's filesystem IDs live in that image's namespace: scoping
     them by the image path keeps the imported modules distinct from the
     importing program's own modules even when both carry the same entry
     name, while repeated imports of one image still share their modules. */
  const char *identity = module_id(f, path);
  char *scoped = source_alloc(&f->arena, strlen(m->path) + strlen(identity) + 2);
  sprintf(scoped, "%s?%s", m->path, identity);
  /* The absolute image path stays in the ID: relative IDs from two images
     in different directories could otherwise read as the same module. */
  return frontend_name(f, scoped);
}

static int binary_resource_equal(const ZxResource *a, const ZxResource *b) {
  return a->length == b->length && !strcmp(a->mime, b->mime) &&
         !memcmp(a->bytes, b->bytes, a->length);
}

static void binary_conflict(Frontend *f, SourceModule *m, uint32_t module,
                            const char *detail) {
  ZxProgram *p = &f->runtime->program;
  char *name = zx_to_utf8(f->runtime, p->strings[p->modules[module].id]);
  source_error(&m->source, 0,
               "conflicting compiled copies of a shared module: %s (%s); %s holds the "
               "other copy, update both packages",
               name, detail, frontend_image_of(f, module));
}

/* The merge remaps descriptor names through the import's string map. The
   reader guarantees every name position indexes the image's string table. */
static uint32_t binary_string_ref(void *ctx, uint32_t index) {
  return ((uint32_t *)ctx)[index];
}

/* Whether two module IDs name the same file: a library that every image keeps for
 * itself carries the path of its image after "?" (binary_module_id). */
static int same_library(const ZxHeap *a, const ZxHeap *b) {
  for (size_t i = 0;; i++) {
    int end = i == a->length || a->text[i] == '?';
    if (end || i == b->length || b->text[i] == '?') {
      return end && (i == b->length || b->text[i] == '?');
    }
    if (a->text[i] != b->text[i]) {
      return 0;
    }
  }
}

/* Whether function A of P and function B of the image Q are the same one in two
 * copies of such a library. */
static int same_library_function(const ZxProgram *p, uint32_t a, const ZxProgram *q,
                                 uint32_t b, const uint32_t *strings) {
  const ZxFunction *first = &p->functions[a], *second = &q->functions[b];
  return first->name == strings[second->name] && first->arity == second->arity &&
         first->length == second->length &&
         same_library(p->strings[p->modules[first->module].id].heap,
                      q->strings[q->modules[second->module].id].heap);
}

/* The name under which MODULE exports SLOT, or UINT32_MAX. */
static uint32_t exported_name(const ZxModule *module, uint32_t slot) {
  for (uint32_t i = 0; i < module->export_count; i++) {
    if (module->exports[i].slot == slot) {
      return module->exports[i].name;
    }
  }
  return UINT32_MAX;
}

/* Whether A and B, a module and a slot each, are the same variable. A module of
 * another package can stand twice in the table: from an image read before its source
 * was loaded and from one read after. Both end up bound to that source, so the
 * identity counts, not the number. Copies of a library hold different parts of it, so
 * there only the exported name counts. */
static int same_global(const ZxProgram *p, const uint32_t *a, const uint32_t *b) {
  const ZxModule *first = &p->modules[a[0]], *second = &p->modules[b[0]];
  if (first->id == second->id) {
    return a[1] == b[1];
  }
  uint32_t name = exported_name(first, a[1]);
  return name != UINT32_MAX && name == exported_name(second, b[1]) &&
         same_library(p->strings[first->id].heap, p->strings[second->id].heap);
}

/* Compares A of P with B, which came from RAW in the image Q. */
static int same_operands(const ZxProgram *p, ZxInstruction *a, const ZxInstruction *b,
                         const ZxProgram *q, const ZxInstruction *raw,
                         const uint32_t *strings) {
  uint32_t module = a->op == ZX_OP_GLOBAL_GET   ? 1
                    : a->op == ZX_OP_GLOBAL_SET ? 0
                                                : a->count;
  if (module < a->count && !same_global(p, a->args + module, b->args + module)) {
    return 0;
  }
  const uint32_t *function = zx_function_operand(a->op, a->args, a->count);
  for (uint32_t i = 0; i < a->count; i++) {
    if (a->args[i] != b->args[i] && i != module && i != module + 1 &&
        (function != a->args + i ||
         !same_library_function(p, *function, q, raw->args[i], strings))) {
      return 0;
    }
  }
  return 1;
}

/* Remembers module INDEX of an imported image when it has the entries for reading
 * Lua tables, so that this program's property accesses use them. */
static void lua_table_access(Frontend *f, SourceModule *image, uint32_t index,
                             SourceModule *source) {
  static const char *const names[] = {"foreign_table", "foreign_get",  "foreign_has",
                                      "foreign_set",   "foreign_list", "foreign_view"};
  if (source) {
    if (source->scope && frontend_find(source->scope, names[0], 0)) {
      f->lua_tables = source;
    }
    return;
  }
  ZxProgram *p = &f->runtime->program;
  const ZxModule *module = &p->modules[index];
  uint32_t slots[sizeof names / sizeof *names];
  for (size_t k = 0; k < sizeof names / sizeof *names; k++) {
    uint32_t name = frontend_name(f, names[k]), e = 0;
    while (e < module->export_count && module->exports[e].name != name) {
      e++;
    }
    if (e == module->export_count) {
      if (!strcmp(names[k], "foreign_view")) {
        /* Preserve ordinary reads from previously encoded libraries. Only a
         * consumer requiring enumeration needs the additional export. */
        slots[k] = UINT32_MAX;
        continue;
      }
      return;
    }
    slots[k] = module->exports[e].slot;
  }
  SourceModule *library = source_alloc(&f->arena, sizeof *library);
  library->path = image->path;
  library->index = (int)index;
  library->source = image->source;
  library->scope = frontend_scope(f, NULL, NULL);
  for (size_t k = 0; k < sizeof names / sizeof *names; k++) {
    if (slots[k] == UINT32_MAX) {
      continue;
    }
    Node *n = source_node(&image->source, N_NAME, 0);
    n->text = names[k];
    Symbol *symbol = frontend_declare(f, library->scope, names[k], n, 0);
    symbol->slot = slots[k];
    symbol->module = library;
  }
  f->lua_tables = library;
}

/* What an image's own parents of plain values have, the program's need too. */
static void image_prototypes(Frontend *f, const ZxImageParent *parent,
                             const uint32_t *strings) {
  static const struct {
    int prototype;
    uint32_t kind;
    const char *name; /* Of one of the methods, NULL where the names tell nothing. */
  } parts[] = {{PROTOTYPE_OBJECT, 1, "hasOwnProperty"},
               {PROTOTYPE_FUNCTION, 3, "apply"},
               {PROTOTYPE_WRAPPER, 7, "valueOf"},
               {PROTOTYPE_WRAPPER, 10, "valueOf"},
               {PROTOTYPE_WRAPPER, 11, "valueOf"},
               {PROTOTYPE_SYMBOL, 11, NULL},
               {PROTOTYPE_BIG, 10, NULL}};

  for (size_t i = 0; i < sizeof parts / sizeof *parts; i++) {
    int has = parts[i].kind == parent->kind && !parts[i].name;
    for (uint32_t j = 0; parts[i].kind == parent->kind && j < parent->name_count; j++) {
      has |=
          parts[i].name && strings[parent->names[j]] == frontend_name(f, parts[i].name);
    }
    if (has) {
      frontend_ask_prototype(f, UINT32_MAX, parts[i].prototype);
    }
  }
}

static void binary_module(Frontend *f, SourceModule *m, ZxRuntime *given) {
  ZxRuntime local = {0};
  ZxRuntime *input = given ? given : &local;
  if (!given) {
    zx_load_file(input, m->path);
  }
  SourceModule **targets = frontend_package_imports(f, input);
  ZxProgram *p = &f->runtime->program, *q = &input->program;
  uint32_t *strings = source_alloc(&f->arena, q->string_count * sizeof *strings);
  for (uint32_t i = 0; i < q->string_count; i++) {
    strings[i] =
        frontend_units(f, q->strings[i].heap->text, q->strings[i].heap->length);
  }
  /* Imported types ride their image's descriptor table: the table merges
     into this program's with string references remapped, so the built
     image stays self-contained and its exports can name imported shapes. */
  uint32_t descriptor_base = p->descriptor_words;
  type_records_merge(p, q, binary_string_ref, strings);
  uint32_t mb = p->module_count, fb = p->function_count, rb = p->resource_count;
  uint32_t *modules = source_alloc(&f->arena, q->module_count * sizeof *modules);
  uint32_t *functions = source_alloc(&f->arena, q->function_count * sizeof *functions);
  for (uint32_t i = 0; i < q->module_count; i++) {
    uint32_t id = targets[i] ? strings[q->modules[i].id]
                             : binary_module_id(f, m, q->strings[q->modules[i].id]);
    uint32_t index = targets[i] ? p->module_count : 0;
    while (index < p->module_count && p->modules[index].id != id) {
      index++;
    }
    /* The source can also precede the client in the import list. Only
     * inspect source modules when an embedded dependency actually collided. */
    if (index < p->module_count) {
      for (SourceModule *src = f->modules; src; src = src->next) {
        if (src->index >= 0 && p->modules[src->index].id == id &&
            !ends(src->path, ".zx")) {
          targets[i] = src;
          index = p->module_count;
          break;
        }
      }
    }
    if (targets[i]) {
      frontend_bind_package(f, index, targets[i]);
    }
    modules[i] = index;
    if (index == p->module_count) {
      p->module_count++;
      p->modules = grow(p->modules, p->module_count, sizeof *p->modules);
      p->modules[index] = (ZxModule){.id = id};
    }
  }
  for (uint32_t i = 0; i < q->function_count; i++) {
    uint32_t module = q->functions[i].module, index = 0;
    if (modules[module] < mb) {
      uint32_t ordinal = 0;
      for (uint32_t j = 0; j < i; j++) {
        ordinal += q->functions[j].module == module;
      }
      for (; index < fb; index++) {
        if (p->functions[index].module == modules[module]) {
          if (!ordinal) {
            break;
          }
          ordinal--;
        }
      }
      if (index == fb) {
        binary_conflict(f, m, modules[module], "missing function");
      }
    } else {
      index = p->function_count++;
    }
    functions[i] = index;
  }
  /* The image's classes get kinds of the program; a file that two images share
   * keeps the kind that its first copy got. Kinds below 128 mean the same in
   * every image. */
  uint32_t *old_kinds =
      source_alloc(&f->arena, (q->parent_count + 1) * sizeof *old_kinds);
  uint32_t *new_kinds =
      source_alloc(&f->arena, (q->parent_count + 1) * sizeof *new_kinds);
  for (uint32_t i = 0; i < q->parent_count; i++) {
    const ZxImageParent *parent = &q->parents[i];
    image_prototypes(f, parent, strings);
    uint32_t init = functions[parent->initializer], kind = 0, base = parent->base;
    for (uint32_t j = 0; j < i; j++) {
      if (old_kinds[j] == base) {
        base = new_kinds[j];
      }
    }
    for (uint32_t j = 0; j < p->parent_count; j++) {
      if (p->parents[j].initializer == init ||
          (parent->kind < PARENTS_FIRST_CLASS && p->parents[j].kind == parent->kind)) {
        /* The program names the parents of plain values itself in the end. */
        if (p->parents[j].initializer != init && parent->kind >= PARENTS_FIRST_CLASS) {
          binary_conflict(f, m, q->functions[parent->initializer].module,
                          "the function that makes a parent");
        }
        kind = p->parents[j].kind;
      }
    }
    if (!kind) {
      uint32_t *names =
          source_alloc(&f->arena, (parent->name_count + 1) * sizeof *names);
      for (uint32_t j = 0; j < parent->name_count; j++) {
        names[j] = strings[parent->names[j]];
      }
      kind = parent->kind < PARENTS_FIRST_CLASS ? parent->kind : parents_new_kind(p);
      parents_add(p, kind, init, base, names, parent->name_count);
    }
    old_kinds[i] = parent->kind;
    new_kinds[i] = kind;
  }
  for (uint32_t i = 0; i < q->module_count; i++) {
    ZxModule *old = &p->modules[modules[i]], value = q->modules[i];
    value.source = value.source == value.id ? old->id : strings[value.source];
    value.id = old->id;
    value.init = functions[value.init];
    value.globals = NULL;
    if (modules[i] < mb && (old->slots != value.slots || old->init != value.init ||
                            old->export_count != value.export_count)) {
      binary_conflict(f, m, modules[i], "module layout");
    }
    if (modules[i] < mb) {
      uint32_t before = 0, incoming = 0;
      for (uint32_t j = 0; j < fb; j++) {
        before += p->functions[j].module == modules[i];
      }
      for (uint32_t j = 0; j < q->function_count; j++) {
        incoming += q->functions[j].module == i;
      }
      if (before != incoming) {
        binary_conflict(f, m, modules[i], "function count");
      }
    }
    value.exports =
        calloc(value.export_count ? value.export_count : 1, sizeof *value.exports);
    if (!value.exports) {
      zx_error("out of memory");
    }
    for (uint32_t j = 0; j < value.export_count; j++) {
      value.exports[j] = q->modules[i].exports[j];
      value.exports[j].name = strings[value.exports[j].name];
      if (value.exports[j].descriptor != UINT32_MAX) {
        value.exports[j].descriptor += descriptor_base;
      }
      if (modules[i] < mb && (old->exports[j].name != value.exports[j].name ||
                              old->exports[j].slot != value.exports[j].slot ||
                              old->exports[j].type != value.exports[j].type)) {
        binary_conflict(f, m, modules[i], "export layout");
      }
    }
    if (modules[i] < mb) {
      if ((old->types == NULL) != (value.types == NULL) ||
          (old->types && memcmp(old->types, value.types, value.slots))) {
        binary_conflict(f, m, modules[i], "module slot types");
      }
      free(value.exports);
    } else {
      if (value.types) {
        unsigned char *types = malloc(value.slots ? value.slots : 1);
        if (!types) {
          zx_error("out of memory");
        }
        memcpy(types, value.types, value.slots);
        value.types = types;
      }
      *old = value;
    }
  }
  p->functions = grow(p->functions, p->function_count, sizeof *p->functions);
  for (uint32_t i = 0; i < q->function_count; i++) {
    ZxFunction value = q->functions[i];
    value.name = strings[value.name];
    value.module = modules[value.module];
    zx_link_debug_strings(&value, strings, q->string_count, 1);
    value.types = NULL;
    value.parameters = malloc(value.arity ? value.arity : 1);
    if (!value.parameters) {
      zx_error("out of memory");
    }
    memcpy(value.parameters, q->functions[i].parameters, value.arity);
    if (value.signature) {
      value.signature = malloc((size_t)value.arity + 1);
      if (!value.signature) {
        zx_error("out of memory");
      }
      memcpy(value.signature, q->functions[i].signature, (size_t)value.arity + 1);
    }
    /* The editable copy below owns each instruction's operands separately. */
    value.packed_operands = 0;
    value.code = calloc(value.length, sizeof *value.code);
    if (!value.code) {
      zx_error("out of memory");
    }
    if (value.code_lines) {
      size_t size = value.length * sizeof *value.code_lines;
      value.code_lines = malloc(size);
      if (!value.code_lines) {
        zx_error("out of memory");
      }
      memcpy(value.code_lines, q->functions[i].code_lines, size);
    }
    for (uint32_t j = 0; j < value.length; j++) {
      ZxInstruction op = q->functions[i].code[j];
      op.args = malloc(op.count * sizeof *op.args);
      if (!op.args) {
        zx_error("out of memory");
      }
      memcpy(op.args, q->functions[i].code[j].args, op.count * sizeof *op.args);
      uint32_t *a = op.args;
      frontend_link_strings(op, strings, q->string_count, 1);
      if (op.op == ZX_OP_RESOURCE) {
        a[1] += rb;
      }
      uint32_t *function = zx_function_operand(op.op, a, op.count);
      if (function) {
        *function = functions[*function];
      }
      if (op.op == ZX_OP_GLOBAL_GET) {
        a[1] = modules[a[1]];
      }
      if (op.op == ZX_OP_GLOBAL_SET) {
        a[0] = modules[a[0]];
      }
      value.code[j] = op;
    }
    if (q->parent_count) {
      zx_link_kinds(&value, old_kinds, new_kinds, q->parent_count);
    }
    if (functions[i] < fb) {
      ZxFunction *old = &p->functions[functions[i]];
      if (old->name != value.name || old->module != value.module ||
          old->arity != value.arity || old->result != value.result ||
          old->captures != value.captures || old->locals != value.locals ||
          old->registers != value.registers || old->length != value.length ||
          memcmp(old->parameters, value.parameters, value.arity)) {
        char detail[512];
        char *before_name = zx_to_utf8(f->runtime, p->strings[old->name]);
        char *incoming_name = zx_to_utf8(f->runtime, p->strings[value.name]);
        snprintf(detail, sizeof detail,
                 "function metadata %s/%s: arity %u/%u, result %u/%u, captures %u/%u, "
                 "locals %u/%u, registers %u/%u, length %u/%u",
                 before_name, incoming_name, old->arity, value.arity, old->result,
                 value.result, old->captures, value.captures, old->locals, value.locals,
                 old->registers, value.registers, old->length, value.length);
        free(before_name);
        free(incoming_name);
        binary_conflict(f, m, value.module, detail);
      }
      for (uint32_t j = 0; j < value.length; j++) {
        ZxInstruction *a = &old->code[j], *b = &value.code[j];
        if (a->op != b->op || a->count != b->count) {
          binary_conflict(f, m, value.module, "instruction shape");
        }
        if (a->op == ZX_OP_RESOURCE) {
          if (a->args[0] != b->args[0] ||
              !binary_resource_equal(&p->resources[a->args[1]],
                                     &q->resources[b->args[1] - rb])) {
            binary_conflict(f, m, value.module, "resource contents");
          }
        } else if (!same_operands(p, a, b, q, &q->functions[i].code[j], strings)) {
          binary_conflict(f, m, value.module, "instruction operands");
        }
        free(b->args);
      }
      free(value.code);
      free(value.code_lines);
      free(value.parameters);
      free(value.signature);
    } else {
      p->functions[functions[i]] = value;
      /* The debug tables moved along. All others stay with the image. */
      q->functions[i].debug_info = q->functions[i].debug_scope = NULL;
    }
  }
  if (q->resource_count) {
    p->resource_count += q->resource_count;
    p->resources = grow(p->resources, p->resource_count, sizeof *p->resources);
  }
  for (uint32_t i = 0; i < q->resource_count; i++) {
    ZxResource r = q->resources[i];
    r.mime = strdup(r.mime);
    r.bytes = malloc(r.length ? r.length : 1);
    if (!r.mime || !r.bytes) {
      zx_error("out of memory");
    }
    memcpy(r.bytes, q->resources[i].bytes, r.length);
    r.value = zx_void();
    p->resources[rb + i] = r;
  }
  for (uint32_t i = 0; i < q->module_count && !f->lua_tables; i++) {
    lua_table_access(f, m, modules[i], targets[i]);
  }
  m->index = modules[q->root];
  ZxModule *root = &p->modules[m->index];
  for (uint32_t i = 0; i < root->export_count; i++) {
    ZxExport *e = &root->exports[i];
    char *name = zx_to_utf8(f->runtime, p->strings[e->name]);
    Symbol *s = frontend_find(m->scope, name, 0);
    if (!s || !(s->declaration->flags & F_EXPORT)) {
      source_error(&m->source, 0, "binary export %s was not bound by its descriptor",
                   name);
    }
    free(name);
    s = frontend_resolve(s);
    s->slot = e->slot;
    s->module = m;
  }
  if (!given) {
    compiler_dispose(input);
  }
}

static SourceModule *load_module(Frontend *, const char *, Scope *, int, const char *);

/* Keep discovery interning in the same order for tree and direct emitters. */
static Node *declared_types(Frontend *f, SourceModule *m, C99 *c, Source *source) {
  ZxRuntime *runtime = f->runtime;
  TypeRecorder *records = type_records_start(runtime);
  Node *tree = ((ModuleEntry *)m)->declarations;
  if (tree) {
    type_records_tree(records, f, m, tree);
  }
  type_records_c99(records, f, m, c);
  uint32_t root_count = 0;
  /* Snapshot the declared roots before finish frees the capture map. */
  uint32_t *roots = type_records_declared(records, &root_count);
  ZxModule public = {0};
  for (CExport *e = c->exports; e; e = e->next) {
    uint32_t descriptor = type_records_signature(records, e->name);
    if (descriptor == UINT32_MAX) {
      continue;
    }
    public.exports =
        grow(public.exports, public.export_count + 1, sizeof *public.exports);
    public.exports[public.export_count++] = (ZxExport){
        .name = frontend_string(f, e->name, strlen(e->name)), .descriptor = descriptor};
  }
  type_records_finish(records);
  if (!root_count && !public.export_count) {
    free(roots);
    return NULL;
  }
  Node *result = NULL;
#ifndef ZIRAN_WITHOUT_TREE
  ZxRuntime view = {.program = runtime->program};
  view.program.modules = &public;
  view.program.module_count = 1;
  view.program.root = 0;
  result = type_records_declarations(f, &view, roots, root_count, source);
#else
  (void)source;
#endif
  free(public.exports);
  free(roots);
  return result;
}

/* A binary import binds its types from the image's descriptor table: the
   descriptors are the public type source for every consumer language, and
   no declaration file takes part. */
static void binary_types(Frontend *f, SourceModule *m, ZxRuntime *input) {
  m->image_origin = m->path;
  const char *origin = package_image_origin(f, m->path);
  if (origin) {
    m->image_origin = origin;
  }
  ZxProgram *q = &input->program;
  if (q->root >= q->module_count) {
    return;
  }
  ZxModule *root = &q->modules[q->root];
  m->type_exports = frontend_scope(f, m->scope, NULL);
  TypeViews *bound = type_records_bind(f, input, m->type_exports);
  for (uint32_t i = 0; i < root->export_count; i++) {
    ZxExport *e = &root->exports[i];
    char *name = zx_to_utf8(f->runtime, q->strings[e->name]);
    Type *t = type_records_bound(bound, e->descriptor);
    if (!t) {
      source_error(&m->source, 0,
                   "binary export %s carries no type descriptor; rebuild the "
                   "library with a current compiler",
                   name);
    }
    Node *n = source_node(&m->source, N_NAME, 0);
    n->text = source_text(&f->arena, name, strlen(name));
    n->flags = F_EXPORT;
    Symbol *s = frontend_declare(f, m->scope, n->text, n, 0);
    s->module = m;
    s->type = t;
    free(name);
  }
  type_records_unbind(bound);
}

/* The parser reads the members that an import names from the JSON module's
 * default value. Report the names that value lacks. */
static void check_json_members(SourceModule *m, Node *request, SourceModule *json) {
  Node *value = json->tree->items->a, *whole = request->items;
  while (whole && strncmp(whole->a->text, JSON_MODULE, strlen(JSON_MODULE))) {
    whole = whole->next;
  }
  for (Node *n = whole ? m->tree->items : NULL; n; n = n->next) {
    Node *read = n->kind == N_VARIABLES && n->items ? n->items->b : NULL;
    if (!read || read->kind != N_GET || read->a->kind != N_NAME ||
        strcmp(read->a->text, whole->a->text)) {
      continue;
    }
    Node *entry = value->kind == N_OBJECT ? value->items : NULL;
    while (entry && strcmp(entry->text, read->text)) {
      entry = entry->next;
    }
    if (!entry) {
      source_error(read->source, read->start, "TS2305: module %s does not export %s",
                   request->text, read->text);
    }
  }
}

// Type re-exports are visible to importers without creating lexical bindings or
// promoting their dependencies to runtime modules.
static Symbol *module_export(SourceModule *m, const char *name, int is_type) {
  Symbol *s =
      is_type && m->type_exports ? frontend_find(m->type_exports, name, 1) : NULL;
  if (s) {
    return s;
  }
  for (s = is_type ? NULL : scope_candidates(m->scope, name); s;
       s = m->scope->buckets ? s->bucket_next : s->next) {
    if (export_name(s) && !strcmp(s->name, name)) {
      return s;
    }
  }
  s = frontend_find(m->scope, name, is_type);
  if (!s || s->scope != m->scope ||
      ((m->tree || is_type) && !(s->declaration->flags & F_EXPORT))) {
    return NULL;
  }
  return s;
}

/* A module loaded only for its types declares class instance types in its
 * query scope. */
static Symbol *type_export(SourceModule *m, const char *name) {
  Symbol *s = module_export(m, name, 1);
  if (!s && m->scope->queries) {
    s = frontend_find(m->scope->queries, name, 1);
    if (s && (s->scope != m->scope->queries || !(s->declaration->flags & F_EXPORT))) {
      s = NULL;
    }
  }
  return s;
}

static SourceModule *declared_module(Frontend *, SourceModule *);

/* Whether M has the types that a C file declares. */
static int declares_c_types(const SourceModule *m) {
  return ends(m->path, "#types");
}

/* Where to look for a type of M. A C file that is still being read has its types in a
 * module of their own. */
static SourceModule *types_module(Frontend *f, SourceModule *m) {
  SourceModule *types = m->c99 && m->state != 2 ? declared_module(f, m) : NULL;
  return types ? types : m;
}

/* The value side of a class or an export type clause is visible to typeof,
 * even when we are only visiting the dependency for its declarations. */
static Symbol *query_export(SourceModule *m, const char *name) {
  Symbol *s = module_export(m, name, 0);
  if (!s && m->scope->queries) {
    Symbol *local = frontend_find(m->scope->queries, name, 0);
    if (local && local->scope == m->scope->queries &&
        (local->declaration->flags & F_EXPORT)) {
      s = local;
    }
  }
  if (!s && m->type_exports) {
    Symbol *query = frontend_find(m->type_exports, name, 0);
    if (query && query->scope == m->type_exports) {
      s = query;
    }
  }
  return s;
}

/* Imports inside quoted declarations belong to the declaration's block,
 * not the enclosing script. Bind export assignments to their imported value
 * after ordinary block binding, without exposing the alias to sibling blocks. */
static void bind_ambient_assignments(Frontend *f, SourceModule *m) {
  for (Node *block = m->tree->items; block; block = block->next) {
    if (!quoted_module(block) || block->kind != N_BLOCK) {
      continue;
    }
    for (Node *expr = block->items; expr; expr = expr->next) {
      /* The containing script checks the expression but owns no default
       * export slot. Only the separate ambient module publishes it. */
      if (expr->kind == N_EXPORT && (expr->flags & F_DEFAULT)) {
        expr->kind = N_EXPR;
        expr->flags &= ~(F_DEFAULT | F_EXPORT);
      }
      if (expr->kind != N_EXPR || !expr->a || expr->a->kind != N_NAME) {
        continue;
      }
      for (Node *n = block->items; n; n = n->next) {
        if (n->kind != N_IMPORT || (n->flags & F_TYPE_ONLY)) {
          continue;
        }
        for (Node *b = n->items; b; b = b->next) {
          if ((b->flags & F_TYPE_ONLY) || !strcmp(b->text, "*") ||
              strcmp(b->a->text, expr->a->text)) {
            continue;
          }
          const char *path = resolve_request(f, m, n, n->text, 1, 0);
          SourceModule *dep = load_module(f, path, f->builtins, 0, NULL);
          if (!query_export(dep, b->text) && !type_export(dep, b->text)) {
            source_error(b->source, b->start,
                         "TS2305: Module '%s' has no exported member '%s'.", n->text,
                         b->text);
          }
          /* The validated alias is declaration-only. It has no runtime slot. */
          expr->kind = N_EMPTY;
        }
      }
    }
  }
}

static void import_type_alias(Frontend *f, SourceModule *m, Node *binding,
                              const char *name, Symbol *original) {
  Symbol *existing = frontend_find(m->scope, name, 1);
  if (existing && existing->scope == m->scope && existing->declaration == binding) {
    return;
  }
  frontend_declare(f, m->scope, name, binding, 1)->alias = original;
}

/* A value import also brings the type exported under the same name, such as
 * the instance type of a class. */
static void import_instance_type(Frontend *f, SourceModule *m, SourceModule *dependency,
                                 Node *binding) {
  Symbol *instance = type_export(dependency, binding->text);
  if (instance) {
    import_type_alias(f, m, binding, binding->a->text, instance);
  }
}

/* The types a namespace exports are declared beside it as Namespace.Member.
 * Importing the namespace brings them under its local name. */
static void import_namespace_types(Frontend *f, SourceModule *m,
                                   SourceModule *dependency, Node *binding) {
  size_t prefix = strlen(binding->text);
  Scope *scopes[] = {dependency->scope, dependency->type_exports};
  for (size_t i = 0; i < 2; i++) {
    for (Symbol *s = scopes[i] ? scopes[i]->symbols : NULL; s; s = s->next) {
      if (s->is_type != 1 || strncmp(s->name, binding->text, prefix) ||
          s->name[prefix] != '.') {
        continue;
      }
      size_t size = strlen(binding->a->text) + strlen(s->name + prefix) + 1;
      char *name = source_alloc(&f->arena, size);
      snprintf(name, size, "%s%s", binding->a->text, s->name + prefix);
      import_type_alias(f, m, binding, name, s);
    }
  }
}

static void qualify_module_types(Frontend *f, SourceModule *m, SourceModule *dependency,
                                 Node *binding, const char *prefix) {
  Scope *scopes[] = {dependency->scope, dependency->type_exports,
                     dependency->scope->queries};
  for (size_t i = 0; i < 3; i++) {
    for (Symbol *s = scopes[i] ? scopes[i]->symbols : NULL; s; s = s->next) {
      if (s->is_type != 1 || type_export(dependency, s->name) != s) {
        continue;
      }
      size_t size = strlen(prefix) + strlen(s->name) + 2;
      char *name = source_alloc(&f->arena, size);
      snprintf(name, size, "%s.%s", prefix, s->name);
      if (binding->kind == N_EXPORT) {
        frontend_declare(f, m->type_exports, name, binding, 1)->alias = s;
      } else {
        import_type_alias(f, m, binding, name, s);
      }
    }
  }
}

/* A star import qualifies every exported type with the local module name.
 * Include re-exports and class instances from dependencies loaded for types. */
static void import_module_types(Frontend *f, SourceModule *m, Node *binding,
                                SourceModule *dependency) {
  const char *prefix = binding->a->text;
  Symbol *space = frontend_find(m->scope, prefix, SYMBOL_NAMESPACE);
  if (!space || space->scope != m->scope) {
    frontend_declare(f, m->scope, prefix, binding, SYMBOL_NAMESPACE);
  }
  if (dependency->type_exports && frontend_script_kind(m->path) == SCRIPT_TYPED) {
    for (Symbol *s = dependency->type_exports->symbols; s; s = s->next) {
      if (s->is_type || module_export(dependency, s->name, 0)) {
        continue;
      }
      if (!m->scope->queries) {
        m->scope->queries = frontend_scope(f, m->scope, NULL);
      }
      size_t size = strlen(prefix) + strlen(s->name) + 2;
      char *name = source_alloc(&f->arena, size);
      snprintf(name, size, "%s.%s", prefix, s->name);
      Symbol *alias = frontend_find(m->scope->queries, name, 0);
      if (!alias || alias->scope != m->scope->queries) {
        frontend_declare(f, m->scope->queries, name, binding, 0)->alias = s;
      }
    }
  }
  qualify_module_types(f, m, dependency, binding, prefix);
}

#include "commonjs_queries.h"
#include "js_project_roots.h"

static void bind_namespace_shape(Frontend *f, SourceModule *dependency, Symbol *space) {
  space->type = frontend_primitive(f, ZX_OBJECT);
  Symbol **tail = &space->type->properties;
  Scope *scope =
      dependency->scope->queries ? dependency->scope->queries : dependency->scope;
  Scope *exports =
      frontend_script_kind(dependency->path) == SCRIPT_JS && dependency->type_exports
          ? dependency->type_exports
          : scope;
  if (exports == dependency->type_exports &&
      !strncmp(space->name, "[[TypeImport", 12)) {
    space->namespace_module = dependency;
  }
  for (Symbol *s = exports->symbols; s; s = s->next) {
    if (s->is_type || !s->declaration || !(s->declaration->flags & F_EXPORT)) {
      continue;
    }
    Node name = {.kind = N_NAME,
                 .source = s->declaration->source,
                 .start = s->declaration->start,
                 .text = s->name,
                 .symbol = s};
    Symbol *property = source_alloc(&f->arena, sizeof *property);
    *property = (Symbol){.name = s->name, .type = frontend_infer(f, scope, &name)};
    *tail = property;
    tail = &property->next;
  }
}

/* An exported namespace introduces no local binding in the barrel. Keep
 * its query shape and qualified type members in the export scope only. */
static void export_type_namespace(Frontend *f, SourceModule *m, Node *request,
                                  SourceModule *dependency) {
  Node *binding = request->items;
  const char *prefix = binding->a->text;
  request->kind = N_EXPORT;
  if (!m->type_exports) {
    m->type_exports = frontend_scope(f, NULL, NULL);
  }
  Symbol *ns = frontend_declare(f, m->type_exports, prefix, request, 0);
  bind_namespace_shape(f, dependency, ns);
  qualify_module_types(f, m, dependency, request, prefix);
  binding->symbol = ns;
}

/* typeof import() observes the exported values without adding a runtime
 * edge. A type-only dependency keeps its values in the query scope. */
static void import_namespace_query(Frontend *f, SourceModule *m, Node *binding,
                                   SourceModule *dependency) {
  if (!m->scope->queries) {
    m->scope->queries = frontend_scope(f, m->scope, NULL);
  }
  Symbol *space = frontend_declare(f, m->scope->queries, binding->a->text, binding, 0);
  bind_namespace_shape(f, dependency, space);
}

static void import_namespace(Frontend *f, SourceModule *m, Node *binding,
                             SourceModule *dependency, int runtime) {
  Scope *locals = runtime ? m->scope : m->scope->queries;
  Scope *exports = !runtime && dependency->scope->queries ? dependency->scope->queries
                                                          : dependency->scope;
  size_t index = 0;
  Node **tail = &binding->b->items;
  for (Symbol *s = exports->symbols; s; s = s->next) {
    if (s->is_type || (dependency->tree && !(s->declaration->flags & F_EXPORT))) {
      continue;
    }
    /* A frontend may prove that a private namespace only exposes these keys. */
    if (binding->c) {
      Node *key = binding->c;
      while (key && strcmp(key->text, s->name)) {
        key = key->next;
      }
      if (!key) {
        continue;
      }
    }
    char *alias = source_alloc(&f->arena, 72);
    snprintf(alias, 72, "[[Namespace%zu.%zu]]", binding->start, index++);
    Symbol *local = frontend_declare(f, locals, alias, binding, 0);
    local->alias = s;
    Node *property = *tail = source_node(&m->source, N_PROPERTY, binding->start);
    property->text = s->name;
    property->a = source_node(&m->source, N_NAME, binding->start);
    property->a->text = alias;
    tail = &property->next;
  }
}

static int type_mentions(Node *type, const char *name) {
  size_t length = strlen(name);
  for (Node *n = type; n; n = n->next) {
    if ((n->kind == N_TYPE_NAME || n->kind == N_TYPE_QUERY) && n->text &&
        !strncmp(n->text, name, length) &&
        (!n->text[length] || n->text[length] == '.')) {
      return 1;
    }
    if (type_mentions(n->annotation, name) || type_mentions(n->items, name) ||
        type_mentions(n->a, name) || type_mentions(n->b, name) ||
        type_mentions(n->c, name) || type_mentions(n->d, name) ||
        /* The literal type of an enum member marks itself. */
        (n->type_parameters != n && type_mentions(n->type_parameters, name))) {
      return 1;
    }
  }
  return 0;
}

/* Whether a tree names a binding as a value, a type or a namespace
 * qualifier. A nested declaration of the same name counts as a use. */
static int names_binding(Node *tree, const char *name) {
  size_t length = strlen(name);
  for (Node *n = tree; n; n = n->next) {
    if (n->text &&
        (n->kind == N_NAME || n->kind == N_TYPE_NAME || n->kind == N_TYPE_QUERY) &&
        !strncmp(n->text, name, length) &&
        (!n->text[length] || (n->kind != N_NAME && n->text[length] == '.'))) {
      return 1;
    }
    if (names_binding(n->annotation, name) || names_binding(n->items, name) ||
        names_binding(n->a, name) || names_binding(n->b, name) ||
        names_binding(n->c, name) || names_binding(n->d, name) ||
        /* The literal type of an enum member marks itself. */
        (n->type_parameters != n && names_binding(n->type_parameters, name))) {
      return 1;
    }
  }
  return 0;
}

static int declares_binding(Node *tree, const char *name) {
  for (Node *n = tree->items; n; n = n->next) {
    if ((n->kind == N_FUNCTION || n->kind == N_TYPE || n->kind == N_INTERFACE) &&
        n->text && !strcmp(n->text, name)) {
      return 1;
    }
    if (n->kind != N_VARIABLES && n->kind != N_IMPORT) {
      continue;
    }
    for (Node *b = n->items; b; b = b->next) {
      if (b->a && b->a->kind == N_NAME && b->a->text && !strcmp(b->a->text, name)) {
        return 1;
      }
    }
  }
  return 0;
}

/* A project source receives each [globals] name it uses and does not declare,
 * as if it imported that name from the mapped package entry. */
static void import_globals(Frontend *f, SourceModule *m) {
  if (!plain_typed_file(script_file(m->path))) {
    return;
  }
  ZxValue globals = package_globals(f);
  if (globals.type != ZX_OBJECT || !globals.heap->length ||
      !package_project_source(f, m->path)) {
    return;
  }
  for (size_t i = 0; i < globals.heap->length; i++) {
    const char *name =
        package_string(f->runtime, &f->arena, globals.heap->keys[i], "global name");
    if (declares_binding(m->tree, name) || !names_binding(m->tree->items, name)) {
      continue;
    }
    Node *request = source_node(&m->source, N_IMPORT, 0);
    request->text =
        package_string(f->runtime, &f->arena, globals.heap->items[i], "global target");
    Node *binding = request->items = source_node(&m->source, N_BIND, 0);
    binding->text = name;
    binding->a = source_node(&m->source, N_NAME, 0);
    binding->a->text = name;
    request->next = m->tree->items;
    m->tree->items = request;
  }
}

/* Whether a class of a declaration names a binding in the types of its members, or in
 * a value that gives a member its type. */
static int names_class_members(Node *declaration, const char *name) {
  for (Node *b = declaration->kind == N_VARIABLES ? declaration->items : NULL; b;
       b = b->next) {
    Node *class = b->b ? parse_class_factory(b->b) : NULL;
    if (class && (names_binding(class->annotation, name) ||
                  names_binding(class->type_parameters, name))) {
      return 1;
    }
  }
  return 0;
}

/* A declaration-only visit follows references in signatures, not provider
   imports used by executable bodies. Promotion to a value revisits all edges. */
static int declaration_import(Node *tree, Node *request) {
  for (Node *binding = request->items; binding; binding = binding->next) {
    const char *name = binding->a->text;
    if (!name) {
      continue;
    }
    for (Node *n = tree->items; n; n = n->next) {
      if (n->kind == N_TYPE || n->kind == N_INTERFACE) {
        if (type_mentions(n->annotation, name) || type_mentions(n->a, name) ||
            type_mentions(n->type_parameters, name)) {
          return 1;
        }
      } else if (n->kind == N_EXPORT && (n->flags & F_DEFAULT) && n->a &&
                 n->a->kind == N_NAME && !strcmp(n->a->text, name)) {
        return 1;
      } else if (n->kind == N_EXPORT && !n->text && (n->flags & F_TYPE_ONLY)) {
        for (Node *item = n->items; item; item = item->next) {
          if (!strcmp(item->text, name)) {
            return 1;
          }
        }
      } else if (names_class_members(n, name)) {
        return 1;
      } else if ((n->flags & F_EXPORT) &&
                 (n->kind == N_FUNCTION || n->kind == N_VARIABLES)) {
        if (type_mentions(n->annotation, name)) {
          return 1;
        }
        for (Node *item = n->items; item; item = item->next) {
          if ((binding->b && item->b == binding->b) ||
              type_mentions(item->annotation, name)) {
            return 1;
          }
        }
      }
    }
  }
  return 0;
}

/* The declared C type of one local of the initializer, searched through the
   statement tree. A declaration is a group CS_DECL without an ->expr whose
   per-declarator entries chain in ->list; each entry holds its CVar in
   ->expr and its own ->list is a parser bookkeeping snapshot of the group
   chain, never a subtree. */
static CType *local_type(CStmt *stmt, const char *name) {
  for (; stmt; stmt = stmt->next) {
    if (stmt->kind == CS_DECL && stmt->expr) {
      CVar *var = (CVar *)stmt->expr;
      if (!strcmp(var->name, name)) {
        return var->type;
      }
      continue;
    }
    CType *t = NULL;
    if (stmt->list && (t = local_type(stmt->list, name))) {
      return t;
    }
    if (stmt->body && (t = local_type(stmt->body, name))) {
      return t;
    }
    if (stmt->else_body && (t = local_type(stmt->else_body, name))) {
      return t;
    }
  }
  return NULL;
}

/* A C export callable from the host crosses the boundary as a dynamic
   value: its public contract accepts any argument count, and its result
   follows the declared C return type. */
static Type *exported_function_type(Frontend *f, CType *fn) {
  Type *host = frontend_primitive(f, ZX_FUNCTION);
  host->takes_arguments = 1;
  host->result = fn && fn->kind == C_FUNCTION && fn->base
                     ? c99_host_type(f, fn->base)
                     : frontend_primitive(f, TYPE_UNKNOWN);
  return host;
}

/* The inferred public type of one exported name: a defined function, a
   file-scope variable or a local of the module initializer. */
static Type *exported_name_type(Frontend *f, C99 *c, const char *name) {
  Type *t = NULL;
  for (CFn *fn = c->functions; fn && !t; fn = fn->next) {
    if (!strcmp(fn->name, name)) {
      t = exported_function_type(f, fn->type);
    }
  }
  for (CVar *var = c->file_scope->vars; var && !t; var = var->next) {
    if (!strcmp(var->name, name)) {
      t = var->type->kind == C_FUNCTION ? exported_function_type(f, var->type)
                                        : c99_host_type(f, var->type);
    }
  }
  if (!t && c->initializer && c->initializer->body) {
    CType *local = local_type(c->initializer->body, name);
    if (local) {
      t = c99_host_type(f, local);
    }
  }
  return t;
}

/* The inferred public type of one literal export value. */
static Type *exported_literal_type(Frontend *f, CExpr *expr) {
  if (expr->kind == CX_UNARY && expr->a &&
      (expr->a->kind == CX_INT || expr->a->kind == CX_FLOAT)) {
    expr = expr->a;
  }
  if (expr->kind == CX_STRING) {
    return frontend_primitive(f, ZX_STRING);
  }
  if (expr->kind == CX_INT || expr->kind == CX_FLOAT) {
    return frontend_primitive(f, ZX_NUMBER);
  }
  return NULL;
}

/* A props literal exports a record of its constant key/value pairs. A
   field's presence is certain from its literal key; a value the source
   builds dynamically stays an honest unknown. */
static Type *exported_value_type(Frontend *f, C99 *c, CExpr *expr) {
  Type *t = exported_literal_type(f, expr);
  if (t) {
    return t;
  }
  if (expr->kind == CX_NAME) {
    return exported_name_type(f, c, expr->text);
  }
  if (expr->kind == CX_CALL && expr->import && expr->a && expr->a->kind == CX_NAME &&
      !strcmp(expr->a->text, "__zxv_import") && expr->args && expr->args->next) {
    /* An imported sibling export keeps the type its module publishes: the
       descriptor of a binary import, the inference of a source one. */
    Symbol *s = frontend_find(expr->import->scope, expr->args->next->text, 0);
    if (s && s->type) {
      return s->type;
    }
  }
  return frontend_primitive(f, TYPE_UNKNOWN);
}

static Type *exported_props_type(Frontend *f, C99 *c, CExpr *args) {
  Type *host = frontend_primitive(f, ZX_OBJECT);
  Symbol **tail = &host->properties;
  for (CExpr *arg = args; arg && arg->next; arg = arg->next->next) {
    if (arg->kind != CX_STRING) {
      return NULL;
    }
    Symbol *p = source_alloc(&f->arena, sizeof *p);
    *p = (Symbol){.name = arg->text, .type = exported_value_type(f, c, arg->next)};
    *tail = p;
    tail = &p->next;
  }
  return host;
}

/* The declared C type of one callable name: a defined function or a file
   scope prototype. */
static CType *declared_c_type(C99 *c, const char *name) {
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (!strcmp(fn->name, name)) {
      return fn->type;
    }
  }
  for (CVar *var = c->file_scope->vars; var; var = var->next) {
    if (!strcmp(var->name, name) && var->type->kind == C_FUNCTION) {
      return var->type;
    }
  }
  return NULL;
}

/* The inferred type of one exported value expression: literals, declared
   names, ABI value constructors, calls inferred from the callee's return
   type, and a conditional exporting a union of its arms. */
static Type *exported_constructor_type(Frontend *f, C99 *c, const char *op,
                                       CExpr *args);

static Type *exported_expr_type(Frontend *f, C99 *c, CExpr *expr) {
  if (!expr) {
    return NULL;
  }
  Type *t = exported_literal_type(f, expr);
  if (t) {
    return t;
  }
  if (expr->kind == CX_NAME) {
    return exported_name_type(f, c, expr->text);
  }
  if (expr->kind == CX_CALL && expr->a && expr->a->kind == CX_NAME) {
    t = exported_constructor_type(f, c, expr->a->text, expr->args);
    if (t) {
      return t;
    }
    CType *callee = declared_c_type(c, expr->a->text);
    if (callee && callee->kind == C_FUNCTION && callee->base) {
      /* A call exports the type of the value it returns. */
      return c99_host_type(f, callee->base);
    }
    return NULL;
  }
  if (expr->kind == CX_CONDITIONAL) {
    Type *left = exported_expr_type(f, c, expr->b);
    Type *right = exported_expr_type(f, c, expr->c);
    if (!left || !right) {
      return NULL;
    }
    return frontend_union(f, left, right);
  }
  return NULL;
}

/* A record or list constructor exports the runtime shape its ABI builds. */
static Type *exported_constructor_type(Frontend *f, C99 *c, const char *op,
                                       CExpr *args) {
  if (!strcmp(op, "__zxv_box")) {
    /* A boxed constant exports the type of its value. */
    return args && args->next ? exported_value_type(f, c, args->next) : NULL;
  }
  if (!strcmp(op, "__zxv_props") || !strcmp(op, "__zxv_record")) {
    return exported_props_type(f, c, args);
  }
  if (!strcmp(op, "__zxv_number")) {
    return frontend_primitive(f, ZX_NUMBER);
  }
  if (!strcmp(op, "__zxv_decode_utf8") || !strcmp(op, "__zxv_string_from_utf8") ||
      !strcmp(op, "__zxv_to_string") || !strcmp(op, "__zxv_typeof")) {
    return frontend_primitive(f, ZX_STRING);
  }
  if (!strcmp(op, "__zxv_boolean")) {
    return frontend_primitive(f, ZX_BOOLEAN);
  }
  if (!strcmp(op, "__zxv_object")) {
    return frontend_primitive(f, ZX_OBJECT);
  }
  if (!strcmp(op, "__zxv_array")) {
    Type *element = frontend_primitive(f, TYPE_UNKNOWN);
    Type *list = frontend_primitive(f, ZX_ARRAY);
    list->element = element;
    return list;
  }
  if (!strcmp(op, "__zxv_list")) {
    Type *element =
        args ? exported_value_type(f, c, args) : frontend_primitive(f, TYPE_UNKNOWN);
    Type *list = frontend_primitive(f, ZX_ARRAY);
    list->element = element;
    return list;
  }
  if (!strcmp(op, "__zxv_record")) {
    return exported_props_type(f, c, args);
  }
  return NULL;
}

/* Binding selects a real package dependency, including namespace aliases and
 * computed method reads. Type-only mentions and shadowed names add none. */
static void require_javascript_library(Frontend *f, SourceModule *m, Scope *builtins,
                                       SourceModule **dependency, const char *entry) {
  const char *path = m->path;
  int allowed = dependency == &m->await_library;
  static const char *const c_libraries[] = {"javascript/regexp", "javascript/json",
                                            NULL};
  const char *const *libraries = m->language        ? m->language->libraries
                                 : ends(path, ".c") ? c_libraries
                                                    : NULL;
  for (; libraries && *libraries; libraries++) {
    if (!strcmp(*libraries, entry)) {
      allowed = 1;
      break;
    }
  }
  ScriptFile file = script_file(path);
  if (*dependency || !(allowed || plain_typed_file(file) ||
                       (script_files[file].kind & SCRIPT_JAVASCRIPT) ||
                       ends(path, ".html") || ends(path, ".htm"))) {
    return;
  }
  const char *root =
      f->compiler_root && *f->compiler_root ? f->compiler_root : getenv("ZIRAN_ROOT");
  if (!root || !*root) {
    source_error(&m->source, 0, "ECMAScript compatibility imports require ZIRAN_ROOT");
  }
  char *library =
      source_alloc(&f->arena, strlen(root) + strlen(entry) + sizeof "/modules/.c");
  sprintf(library, "%s/modules/%s.c", root, entry);
  *dependency = load_module(f, library, builtins, 1, NULL);
  /* Keep the public edge: external-library builds must declare the shared
   * dependency instead of embedding an indirect private source file. */
  char *identity = source_alloc(&f->arena, strlen(entry) + sizeof "ziran/");
  sprintf(identity, "ziran/%s", entry);
  LibraryRequest *edge = source_alloc(&f->arena, sizeof *edge);
  *edge = (LibraryRequest){
      .target = *dependency, .identity = identity, .next = m->libraries};
  m->libraries = edge;
}

/* One name that a module exports. FILE and TEXT tell where it comes from, so that a
 * name which arrives on two ways from one place is no conflict. */
typedef struct ExportName {
  const char *name, *file, *text;
  int is_type, twice;
  struct ExportName *next;
  const char *request;
} ExportName;

static int star_export(const Node *n) {
  return n->kind == N_IMPORT && (n->flags & F_EXPORT);
}

static void add_export_name(Frontend *f, ExportName **list, const char *name,
                            int is_type, const char *file, const char *text) {
  for (ExportName *e = *list; e; e = e->next) {
    if (e->is_type == is_type && !strcmp(e->name, name)) {
      e->twice |= strcmp(e->file, file) || strcmp(e->text, text);
      return;
    }
  }
  ExportName *e = source_alloc(&f->arena, sizeof *e);
  *e = (ExportName){name, file, text, is_type, 0, *list, NULL};
  *list = e;
}

static void add_pattern_names(Frontend *f, ExportName **list, SourceModule *m,
                              Node *target) {
  if (target && target->kind == N_NAME) {
    add_export_name(f, list, target->text, 0, m->path, target->text);
  }
  for (Node *part = target && target->kind != N_NAME ? target->items : NULL; part;
       part = part->next) {
    add_pattern_names(f, list, m, part->a);
  }
}

/* The module that a request of M names, read for its names only. */
static SourceModule *requested_module(Frontend *f, SourceModule *m, Node *request) {
  const char *target = request->a  ? request->a->text
                       : m->script ? frontend_script_path(f, m, request)
                                   : resolve_path(f, m, request, request->text, 1);
  if (!target) {
    return NULL;
  }
  for (ModuleEntry *e = *module_bucket(f, target); e; e = e->next) {
    if (!strcmp(e->module.path, target)) {
      return &e->module;
    }
  }
  return load_module(f, target, f->builtins, 0, NULL);
}

/* Lets import() of M fail, as its module has no export with the name of BINDING. */
static void refuse_export(Frontend *f, SourceModule *m, Node *binding) {
  if (!m->missing_request) {
    char text[256];
    snprintf(text, sizeof text, "module does not export %s", binding->text);
    source_warning(binding->source, binding->start, text);
    m->missing_request = binding;
    m->link_error = source_text(&f->arena, text, strlen(text));
  }
}

/* An export of the imported name LOCAL comes from the module that has it. */
static void export_origin(Frontend *f, SourceModule *m, const char *local,
                          const char **file, const char **text) {
  SourceModule *start = m;
  const char *place = !strncmp(local, "[[ExportSlot", 12) ? local + 12 : NULL;
  *file = m->path;
  *text = local;

  /* A repeated import binding has no originating declaration. Revisiting a
   * module through a different exported name is legal. */
  typedef struct OriginStep {
    Node *binding;
    struct OriginStep *next;
  } OriginStep;

  OriginStep *seen = NULL;
  while (m->tree) {
    Node *found = NULL, *request = NULL;
    for (Node *n = m->tree->items; n && !found; n = n->next) {
      request = n;
      for (Node *b = n->kind == N_IMPORT ? n->items : NULL; b && !found; b = b->next) {
        const char *name = b->a ? b->a->text : NULL;
        if (name &&
            (place ? !strncmp(name, "[[Reexport", 10) && !strcmp(name + 10, place)
                   : !strcmp(name, local))) {
          found = b;
        }
      }
    }
    if (!found) {
      return;
    }
    for (OriginStep *step = seen; step; step = step->next) {
      if (step->binding == found) {
        if (f->loads_dynamic) {
          refuse_export(f, start, found);
          return;
        }
        if (frontend_javascript(m)) {
          source_error(found->source, found->start, "module does not export %s",
                       found->text);
        }
        return;
      }
    }
    OriginStep *step = source_alloc(&f->arena, sizeof *step);
    *step = (OriginStep){found, seen};
    seen = step;
    SourceModule *next = requested_module(f, m, request);
    if (!next) {
      return;
    }
    if (!strcmp(found->text, "*")) {
      *file = next->path;
      *text = "*";
      return;
    }
    m = next;
    *file = m->path;
    *text = local = found->text;
    place = NULL;
    for (Node *n = m->tree ? m->tree->items : NULL; n; n = n->next) {
      for (Node *e = n->kind == N_EXPORT && !(n->flags & F_DEFAULT) ? n->items : NULL;
           e; e = e->next) {
        if (!strcmp(e->a->text, found->text)) {
          *text = local = e->text;
          place = !strncmp(local, "[[ExportSlot", 12) ? local + 12 : NULL;
        }
      }
    }
  }
}

/* Lets importers of what `export { name } from` forwards read the variable of the
 * module that has it, as IMPORTED does. The slot that the forwarding module fills once
 * is only for the export table of the image. */
static void forward_live_export(SourceModule *m, Symbol *imported) {
  if (strncmp(imported->name, "[[Reexport", 10)) {
    return;
  }
  for (Symbol *s = m->scope->symbols; s; s = s->next) {
    Symbol *slot = s->declaration && s->declaration->kind == N_EXPORT ? s->alias : NULL;
    if (slot && !strncmp(slot->name, "[[ExportSlot", 12) &&
        !strcmp(slot->name + 12, imported->name + 10)) {
      s->alias = imported;
      s->export_slot = slot;
      return;
    }
  }
}

/* Whether M exports its variable NAME. */
static int exports_binding(SourceModule *m, const char *name) {
  Symbol *s = frontend_find(m->scope, name, 0);
  if (s && s->scope == m->scope && (s->declaration->flags & F_EXPORT)) {
    return 1;
  }
  for (Node *n = m->tree->items; n; n = n->next) {
    for (Node *e = n->kind == N_EXPORT ? n->items : NULL; e; e = e->next) {
      if (!strcmp(e->text, name)) {
        return 1;
      }
    }
  }
  return 0;
}

/* The declaration with the OBJECT of an import, which follows IMPORT. */
static Node *module_object_declaration(Node *import, Node *object) {
  Node *decl = import->next;
  int found =
      decl && decl->kind == N_VARIABLES && decl->items && decl->items->b == object;
  return found ? decl : NULL;
}

/* The object is there before the code of M runs. */
static void hoist_module_object(SourceModule *m, Node *import, Node *object) {
  Node *decl = module_object_declaration(import, object);
  if (decl) {
    import->next = decl->next;
    decl->next = m->tree->items;
    m->tree->items = decl;
  }
}

/* What M exports by its own statements, except default. */
static void own_export_names(Frontend *f, SourceModule *m, ExportName **list) {
  for (Node *n = m->tree->items; n; n = n->next) {
    if (n->kind == N_EXPORT && !(n->flags & F_DEFAULT)) {
      for (Node *e = n->items; e; e = e->next) {
        const char *file, *text;
        export_origin(f, m, e->text, &file, &text);
        add_export_name(f, list, e->a->text, !!(n->flags & F_TYPE_ONLY), file, text);
      }
    } else if ((n->flags & F_EXPORT) && !(n->flags & F_DEFAULT) && !star_export(n)) {
      if (n->kind == N_VARIABLES) {
        for (Node *b = n->items; b; b = b->next) {
          add_pattern_names(f, list, m, b->a);
        }
      } else if (n->text) {
        add_export_name(f, list, n->text, n->kind == N_TYPE || n->kind == N_INTERFACE,
                        m->path, n->text);
      }
    }
  }
}

static const char *suggest_export(Frontend *f, SourceModule *m, const char *name) {
  Scope exports = {0};
  ExportName *names = NULL;
  own_export_names(f, m, &names);
  for (ExportName *e = names; e; e = e->next) {
    Symbol *item = source_alloc(&f->arena, sizeof *item);
    item->name = e->name;
    item->next = exports.symbols;
    exports.symbols = item;
  }
  return frontend_suggest_binding(&exports, name);
}

static void module_export_names(Frontend *f, SourceModule *m, ExportName **list) {
  if (!m->tree) {
    for (Symbol *s = m->scope->symbols; s; s = s->next) {
      add_export_name(f, list, s->name, s->is_type, m->path, s->name);
    }
    return;
  }
  if (m->lists_exports) {
    return;
  }
  m->lists_exports = 1;
  ExportName *own = NULL, *others = NULL;
  own_export_names(f, m, &own);
  for (Node *n = m->tree->items; n; n = n->next) {
    SourceModule *target = star_export(n) ? requested_module(f, m, n) : NULL;
    if (target) {
      module_export_names(f, target, &others);
    }
  }
  for (ExportName *e = own; e; e = e->next) {
    add_export_name(f, list, e->name, e->is_type, e->file, e->text);
  }
  for (ExportName *e = others; e; e = e->next) {
    int hidden = e->twice;
    for (ExportName *o = own; o && !hidden; o = o->next) {
      hidden = o->is_type == e->is_type && !strcmp(o->name, e->name);
    }
    if (!hidden) {
      add_export_name(f, list, e->name, e->is_type, e->file, e->text);
    }
  }
  m->lists_exports = 0;
}

/* Turns each `export * from` of M into exports of the names that its module has now.
 * The module's own exports hide them, and a name that two modules define differently is
 * not exported. The modules are only read here, so they still start in the order of the
 * imports. */
static void expand_star_exports(Frontend *f, SourceModule *m, Scope *builtins) {
  int stars = 0;
  for (Node *n = m->tree->items; n; n = n->next) {
    if (star_export(n) && !n->a) {
      stars = 1;
      const char *target =
          m->script ? frontend_script_path(f, m, n) : resolve_path(f, m, n, n->text, 1);
      if (!target) {
        source_error(n->source, n->start, "cannot find module %s", n->text);
      }
      n->a = source_node(&m->source, N_STRING, n->start);
      n->a->text = target;
      SourceModule *dependency = load_module(f, target, builtins, 0, NULL);
      if ((n->flags & F_TYPE_ONLY) && n->items) {
        export_type_namespace(f, m, n, dependency);
      }
    }
  }
  if (!stars) {
    return;
  }
  int typed = f->arena.diagnostic_root && frontend_script_kind(m->path) == SCRIPT_TYPED;
  ExportName *all = NULL, *forwarded = NULL;
  if (!typed) {
    module_export_names(f, m, &all);
  }
  ExportName *own = NULL;
  own_export_names(f, m, &own);
  for (Node *n = m->tree->items; n; n = n->next) {
    if (!star_export(n)) {
      continue;
    }
    /* A live star from the same source supplies both spaces regardless
     * of the order of the two clauses. */
    if (n->flags & F_TYPE_ONLY) {
      for (Node *next = n->next; next; next = next->next) {
        if (star_export(next) && !(next->flags & F_TYPE_ONLY) && next->a &&
            !strcmp(next->a->text, n->a->text)) {
          n->flags &= ~F_EXPORT;
          break;
        }
      }
      if (!star_export(n)) {
        continue;
      }
    }
    ExportName *names = NULL;
    module_export_names(f, requested_module(f, m, n), &names);
    Node *lists[2] = {NULL, NULL}, *tails[2] = {NULL, NULL};
    for (ExportName *e = names; e; e = e->next) {
      int wanted = typed;
      /* TypeScript retains the first binding for consumers and reports
       * the conflicting star in the forwarding file. */
      for (ExportName *a = forwarded; a; a = a->next) {
        if (!strcmp(a->name, e->name) &&
            (strcmp(a->file, e->file) || strcmp(a->text, e->text))) {
          source_diagnostic(
              n->source, n->start,
              "TS2308: Module '%s' has already exported a member named '%s'. Consider "
              "explicitly re-exporting to resolve the ambiguity.",
              a->request, e->name);
          wanted = 0;
          break;
        }
      }
      for (ExportName *a = all; a && !wanted; a = a->next) {
        wanted = a->is_type == e->is_type && !a->twice && !strcmp(a->name, e->name) &&
                 !strcmp(a->file, e->file) && !strcmp(a->text, e->text);
      }
      /* A class is a value and a type of one name; the value brings its type along. */
      for (ExportName *a = own; a && wanted; a = a->next) {
        wanted = strcmp(a->name, e->name) || (e->is_type && !a->is_type);
      }
      for (ExportName *v = names; v && wanted && e->is_type; v = v->next) {
        wanted = v->is_type || strcmp(v->name, e->name);
      }
      if (!wanted || !strcmp(e->name, "default")) {
        continue;
      }
      if (typed) {
        add_export_name(f, &forwarded, e->name, e->is_type, e->file, e->text);
        forwarded->request = n->text;
      }
      add_export_name(f, &own, e->name, e->is_type, e->file, e->text);
      Node *name = source_node(&m->source, N_NAME, n->start);
      name->text = e->name;
      name->a = source_node(&m->source, N_NAME, n->start);
      name->a->text = e->name;
      int erased = e->is_type || (n->flags & F_TYPE_ONLY);
      Node **end = tails[erased] ? &tails[erased]->next : &lists[erased];
      *end = tails[erased] = name;
    }
    n->flags &= ~F_EXPORT;
    if (lists[1]) {
      Node *types = source_node(&m->source, N_EXPORT, n->start);
      types->flags = F_EXPORT | F_TYPE_ONLY;
      types->text = n->text;
      types->items = lists[1];
      types->next = n->next;
      n->next = types;
    }
    if (lists[0]) {
      Node *values = source_node(&m->source, N_EXPORT, n->start);
      values->flags = F_EXPORT;
      values->items = lists[0];
      source_reexports(n, values, m->script);
    }
  }
}

/* Imported bindings stay live for semantic lookup. Like export-from clauses,
 * local export lists also need a module-owned slot for the ZX export table. */
typedef struct ExportSlot {
  Node *item, *name;
  struct ExportSlot *next;
} ExportSlot;

static ExportSlot *import_export_slots(Frontend *f, SourceModule *m) {
  ExportSlot *slots = NULL;
  for (Node *n = m->tree->items; n; n = n->next) {
    if (n->kind != N_EXPORT || n->text || (n->flags & (F_DEFAULT | F_TYPE_ONLY))) {
      continue;
    }
    for (Node *e = n->items; e; e = e->next) {
      Symbol *s = frontend_find(m->scope, e->text, 0);
      if (!s || s->scope != m->scope || !s->alias || e->symbol ||
          (e->flags & F_TYPE_ONLY) || !s->declaration ||
          s->declaration->kind != N_BIND) {
        continue;
      }
      Node *decl = frontend_resolve(s)->declaration;
      char *slot = source_alloc(&f->arena, 64);
      snprintf(slot, 64, "[[ImportSlot%zu]]", e->start);
      Node *vars = class_node(e, N_VARIABLES, NULL);
      vars->flags = F_CONST;
      Node *binding = vars->items = class_node(e, N_BIND, NULL);
      binding->a = class_node(e, N_NAME, slot);
      if (decl && decl->kind == N_BIND && decl->a &&
          (decl->a->flags & F_CONST_ENUM_NAME)) {
        vars->flags |= F_AMBIENT;
        binding->annotation = class_node(e, N_TYPE_QUERY, e->text);
      } else {
        binding->b = class_node(e, N_NAME, e->text);
      }
      vars->next = n->next;
      n->next = vars;
      ExportSlot *item = source_alloc(&f->arena, sizeof *item);
      *item = (ExportSlot){e, binding->a, slots};
      slots = item;
    }
  }
  return slots;
}

/* `export { Box } from` forwards a class, and with it the type of the same name. */
static void forward_class_types(Frontend *f, SourceModule *m) {
  for (Node *n = m->script ? NULL : m->tree->items; n; n = n->next) {
    if (n->kind != N_IMPORT || !n->items ||
        strncmp(n->items->a->text ? n->items->a->text : "", "[[Reexport", 10)) {
      continue;
    }
    Node *exports = n->next;
    while (exports && exports->kind != N_EXPORT) {
      exports = exports->next;
    }
    SourceModule *target = exports ? requested_module(f, m, n) : NULL;
    Node *e = target ? exports->items : NULL;
    for (Node *b = n->items; b && e; b = b->next, e = e->next) {
      Symbol *type = type_export(target, b->text);
      Symbol *query = query_export(target, b->text);
      Symbol *ns = b->a->symbol && b->a->symbol->is_type == SYMBOL_NAMESPACE
                       ? b->a->symbol
                       : NULL;
      if (!type && !ns && (!query || query->scope != target->type_exports)) {
        continue;
      }
      if (!m->type_exports) {
        m->type_exports = frontend_scope(f, NULL, NULL);
      }
      /* A type-only source has no runtime value to snapshot. The parser
       * creates one local forwarding variable per named re-export. */
      if (!module_export(target, b->text, 0) &&
          (!query || query->scope == target->type_exports)) {
        if (query && !frontend_find(m->type_exports, e->a->text, 0)) {
          frontend_declare(f, m->type_exports, e->a->text, exports, 0)->alias = query;
        }
        if (ns) {
          frontend_declare(f, m->scope, e->a->text, exports, SYMBOL_NAMESPACE)->alias =
              ns;
        }
        e->flags |= F_TYPE_ONLY;
        for (Node *slot = n->next; slot && slot != exports; slot = slot->next) {
          Node *binding = slot->items;
          if (slot->kind == N_VARIABLES && binding && binding->b &&
              binding->b->kind == N_NAME && !strcmp(binding->b->text, b->a->text)) {
            slot->kind = N_EMPTY;
            slot->items = NULL;
            break;
          }
        }
      }
      if (type && !frontend_find(m->type_exports, e->a->text, 1)) {
        frontend_declare(f, m->type_exports, e->a->text, exports, 1)->alias = type;
      }
    }
  }
}

/* A cycle of modules is legal. Only a repeated export binding without an
 * intervening declaration is a circular import alias. Follow the exported
 * spelling through both direct re-exports and local import aliases. */
static void check_alias_cycle(Frontend *f, SourceModule *m, const char *name) {
  typedef struct AliasStep {
    Node *alias;
    struct AliasStep *next;
  } AliasStep;

  AliasStep *seen = NULL;
  while (m && m->state == 1 && m->tree) {
    Node *request = NULL, *alias = NULL;
    for (Node *n = m->tree->items; n && !alias; n = n->next) {
      if (n->kind != N_EXPORT || !(n->flags & F_TYPE_ONLY)) {
        continue;
      }
      for (Node *e = n->items; e; e = e->next) {
        if (!strcmp(e->a->text, name)) {
          request = n;
          alias = e;
          break;
        }
      }
    }
    if (!alias) {
      return;
    }
    for (AliasStep *s = seen; s; s = s->next) {
      if (s->alias == alias) {
        source_error(alias->source, alias->start,
                     "TS2303: Circular definition of import alias '%s'.", name);
      }
    }
    AliasStep *step = source_alloc(&f->arena, sizeof *step);
    *step = (AliasStep){alias, seen};
    seen = step;
    name = alias->text;
    if (!request->text) {
      request = NULL;
      for (Node *n = m->tree->items; n && !request; n = n->next) {
        if (n->kind != N_IMPORT) {
          continue;
        }
        for (Node *b = n->items; b; b = b->next) {
          if (!strcmp(b->a->text, name)) {
            request = n;
            name = b->text;
            break;
          }
        }
      }
      if (!request) {
        return;
      }
    }
    m = requested_module(f, m, request);
  }
}

static void bind_type_exports(Frontend *f, SourceModule *m, Scope *builtins,
                              int runtime) {
  for (Node *n = m->tree->items; n; n = n->next) {
    if (n->kind != N_EXPORT) {
      continue;
    }
    /* Default expressions have no local variable. A declaration-only visit
     * still publishes their value for typeof, and classes also contribute
     * the instance shape under the default import name. */
    if ((n->flags & F_DEFAULT) && frontend_script_kind(m->path) == SCRIPT_TYPED) {
      if ((n->flags & F_CLASS) && !type_export(m, "default")) {
        Node *factory = parse_class_factory(n->a);
        /* A named TypeScript class expression scopes its constructor and
         * static initializers in an immediately invoked function. */
        if (!factory && n->a->kind == N_CALL && n->a->a->kind == N_FUNCTION) {
          for (Node *stmt = n->a->a->a->items; stmt; stmt = stmt->next) {
            if (stmt->kind == N_VARIABLES && stmt->items && stmt->items->b &&
                (stmt->items->b->flags & F_CLASS)) {
              factory = stmt->items->b;
              break;
            }
          }
        }
        if (factory) {
          Node *instance = class_node(n, N_TYPE, "default");
          instance->flags = F_TEMPLATE | F_EXPORT;
          instance->annotation = factory->annotation;
          instance->type_parameters = factory->type_parameters;
          instance->scope = m->scope;
          instance->symbol = frontend_declare(f, m->scope, "default", instance, 1);
        }
      }
      continue;
    }
    /* A local export list can expose a type-only import or a declaration
     * from the query scope. Forward both sides under the exported name. */
    if (!(n->flags & (F_TYPE_ONLY | F_DEFAULT)) && !n->text &&
        frontend_script_kind(m->path) == SCRIPT_TYPED) {
      for (Node *e = n->items; e; e = e->next) {
        if (e->flags & F_TYPE_ONLY) {
          continue;
        }
        Scope *scope = m->scope->queries ? m->scope->queries : m->scope;
        Symbol *query = frontend_find(scope, e->text, 0);
        if (query && query->scope == m->scope->queries && (!runtime || query->alias)) {
          if (!m->type_exports) {
            m->type_exports = frontend_scope(f, NULL, NULL);
          }
          if (!frontend_find(m->type_exports, e->a->text, 0)) {
            frontend_declare(f, m->type_exports, e->a->text, n, 0)->alias = query;
          }
        }
        /* An imported type and a local value can share an export name. */
        Symbol *type = frontend_find(scope, e->text, 1);
        if (type && (type->scope == m->scope || type->scope == m->scope->queries) &&
            !type_export(m, e->a->text)) {
          if (!m->type_exports) {
            m->type_exports = frontend_scope(f, NULL, NULL);
          }
          frontend_declare(f, m->type_exports, e->a->text, n, 1)->alias = type;
        }
      }
    }
    if (!(n->flags & F_TYPE_ONLY)) {
      continue;
    }
    if (!m->type_exports) {
      m->type_exports = frontend_scope(f, NULL, NULL);
    }
    SourceModule *dependency =
        n->text ? load_module(f, resolve_path(f, m, n, n->text, 1), builtins, 0, NULL)
                : m;
    for (Node *e = n->items; e; e = e->next) {
      if (e->symbol || (e->flags & F_TYPE_ONLY)) {
        continue;
      }
      Scope *scope = runtime ? m->scope : m->scope->queries;
      Symbol *original =
          n->text ? type_export(dependency, e->text) : frontend_find(scope, e->text, 1);
      Symbol *value = n->text ? query_export(dependency, e->text)
                              : frontend_find(scope, e->text, 0);
      if (!n->text) {
        if (original && original->scope != scope && original->scope != m->scope) {
          original = NULL;
        }
        if (value && value->scope != scope && value->scope != m->scope) {
          value = NULL;
        }
      }
      if (value) {
        Symbol *query = frontend_declare(f, m->type_exports, e->a->text, n, 0);
        query->alias = value;
        if (!original) {
          e->symbol = query;
          continue;
        }
      }
      if (!original) {
        if (n->text && f->import_cache->no_emit) {
          check_alias_cycle(f, dependency, e->text);
        }
        source_error(e->source, e->start, "unknown type export %s", e->text);
      }
      Symbol *local = frontend_find(m->scope, e->a->text, 1);
      if (local && local->scope == m->scope && (local->declaration->flags & F_EXPORT)) {
        source_error(e->source, e->start, "duplicate type export %s", e->a->text);
      }
      Symbol *alias = frontend_declare(f, m->type_exports, e->a->text, n, 1);
      alias->alias = original;
      e->symbol = alias;
    }
  }
}

/* A C module can give the window of an app that exports nothing itself: beside
 * AppRegistry it exports zx_view_AppRegistry. An entry that imports the first
 * then reads as if it exported the second as its default. */
static void export_imported_view(Frontend *f, SourceModule *m, SourceModule *dependency,
                                 Node *import) {
  for (const Node *n = m->tree->items; n; n = n->next) {
    if (n->kind == N_EXPORT || (n->flags & F_EXPORT)) {
      return;
    }
  }
  for (Node *b = import->items; b; b = b->next) {
    size_t size = sizeof "zx_view_" + strlen(b->text);
    char *name = source_alloc(m->source.arena, size);
    snprintf(name, size, "zx_view_%s", b->text);
    Symbol *window = module_export(dependency, name, 0);
    if (!window) {
      continue;
    }
    Node *view = source_node(&m->source, N_NAME, b->start);
    view->text = name;
    view->a = source_node(&m->source, N_NAME, b->start);
    view->a->text = name;
    view->next = b->next;
    b->next = view;
    Node *export = source_node(&m->source, N_EXPORT, b->start);
    export->flags = F_EXPORT | F_DEFAULT;
    export->a = source_node(&m->source, N_NAME, b->start);
    export->a->text = name;
    Node *last = import;
    while (last->next) {
      last = last->next;
    }
    last->next = export;
    /* JavaScript has its names before its imports and is not type-checked. */
    if (frontend_javascript(m)) {
      frontend_declare_default(f, m, m->scope, export);
      export->symbol->type = frontend_symbol_type(f, window);
    }
    return;
  }
}

/* Keep canonical module identity and overlays, but search quoted includes next
 * to a C source symlink (the SDK assembles src/zx this way). Resolve directory
 * symlinks before the preprocessor collapses relative header paths. */
static const char *c_source_name(Frontend *f, const char *input,
                                 const char *canonical) {
  HostFileInfo info;
  if (host_stat(input, 0, &info) || info.kind != HOST_LINK) {
    return canonical;
  }
  char *path = source_text(&f->arena, input, strlen(input));
  host_normalize(path);
  const char *base = strrchr(path, '/');
  base = base ? source_text(&f->arena, base + 1, strlen(base + 1)) : path;
  char *dir = host_realpath(host_parent(path) ? path : ".");
  if (!dir) {
    zx_error("cannot resolve C source directory: %s", input);
  }
  const char *name = package_path(&f->arena, dir, base);
  free(dir);
  return name;
}

static void declare_core(Frontend *f, Scope *scope);

static SourceModule *load_sources(Frontend *f, const char *path, Scope *builtins,
                                  int runtime, const char *inline_source,
                                  const char **files, size_t count, const char *c_input,
                                  Node *declarations);

#include "library_record.h"

#ifdef BATCH_C_IMPORTS
static const char *c_import_path(Frontend *, SourceModule *, const char *);
static SourceModule *load_c_import(Frontend *, SourceModule *, const char *);

static PendingC **pending_c(Frontend *f, const char *path) {
  PendingC **slot = &f->import_cache->pending[import_hash(path) % 256];
  while (*slot && strcmp((*slot)->input->path, path)) {
    slot = &(*slot)->next;
  }
  return slot;
}

/* Only the lexer runs ahead. Keep pending siblings visible to nested imports,
 * and enter each module in the ordinary depth-first order, including cycles. */
static void batch_imports(Frontend *f, SourceModule *from, CImportCall *calls) {
  size_t count = 0;
  for (CImportCall *item = calls; item; item = item->next) {
    item->name = c_import_path(f, from, item->name);
    count += ends(item->name, ".c");
  }
  C99BatchInput *inputs =
      count ? source_alloc(&f->arena, count * sizeof *inputs) : NULL;
  size_t n = 0;
  for (CImportCall *item = calls; item && count > 1; item = item->next) {
    const char *path = item->name;
    if (!ends(path, ".c")) {
      continue;
    }
    ModuleEntry *e = *module_bucket(f, path);
    while (e && strcmp(e->module.path, path)) {
      e = e->next;
    }
    PendingC **slot = pending_c(f, path);
    if (e || *slot) {
      continue;
    }
    PendingC *pending = *slot = source_alloc(&f->arena, sizeof *pending);
    C99BatchInput *input = pending->input = &inputs[n++];
    input->path = path;
    pending->text = frontend_read_source(f, path, &pending->length);
    input->source.length = pending->length;
    input->source.text = pending->text;
  }
  if (n) {
    CompilerProfile phase;
    compiler_profile_enter(&phase, "c99.lex.batch", from->path);
    c99_batch_start(f, inputs, n, c99_gpu_batch);
    compiler_profile_leave(&phase);
  }
  for (CImportCall *item = calls; item; item = item->next) {
    item->call->import = load_c_import(f, from, item->name);
  }
}
#endif

/* Runs STEP for M. An error in the text of a file that only import() loads gives 0: the
 * import then fails when the program runs. */
static int accept_module(Frontend *f, SourceModule *m,
                         void (*step)(Frontend *, SourceModule *)) {
  Arena *arena = &f->arena;
  jmp_buf syntax, *outer = arena->module_syntax;
  if (!f->loads_dynamic || !frontend_javascript(m)) {
    arena->module_syntax = NULL;
    step(f, m);
    arena->module_syntax = outer;
    return 1;
  }
  if (setjmp(syntax)) {
    arena->module_syntax = outer;
    return 0;
  }
  arena->module_syntax = &syntax;
  step(f, m);
  arena->module_syntax = outer;
  return 1;
}

#ifndef ZIRAN_WITHOUT_TREE
#include "json_module.h"
#endif

static void parse_module(Frontend *f, SourceModule *m) {
  (void)f;
  m->tree = parse_script_source(&m->source, m->script, 0);
}

static void declare_module(Frontend *f, SourceModule *m) {
  frontend_declare_javascript(f, m);
}

static void refuse_module(SourceModule *m) {
  m->scope->symbols = NULL;
  m->scope->buckets = NULL;
  m->scope->symbol_count = m->scope->bucket_count = 0;
  m->tree = source_node(&m->source, N_BLOCK, 0);
  m->tree->scope = m->scope;
  m->missing_request = m->tree;
  m->link_error = m->source.arena->module_error;
}

/* A module that is already loaded from another copy of the same package, or NULL. A
 * project can lock a package that the compiler's own SDK also supplies, such as the
 * library behind every Lua program. Both copies have one identity, and an image holds
 * each identity once, so the copy that was loaded first serves both. */
static SourceModule *same_package_file(Frontend *f, const char *path, int file_only) {
  const char *name = strrchr(path, '/'), *id = NULL;
  for (SourceModule *m = f->modules; name && m; m = m->next) {
    const char *other = strrchr(m->path, '/');
    if (m->file_only != file_only || !other || strcmp(other, name)) {
      continue;
    }
    if (!id) {
      id = module_id(f, path);
      if (strncmp(id, PACKAGE_ID, sizeof(PACKAGE_ID) - 1)) {
        return NULL;
      }
    }
    if (!strcmp(module_id(f, m->path), id)) {
      return m;
    }
  }
  return NULL;
}

static SourceModule *load_module(Frontend *f, const char *path, Scope *builtins,
                                 int runtime, const char *inline_source) {
  for (AmbientModule *a = f->import_cache->ambient; a; a = a->next) {
    if (path == a->path) {
      return load_sources(f, path, builtins, runtime, "", NULL, 0, NULL, a->tree);
    }
  }
  return load_sources(f, path, builtins, runtime, inline_source, NULL, 0, NULL, NULL);
}

/* The module with the types that the C file M declares, or NULL. An import that leads
 * back to M can ask for them before M is complete. */
static SourceModule *declared_module(Frontend *f, SourceModule *m) {
  ModuleEntry *entry = (ModuleEntry *)m;
  C99 *c = m->c99;
  if (entry->types || !c) {
    return entry->types;
  }
  const char *types_text = c->type_source;
#ifdef ZIRAN_WITHOUT_TYPESCRIPT
  if (types_text) {
    source_error(&m->source, 0,
                 "zxv_type_source requires TypeScript declarations; "
                 "this compiler has no TypeScript support");
  }
#endif
  if (c->declared_public || types_text) {
    char *id = source_alloc(&f->arena, strlen(m->path) + sizeof "#types");
    sprintf(id, "%s#types", m->path);
    SourceModule *input = source_alloc(&f->arena, sizeof *input);
    Source *source = &input->source;
    *source = (Source){id, types_text ? types_text : "",
                       types_text ? strlen(types_text) : 0, &f->arena};
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
    if (types_text) {
      /* Only a user's explicit zxv_type_source needs the source grammar. */
      parse_module(f, input);
      entry->declarations = input->tree;
    }
#endif
    Node *tree =
        c->declared_public ? declared_types(f, m, c, source) : entry->declarations;
    if (tree) {
#ifndef ZIRAN_COMPILER_ZX
      if (record_path(f, m, "ZIRAN_PRELINK_WRITE")) {
        declaration_write(&entry->saved_declarations, tree, 0);
      }
#endif
      f->import_cache->typed = entry;
      load_sources(f, id, f->builtins, 0, source->text, NULL, 0, NULL, tree);
    }
  }
  return entry->types;
}

/* The rest of a C file after its text: its imports, the check of the types that it
 * declares and its exports. A file that was only read for its types comes here when no
 * other C file is incomplete, so that files can name each other's types. */
static SourceModule *complete_c_module(Frontend *f, SourceModule *m, const char **files,
                                       size_t count) {
  ModuleEntry *entry = (ModuleEntry *)m;
  ImportCache *cache = f->import_cache;
  Scope *builtins = f->builtins;
  C99 *c = m->c99;
  m->state = 1;
  cache->incomplete++;
#ifdef BATCH_C_IMPORTS
  if (entry->c_imports && c99_text_reader && !getenv("ZIRAN_PRELINK_READ")) {
    batch_imports(f, m, entry->c_imports);
    entry->c_imports = NULL;
  }
#endif
  for (CImportCall *item = entry->c_imports; item; item = item->next) {
    item->call->import = frontend_import(f, m, item->name);
  }
  if (m->required_libraries[LIBRARY_JSON] &&
      !(f->console_without_json && ends(m->path, "/javascript/console.c"))) {
    require_javascript_library(f, m, builtins, &m->javascript_json, "javascript/json");
  }
  if (m->required_libraries[LIBRARY_REGEXP]) {
    require_javascript_library(f, m, builtins, &m->javascript_regexp,
                               "javascript/regexp");
  }
  SourceModule *types = declared_module(f, m);
  if (types) {
    for (Node *n = types->tree->items; n; n = n->next) {
      /* An ambient `declare function` parses as a variables binding whose
         annotation carries the signature. */
      if (n->kind != N_TYPE && n->kind != N_INTERFACE &&
          !(n->kind == N_IMPORT && (n->flags & F_TYPE_ONLY)) &&
          !(n->kind == N_VARIABLES && (n->flags & F_AMBIENT)) &&
          !((n->kind == N_EMPTY || n->kind == N_BLOCK) && (n->flags & F_NAMESPACE)) &&
          !(c->declared_public && n->kind == N_EXPORT)) {
        source_error(n->source, n->start, "expected type declarations only");
      }
    }
    /* The synthetic module never joins the runtime, so the normal check
       pass skips it. Check it here: only then do the declared signatures
       carry types and can override a C export's inferred public type. */
    frontend_check(f, types);
    m->scope->parent = types->scope;
    for (Symbol *s = types->scope->symbols; s; s = s->next) {
      if (s->is_type && !strcmp(s->name, "_kw_default")) {
        s->declaration->flags |= F_EXPORT;
        frontend_declare(f, m->scope, "default", s->declaration, 1)->alias = s;
      } else if (s->is_type && (s->declaration->flags & (F_EXPORT | F_NAMESPACE))) {
        frontend_declare(f, m->scope, s->name, s->declaration, 1)->alias = s;
      }
    }
  }
  for (CExport *binding = c->exports; binding; binding = binding->next) {
    Node *n = source_node(&m->source, N_NAME, 0);
    n->text = binding->name;
    n->flags = F_EXPORT;
    /* C publishes its types through inference from the exported C
       declaration; a written `declare function` narrows the inference. */
    CExpr *value = binding->call->args->next;
    SourceModule *imported = NULL;
    int takes_arguments = 0, host_op = 0;
    Type *t = NULL;
    if (value && value->kind == CX_CALL && value->a->kind == CX_NAME) {
      const char *op = value->a->text;
      if (!strcmp(op, "__zxv_bind") || !strcmp(op, "__zxv_bind_method")) {
        takes_arguments = 1;
        value = value->args;
      } else if (!strcmp(op, "__zxv_callback")) {
        /* A callback exports the C declaration it wraps. */
        value = value->args;
        while (value && value->kind != CX_NAME) {
          value = value->next;
        }
      } else if (!strcmp(op, "__zxv_native")) {
        /* A native operation is a host dispatch target: no C body exists
           to infer from, so the public type stays opaque. */
        host_op = 1;
      } else if (!strcmp(op, "__zxv_import")) {
        /* A re-export carries the imported sibling export's inferred
           type; the parse already loaded the sibling module. */
        imported = value->import;
        value = value->args && value->args->next ? value->args->next : NULL;
      } else {
        /* The value constructors of the module ABI build a known
           runtime shape; every other call infers from its callee. */
        t = exported_constructor_type(f, c, op, value->args);
        if (t) {
          value = NULL;
        }
      }
    }
    if (!host_op && !t && imported) {
      /* A re-export takes the sibling export's inferred type; the
         second argument names it as a literal. */
      Symbol *s = value ? frontend_find(imported->scope, value->text, 0) : NULL;
      if (!s) {
        source_error(&m->source, 0,
                     "cannot infer a public type for C export %s: %s is "
                     "not an export of %s",
                     binding->name, value ? value->text : "(missing)", imported->path);
      }
      t = s->type;
      value = NULL;
    }
    if (!host_op && !t && value) {
      t = exported_expr_type(f, c, value);
    }
    if (host_op) {
      t = frontend_primitive(f, TYPE_UNKNOWN);
    }
    if (types) {
      /* A written `declare function` or `declare const` overrides the
         inferred public type, matching the descriptor the image records
         for the export. */
      const char *name =
          strcmp(binding->name, "default") ? binding->name : "_kw_default";
      Symbol *declared = frontend_find(types->scope, name, 0);
      if (declared && declared->scope != types->scope) {
        declared = NULL; /* A built-in of the same name, such as Array. */
      }
      if (!declared && types->scope->queries) {
        declared = frontend_find(types->scope->queries, name, 0);
      }
      if (declared && declared->type) {
        t = declared->type;
      }
    }
    if (!t) {
      source_error(&m->source, 0,
                   "cannot infer a public type for C export %s; export a "
                   "function or a variable",
                   binding->name);
    }
    /* A bound C callback observes the supplied argument array. Keep this
       property local to the export, even for a shared signature alias. */
    if (takes_arguments) {
      Type *bound = source_alloc(&f->arena, sizeof *bound);
      *bound = *t;
      bound->takes_arguments = 1;
      t = bound;
    }
    Symbol *s = frontend_declare(f, m->scope, n->text, n, 0);
    s->module = m;
    s->type = t;
  }
  /* Keep each translation unit's macros, typedefs and static symbols private.
   * Register the other units before the entry so their globals initialize first.
   * The normal C link index resolves cross-unit calls after discovery. */
  for (size_t i = 0; i < count; i++) {
    char *unit = host_realpath(files[i]);
    if (!unit || !ends(unit, ".c")) {
      zx_error("cannot resolve C source: %s", files[i]);
    }
    if (!strcmp(unit, m->path)) {
      zx_error("repeated C entry source: %s", files[i]);
    }
    load_sources(f, unit, builtins, 1, NULL, NULL, 0, files[i], NULL);
    free(unit);
  }
  append_module(f, m);
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (!fn->defined || fn->is_static) {
      continue;
    }
    Node *n = source_node(&m->source, N_NAME, 0);
    n->text = fn->name;
    n->flags = F_EXPORT;
    Symbol *s = frontend_declare(f, m->scope, fn->name, n, 0);
    s->slot = 0;
    s->module = m;
    s->type = c99_host_type(f, fn->type);
  }
  m->state = 2;
  cache->incomplete--;
  while (!cache->incomplete && cache->waiting) {
    ModuleEntry *next = cache->waiting;
    cache->waiting = next->next_waiting;
    if (next->module.state == MODULE_WAITING) {
      complete_c_module(f, &next->module, NULL, 0);
    }
  }
  return m;
}

static SourceModule *load_sources(Frontend *f, const char *path, Scope *builtins,
                                  int runtime, const char *inline_source,
                                  const char **files, size_t count, const char *c_input,
                                  Node *declarations) {
  SourceModule *m = NULL;
  int types_only = f->import_cache->types_only;
  f->import_cache->types_only = 0;
  const Language *language = language_of(path);
  int file_only = language && language->file_only && language->file_only(f);
  ModuleEntry **bucket = module_bucket(f, path);
  for (ModuleEntry *e = *bucket; e; e = e->next) {
    m = &e->module;
    if (m->file_only == file_only && !strcmp(m->path, path)) {
      if (m->state == MODULE_WAITING) {
        return types_only ? m : complete_c_module(f, m, NULL, 0);
      }
      if (m->state == 1) {
        if (types_only || !runtime ||
            (m->tree && (frontend_javascript(m) ||
                         (f->arena.diagnostic_root &&
                          frontend_script_kind(path) == SCRIPT_TYPED)))) {
          return m;
        }
        source_error(&m->source, 0, "cyclic module initialization is unsupported");
      }
      if (!runtime || m->index >= 0) {
        return m;
      }
      if (ends(path, ".zx")) {
        binary_module(f, m, NULL);
        return m;
      }
      m->state = 1;
      goto imports;
    }
  }
  SourceModule *same = same_package_file(f, path, file_only);
  if (same) {
    return load_sources(f, same->path, builtins, runtime, inline_source, files, count,
                        c_input, declarations);
  }
  ModuleEntry *entry = source_alloc(&f->arena, sizeof *entry);
  m = &entry->module;
  compiler_profile_count("modules.discovered", 1);
  m->path = source_text(&f->arena, path, strlen(path));
  m->index = -1;
  m->state = 1;
  if (declarations && f->import_cache->typed) {
    f->import_cache->typed->types = m;
    f->import_cache->typed = NULL;
  }
  m->file_only = file_only;
  m->source = (Source){m->path, NULL, 0, &f->arena};
  /* C resolves its own names. Populate the shared parent on the first
   * other module, including imports reached through a C entry point. */
  int assembly = language_assembly(strrchr(path, '.'));
  if (!builtins->symbols && !assembly && !ends(path, ".c")) {
    declare_core(f, builtins);
  }
  m->scope = frontend_scope(f, builtins, NULL);
  m->next = f->modules;
  f->modules = m;
  entry->next = *bucket;
  *bucket = entry;
  if (ends(path, ".zx")) {
    /* One decode serves both the type binding and the code merge. */
    ZxRuntime *input = calloc(1, sizeof *input);
    if (!input) {
      zx_error("out of memory");
    }
    zx_load_file(input, m->path);
    binary_types(f, m, input);
    if (runtime) {
      binary_module(f, m, input);
    }
    compiler_dispose(input);
    free(input);
    m->state = 2;
    return m;
  }
  if (ends(path, ".css")) {
    /* Each external stylesheet owns its initializer. Its synthetic import
     * reads the resource directly rather than importing the module again. */
    m->source.text = "";
    m->tree = source_node(&m->source, N_BLOCK, 0);
    m->tree->scope = m->scope;
    Node *style = m->tree->items = source_node(&m->source, N_IMPORT, 0);
    const char *base = strrchr(path, '/');
    char *relative = source_alloc(&f->arena, strlen(base) + 2);
    sprintf(relative, ".%s", base);
    style->text = relative;
    goto imports;
  }
  m->language = language;
  if (language && language->read) {
    if (inline_source) {
      m->source.length = strlen(inline_source);
      m->source.text = source_text(&f->arena, inline_source, m->source.length);
    } else {
      m->source.text = frontend_read_source(f, path, &m->source.length);
    }
    language->read(f, m);
    if (m->tree) {
      goto parsed;
    }
    append_module(f, m);
    Node *n = source_node(&m->source, N_NAME, 0);
    n->text = "default";
    n->flags = F_EXPORT;
    Symbol *s = frontend_declare(f, m->scope, "default", n, 0);
    s->slot = 0;
    s->module = m;
    s->type = frontend_primitive(f, TYPE_ANY);
    m->state = 2;
    return m;
  }
  if (assembly || ends(path, ".c")) {
    C99 *c = NULL;
#ifdef BATCH_C_IMPORTS
    PendingC **slot = pending_c(f, path);
    PendingC *pending = *slot;
    if (pending) {
      *slot = pending->next;
      c = pending->input->unit;
      m->source.text = pending->text;
      m->source.length = pending->length;
    } else
#endif
    {
      m->source.text = frontend_read_source(f, path, &m->source.length);
    }
    if (assembly) {
#ifdef ZIRAN_WITHOUT_C99
      zx_error("%s: this compiler has no assembly support", path);
#else
      char *text = assembly_program(f, &m->source, files, count);
      count = 0; /* Already linked, no additional C translation units. */
      m->source.length = strlen(text);
      compiler_profile_count("assembly.c99.bytes", m->source.length);
      m->source.text = source_text(&f->arena, text, m->source.length);
      free(text);
#endif
    }
    if (runtime && !strcmp(module_id(f, path), PACKAGE_ID "ziran/lua/lua.c")) {
      /* A module written in C can return Lua tables without any Lua source. */
      f->lua_tables = m;
    }
    if (c_input && m->next) {
      entry->part_read = getenv("ZIRAN_C_PART_READ");
      entry->part_write = getenv("ZIRAN_C_PART_WRITE");
      if ((entry->part_read || entry->part_write) && (!m->next->c99 || m->next->next)) {
        zx_error("C part requires two standalone C units");
      }
    }
    if (read_library(f, m)) {
      if (c) {
        free(c->tokens);
      }
      return m;
    }
    CompilerProfile phase;
    compiler_profile_enter(&phase, "c99.lex", m->path);
#ifdef BATCH_C_IMPORTS
    if (pending) {
      c99_batch_finish(pending->input, m);
    } else
#endif
    {
      c = source_alloc(&f->arena, sizeof *c);
      c->frontend = f;
      c->module = m;
      c99_frontend(c);
      c99_lex(c, c_input ? c_source_name(f, c_input, m->path) : m->path, m->source.text,
              m->source.length);
    }
    compiler_profile_leave(&phase);
    compiler_profile_count("c99.tokens.lexed", c->count);
    compiler_profile_enter(&phase, "c99.preprocess", m->path);
    c99_preprocess(c);
    compiler_profile_leave(&phase);
    compiler_profile_count("c99.tokens.preprocessed", c->count);
    compiler_profile_enter(&phase, "c99.parse", m->path);
    /* The imports come after the text, so that a file that one of them leads to can
     * name the types of this one. */
    CImportCall *calls = NULL;
    c->import_tail = &calls;
    c99_parse(c);
    c->import_tail = NULL;
    m->c99 = c;
    compiler_profile_leave(&phase);
    compiler_profile_count("c99.modules.parsed", 1);
    if (!calls && !count && !m->next && (m->tree = c99_print_program(c))) {
      /* The simple stdio lowering produces a script importing ziran.print. */
      if (!builtins->symbols) {
        declare_core(f, builtins);
      }
      m->c99 = NULL;
      goto parsed;
    }
    entry->c_imports = calls;
    if (types_only) {
      m->state = MODULE_WAITING;
      entry->next_waiting = f->import_cache->waiting;
      f->import_cache->waiting = entry;
      return m;
    }
    return complete_c_module(f, m, files, count);
  }
  if (inline_source) {
    m->source.length = strlen(inline_source);
    m->source.text = source_text(&f->arena, inline_source, m->source.length);
  } else {
    m->source.text = frontend_read_source(f, path, &m->source.length);
  }
  m->script = f->website && (frontend_script_kind(path) & (SCRIPT_JS | SCRIPT_MJS));
  m->inline_script = inline_source != NULL;
  if (declarations) {
    m->tree = declarations;
    goto parsed;
  }
  if (ends(path, ".json")) {
    compiler_json_read(f->runtime,
                       zx_utf8_bytes(f->runtime, m->source.text, m->source.length),
                       m->path);
#ifndef ZIRAN_WITHOUT_TREE
    m->tree = json_module(f->runtime, &m->source);
    goto parsed;
#else
    source_error(&m->source, 0, "JSON modules require the tree pipeline");
#endif
  }
  CompilerProfile parsing;
  compiler_profile_enter(&parsing, "frontend.parse", m->path);
  /* A declaration-only JavaScript dependency supplies its syntax and class
   * shapes. Its own checkJs diagnostics belong to its source-file check. */
  int checked = f->arena.check_js;
  if (!runtime && path == f->import_cache->js_query_path) {
    f->arena.check_js = 0;
  }
  m->tree = language ? language->parse(f, &m->source, files, count, !m->next)
            : ends(path, ".html") || ends(path, ".htm") ? frontend_html(&m->source)
                                                        : NULL;
  if (!m->tree && !accept_module(f, m, parse_module)) {
    refuse_module(m);
  }
  f->arena.check_js = checked;
  compiler_profile_leave(&parsing);
parsed:
  if (m->script && (m->tree->flags & F_WEB_SCRIPT)) {
    source_error(&m->source, 0, "reserved host script extension in website");
  }
  m->tree->scope = m->scope;
  if (!m->script) {
    import_globals(f, m);
  }
  // Type declarations exist before traversing imports, including type cycles.
  for (Node *n = m->tree->items; n; n = n->next) {
    /* Ambient enums and classes export their paired type declarations. */
    if (n->kind == N_VARIABLES && (n->flags & F_AMBIENT) && (n->flags & F_EXPORT) &&
        n->next && n->next->kind == N_TYPE &&
        (n->next->flags & (F_ENUM | F_TEMPLATE)) && n->items && n->items->a &&
        n->items->a->text && !strcmp(n->items->a->text, n->next->text)) {
      n->next->flags |= F_EXPORT;
    }
    if (n->kind == N_TYPE || n->kind == N_INTERFACE) {
      n->scope = m->scope;
      n->symbol = frontend_declare(f, m->scope, n->text, n, 1);
    }
    if (n->kind == N_EMPTY && (n->flags & F_NAMESPACE) && (n->flags & F_EXPORT) &&
        n->text && f->import_cache->no_emit) {
      Symbol *existing = frontend_find(m->scope, n->text, SYMBOL_NAMESPACE);
      if (!existing || existing->scope != m->scope) {
        frontend_declare(f, m->scope, n->text, n, SYMBOL_NAMESPACE);
      }
    }
    /* The imported name may be await, but its local binding cannot. */
    if (n->kind == N_IMPORT && frontend_script_kind(m->path) == SCRIPT_TYPED) {
      for (Node *b = n->items; b; b = b->next) {
        if (b->a && b->a->text && !strcmp(b->a->text, "await") &&
            strcmp(b->text, "*")) {
          source_diagnostic(
              b->source, b->a->start,
              "TS1262: 'await' is reserved at the top level of a module.");
        }
      }
    }
  }
  if (!frontend_javascript(m)) {
    frontend_declare_classes(f, m);
  }
  expand_star_exports(f, m, builtins);
imports:
  if (!runtime && !m->scope->queries) {
    m->scope->queries = frontend_scope(f, m->scope, NULL);
  }
  if (runtime && frontend_javascript(m)) {
    // Publish declarations before following a cyclic import. Module ids are
    // assigned after binding and selected compatibility dependencies load.
    if (!accept_module(f, m, declare_module)) {
      refuse_module(m);
    }
  }
  ModuleImport **tail = &m->imports;
  for (Node *n = m->tree->items; n; n = n->next) {
    if (n->kind == N_IMPORT && !n->b) {
      // An inferred return may use a mapped SDK value, even without an
      // explicit signature. Bind its declaration in the query scope only.
      /* Inline C signatures may use a type that never appears in a local alias. */
      if (!runtime && !(inline_source && (n->flags & F_TYPE_ONLY)) &&
          !declaration_import(m->tree, n) &&
          (!n->items || n->text[0] == '.' || host_absolute(n->text) ||
           !package_has_mapping(f, n->text))) {
        continue;
      }
      if (n->c) {
        source_error(n->source, n->c->start, "unsupported import attribute '%s'",
                     n->c->text);
      }
      if (!strcmp(n->text, "ziran")) {
        for (Node *b = n->items; b; b = b->next) {
          if (b->a->symbol) {
            continue;
          }
          int is_type = (n->flags | b->flags) & F_TYPE_ONLY;
          Symbol *original = frontend_find(builtins, b->text, !!is_type);
          if (!original && !is_type) {
            original = frontend_find(builtins, b->text, 1);
          }
          if (!original) {
            source_error(b->source, b->start, "unknown core import %s", b->text);
          }
          Symbol *s = frontend_declare(f, m->scope, b->a->text, b, original->is_type);
          s->alias = original;
          b->a->symbol = s;
        }
        continue;
      }
      const char *name = n->text;
      if (!m->script && ends(name, ".css?inline")) {
        name = source_text(&f->arena, name, strlen(name) - strlen("?inline"));
        n->flags |= F_IMPORT_TEXT;
      } else if (!m->script && ends(name, ".txt?resource")) {
        name = source_text(&f->arena, name, strlen(name) - strlen("?resource"));
        n->flags |= F_IMPORT_RESOURCE;
      } else if (!m->script && ends(name, "?no-inline")) {
        name = source_text(&f->arena, name, strlen(name) - strlen("?no-inline"));
        n->flags |= F_IMPORT_URL;
      }
      int embedded = n->flags & F_IMPORT_RESOURCE;
      int text = (n->flags & F_IMPORT_TEXT) || (!embedded && ends(name, ".txt"));
      int stylesheet = !text && ends(name, ".css");
      int binary = embedded || binary_resource_mime(name) != NULL;
      if (((n->flags & F_IMPORT_URL) && (!binary || text)) || (text && binary)) {
        source_error(n->source, n->start, "incompatible resource import %s", n->text);
      }
      int resource = text || stylesheet || binary;
      const char *target =
          m->script ? frontend_script_path(f, m, n)
          : resource
              ? frontend_asset_path(f, n, name)
              : resolve_request(f, m, n, name, 1, runtime && frontend_javascript(m));
      if (!target) {
        if (!m->script && !(n->flags & F_ASYNC) && !m->missing_request) {
          m->missing_request = n;
        }
        continue;
      }
      n->a = source_node(&m->source, N_STRING, n->start);
      n->a->text = target;
      if (resource) {
        if (!runtime || (n->items && n->items->a->symbol)) {
          continue;
        }
        if (stylesheet && n->items) {
          source_error(n->source, n->start, "stylesheets use side-effect imports");
        }
        /* A shared component must have the same initializer in every image,
         * including when another dependency already loaded its CSS from C.
         * Give the stylesheet one module identity across all frontends. */
        if (stylesheet && !ends(m->path, ".css")) {
          SourceModule *style = load_module(f, target, builtins, 1, NULL);
          *tail = source_alloc(&f->arena, sizeof **tail);
          (*tail)->target = style;
          tail = &(*tail)->next;
          n->a = NULL;
          continue;
        }
        if (!stylesheet &&
            (!n->items || n->items->next || strcmp(n->items->text, "default"))) {
          source_error(n->source, n->start, "resources use a default import");
        }
        if (n->items) {
          Symbol *s = frontend_declare(f, m->scope, n->items->a->text, n->items, 0);
          s->module = m;
          n->items->a->symbol = s;
          if (text || (n->flags & F_IMPORT_URL)) {
            s->type = frontend_primitive(f, ZX_STRING);
          } else if (!m->script && number_asset(f, m, n->text)) {
            n->flags |= F_IMPORT_ASSET;
            s->type = frontend_primitive(f, ZX_NUMBER);
          } else {
            Node resource = {.kind = N_TYPE_NAME,
                             .text = "Resource",
                             .source = n->source,
                             .start = n->start};
            s->type = frontend_type(f, m->scope, &resource);
          }
        }
      } else {
        int values = !(n->flags & F_TYPE_ONLY) && !n->items;
        for (Node *b = n->items; b; b = b->next) {
          if (!((n->flags | b->flags) & F_TYPE_ONLY)) {
            values = 1;
          }
        }
        int lazy = (n->flags & F_ASYNC) && !(n->flags & F_IMPORT_DEFER);
        f->loads_dynamic += lazy;
        f->import_cache->types_only = declares_c_types(m) && (n->flags & F_TYPE_ONLY);
        SourceModule *dependency =
            load_module(f, target, builtins, runtime && values, NULL);
        f->loads_dynamic -= lazy;
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
        if (f->arena.check_js && f->import_cache->no_emit && (n->flags & F_TYPE_ONLY) &&
            frontend_script_kind(m->path) == SCRIPT_JS && dependency->tree &&
            frontend_script_kind(target) == SCRIPT_JS &&
            !js_project_module(dependency->tree)) {
          source_diagnostic(n->source, n->start, "TS2306: File '%s' is not a module.",
                            target);
          continue;
        }
#endif
        if (ends(target, ".json")) {
          check_json_members(m, n, dependency);
        }
        if (runtime && values && !n->items && dependency->c99) {
          dependency->effect_target = 1;
        }
        if (runtime && (n->flags & F_ASYNC)) {
          if (!n->items) {
            dependency->linked_target = 1;
            if (dependency->tree && javascript_namespace_source(dependency->path)) {
              ModuleImport *edge = source_alloc(&f->arena, sizeof *edge);
              *edge = (ModuleImport){.target = dependency, .next = m->requested};
              m->requested = edge;
              m->required_libraries[LIBRARY_PROXY] |= PROXY_MODULE_OBJECTS;
              dependency->namespace_used = dependency->object_maker = 1;
            }
          } else if (!(n->flags & F_IMPORT_DEFER)) {
            dependency->dynamic_target = 1;
          }
        } else if (runtime && values && dependency->tree) {
          *tail = source_alloc(&f->arena, sizeof **tail);
          (*tail)->target = dependency;
          (*tail)->defer = !!(n->flags & F_IMPORT_DEFER);
          (*tail)->mixed = frontend_javascript(m) != frontend_javascript(dependency);
          tail = &(*tail)->next;
        }
        if (dependency->c99 && !m->next && m->tree && values) {
          export_imported_view(f, m, dependency, n);
        }
        for (Node *b = n->items; b; b = b->next) {
          int is_type = !!((n->flags | b->flags) & F_TYPE_ONLY);
          if (b->a->symbol && strcmp(b->text, "*")) {
            /* A visit for the types alone gave the name its type, not its value. */
            if (!runtime || is_type || b->a->symbol->is_type != 1 ||
                !module_export(dependency, b->text, 0)) {
              continue;
            }
          }
          if (is_type) {
            b->flags |= F_TYPE_ONLY;
          }
          if (!strcmp(b->text, "*")) {
            if (!(n->flags & F_ASYNC)) {
              import_module_types(f, m, b, dependency);
            }
            if (is_type) {
              if (b->b && !b->a->symbol) {
                import_namespace_query(f, m, b, dependency);
              }
              continue;
            }
            if (runtime && (n->flags & F_IMPORT_DEFER)) {
              m->required_libraries[LIBRARY_PROXY] |= PROXY_ALL;
              dependency->defer_target = 1;
              b->b->flags |= F_IMPORT_DEFER;
            }
            if (runtime && m->script && !(n->flags & F_IMPORT_DEFER)) {
              // The browser installs a live namespace before evaluation. The
              // parser's synthetic object literal would snapshot its values.
              n->next->kind = N_EMPTY;
              b->a->symbol->namespace_module = dependency;
              if (!dependency->script_entry) {
                dependency->script_entry = SCRIPT_IMPORT;
              }
            } else if (runtime) {
              import_namespace(f, m, b, dependency, 1);
              int live = !b->c && dependency->tree &&
                         javascript_namespace_source(m->path) &&
                         javascript_namespace_source(dependency->path);
              if (live || (n->flags & (F_ASYNC | F_IMPORT_DEFER))) {
                b->b->symbol = source_alloc(&f->arena, sizeof(Symbol));
                b->b->symbol->namespace_module = dependency;
              }
              if (live && !(n->flags & F_IMPORT_DEFER)) {
                b->b->symbol->module_object = MODULE_OBJECT_UNUSED;
                Node *decl = module_object_declaration(n, b->b);
                if ((n->flags & F_ASYNC) || (decl && (decl->flags & F_EXPORT)) ||
                    exports_binding(m, b->a->text)) {
                  frontend_use_module(m, b->b);
                }
                if (n->flags & F_ASYNC) {
                  b->b->symbol->module_object = MODULE_OBJECT_AWAITED;
                }
                hoist_module_object(m, n, b->b);
              }
            } else if (f->import_cache->no_emit && b->b &&
                       frontend_script_kind(m->path) == SCRIPT_TYPED) {
              import_namespace(f, m, b, dependency, 0);
            }
            continue;
          }
          if (runtime && !is_type && dependency->state == 1 && frontend_javascript(m)) {
            /* A cyclic import can see a published forwarding slot before
             * that slot's own import has been resolved. Trace it to its owner. */
            const char *file, *text;
            export_origin(f, m, b->a->text, &file, &text);
            if (m->link_error) {
              continue;
            }
          }
          Symbol *original = is_type ? type_export(types_module(f, dependency), b->text)
                                     : module_export(dependency, b->text, 0);
          /* A merged class and function default has a callable value as well
           * as the class instance type. The producer reports the bad merge. */
          if (original && !is_type && f->arena.diagnostic_root &&
              !strcmp(b->text, "default") && original->declaration &&
              (original->declaration->flags & F_CLASS) && dependency->tree) {
            for (Node *d = dependency->tree->items; d; d = d->next) {
              if (d->kind == N_FUNCTION && (d->flags & F_DEFAULT) && d->symbol) {
                original = d->symbol;
                break;
              }
            }
          }
          if (!original && !is_type && dependency->state == 1 &&
              f->arena.diagnostic_root && !strcmp(b->text, "default") &&
              frontend_script_kind(target) == SCRIPT_TYPED) {
            /* A back edge may reach a class or function before its module
             * has bound the declaration. Link the alias once binding ends. */
            ModuleEntry *entry = (ModuleEntry *)dependency;
            for (Node *d = dependency->tree->items; d; d = d->next) {
              if ((d->flags & F_DEFAULT) &&
                  (d->kind == N_FUNCTION || d->kind == N_EXPORT)) {
                if (!entry->pending_default) {
                  entry->pending_default = frontend_declare(
                      f, frontend_scope(f, NULL, NULL), "default", d, 0);
                }
                original = entry->pending_default;
                break;
              }
            }
          }
          if (!original && is_type && f->arena.check_js &&
              frontend_script_kind(target) == SCRIPT_JS &&
              !strncmp(b->a->text, "[[TypeImport", 12) && dependency->type_exports) {
            missing_commonjs_member(b->source, b->start, dependency, b->text);
            /* Bind the erroneous reference to prevent a second diagnostic
             * naming the parser's private synthetic identifier. */
            Node *error = class_node(b, N_TYPE, b->a->text);
            error->scope = m->scope;
            error->annotation = class_node(b, N_TYPE_NAME, "any");
            b->a->symbol = frontend_declare(f, m->scope, b->a->text, error, 1);
            continue;
          }
          if (!original && !is_type) {
            original = type_export(dependency, b->text);
          }
          if (!original) {
            original = shorthand_export(f, dependency, target, b->text, is_type);
          }
          /* A type-only import can name a function or variable for typeof.
           * Its alias never enters runtime name lookup or module emission. */
          if (is_type || !runtime ||
              ((!original || original->is_type) && dependency->type_exports)) {
            Symbol *value = query_export(dependency, b->text);
            if (value) {
              if (!m->scope->queries) {
                m->scope->queries = frontend_scope(f, m->scope, NULL);
              }
              Symbol *alias = frontend_declare(f, m->scope->queries, b->a->text, b, 0);
              alias->alias = value;
              if (!original || !original->is_type) {
                if (is_type || runtime) {
                  b->a->symbol = alias;
                } else {
                  import_instance_type(f, m, dependency, b);
                }
                import_namespace_types(f, m, dependency, b);
                continue;
              }
            }
          }
          if (!runtime && !is_type && !original) {
            continue;
          }
          if (!original && is_type && f->arena.check_js && f->import_cache->no_emit &&
              frontend_script_kind(m->path) == SCRIPT_JS && !(n->flags & F_ASYNC)) {
            if (!strcmp(b->text, "default")) {
              source_error(b->source, b->start,
                           "TS1192: Module '%s' has no default export.", name);
            }
            if (query_export(dependency, "default") ||
                type_export(dependency, "default")) {
              source_error(b->source, b->start,
                           "TS2614: Module '%s' has no exported member '%s'. Did you "
                           "mean to use 'import %s from \"%s\"' instead?",
                           name, b->text, b->text, name);
            }
            source_error(b->source, b->start,
                         "TS2305: Module '%s' has no exported member '%s'.", name,
                         b->text);
          }
          if (!original && f->arena.diagnostic_root && !strcmp(b->text, "default") &&
              frontend_script_kind(m->path) == SCRIPT_TYPED &&
              frontend_script_kind(target) == SCRIPT_TYPED) {
            source_error(b->source, b->start,
                         "TS1192: Module '%s' has no default export.", name);
          }
          if (!original && frontend_script_kind(m->path) == SCRIPT_TYPED &&
              strcmp(b->text, "default") &&
              frontend_script_kind(target) == SCRIPT_TYPED) {
            if (f->import_cache->no_emit) {
              if (is_type) {
                check_alias_cycle(f, dependency, b->text);
              }
              Symbol *ns = frontend_find(dependency->scope, b->text, SYMBOL_NAMESPACE);
              if (ns && ns->scope == dependency->scope && ns->declaration &&
                  (ns->declaration->flags & F_EXPORT)) {
                b->a->symbol =
                    frontend_declare(f, m->scope, b->a->text, b, SYMBOL_NAMESPACE);
                b->a->symbol->alias = ns;
                import_namespace_types(f, m, dependency, b);
                continue;
              }
            }
            const char *suggestion = dependency->tree && f->import_cache->no_emit
                                         ? suggest_export(f, dependency, b->text)
                                         : NULL;
            if (suggestion) {
              source_error(b->source, b->start,
                           "TS2724: Module '%s' has no exported member named '%s'. Did "
                           "you mean '%s'?",
                           name, b->text, suggestion);
            }
            source_error(b->source, b->start,
                         "TS2305: Module '%s' has no exported member '%s'.", name,
                         b->text);
          }
          /* Only explicitly exported declarations can cross source modules. */
          if (f->loads_dynamic && !original && frontend_javascript(m)) {
            refuse_export(f, m, b);
            continue;
          }
          if (!original ||
              (dependency->tree && !(original->declaration->flags & F_EXPORT))) {
            source_error(b->source, b->start, "module does not export %s", b->text);
          }
          Symbol *s = frontend_declare(f, m->scope, b->a->text, b, original->is_type);
          s->alias = original;
          b->a->symbol = s;
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
          if (f->import_cache->no_emit && original->declaration) {
            forward_const_enum(f, n, b->a->text,
                               frontend_resolve(original)->declaration);
          }
#endif
          if (runtime && !m->script && !original->is_type &&
              javascript_namespace_source(m->path)) {
            forward_live_export(m, s);
          }
          if (!original->is_type) {
            import_instance_type(f, m, dependency, b);
            import_namespace_types(f, m, dependency, b);
          }
        }
      }
    }
  }
  forward_class_types(f, m);
  for (Node *n = m->tree->items; n; n = n->next) {
    /* A quoted module in an external module augments an existing import.
     * Probe bare names without making a missing package a fatal load error. */
    if (quoted_module(n) && (n->flags & F_EXPORT)) {
      const char *name = n->text;
      ImportDomain domain = library_sdk(f, m->path) ? SDK_IMPORT : PROJECT_IMPORT;
      int found = name[0] == '.' || host_absolute(name)
                      ? resolve_request(f, m, n, name, 1, 1) != NULL
                      : *import_slot(f, name, PACKAGE_SOURCE, domain) ||
                            *import_slot(f, name, PACKAGE_TYPES, domain) ||
                            package_has_mapping(f, name);
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
      if (!found && f->import_cache->no_emit && name[0] != '.' &&
          !host_absolute(name)) {
        found = project_module(f, name) != NULL;
      }
#endif
      if (!found) {
        source_diagnostic(
            n->source, n->name_start,
            "TS2664: Invalid module name in augmentation, module '%s' cannot be found.",
            name);
      }
    }
    if (n->kind == N_EXPORT && !n->text && !frontend_javascript_source(&m->source)) {
      /* A default export of an erased namespace forwards the import alias
       * without reading the namespace or creating a runtime property. */
      if ((n->flags & F_DEFAULT) && n->a && n->a->kind == N_NAME && m->scope->queries &&
          f->import_cache->no_emit) {
        Symbol *query = frontend_find(m->scope->queries, n->a->text, 0);
        if (query && query->scope == m->scope->queries && query->declaration &&
            query->declaration->kind == N_BIND &&
            (query->declaration->flags & F_TYPE_ONLY) && query->declaration->text &&
            !strcmp(query->declaration->text, "*")) {
          if (!m->type_exports) {
            m->type_exports = frontend_scope(f, NULL, NULL);
          }
          frontend_declare(f, m->type_exports, "default", n, 0)->alias = query;
          size_t prefix = strlen(n->a->text);
          for (Symbol *s = m->scope->symbols; s; s = s->next) {
            if (s->is_type != 1 || s->declaration != query->declaration ||
                strncmp(s->name, n->a->text, prefix) || s->name[prefix] != '.') {
              continue;
            }
            char *qualified =
                source_alloc(&f->arena, sizeof "default" + strlen(s->name + prefix));
            sprintf(qualified, "default%s", s->name + prefix);
            frontend_declare(f, m->type_exports, qualified, n, 1)->alias = s;
          }
          n->kind = N_EMPTY;
          n->a = NULL;
          continue;
        }
      }
      for (Node *e = n->items; e; e = e->next) {
        /* Resolve an erased import before the runtime binder diagnoses a
         * missing local. bind_type_exports forwards the query alias. */
        if (!e->symbol && f->import_cache->no_emit && m->scope->queries &&
            !(n->flags & F_TYPE_ONLY) && !(e->flags & F_TYPE_ONLY) &&
            frontend_script_kind(m->path) == SCRIPT_TYPED) {
          Symbol *query = frontend_find(m->scope->queries, e->text, 0);
          if (query && query->scope == m->scope->queries && query->alias &&
              query->declaration && (query->declaration->flags & F_TYPE_ONLY)) {
            e->symbol = query;
          }
        }
        /* Predefined types lack symbol entries. A local value with the
         * same spelling can still be exported. */
        if (!e->symbol && typescript_predefined_type(e->text)) {
          Symbol *local = frontend_find(m->scope, e->text, 0);
          if (!local || local->scope != m->scope) {
            e->flags |= F_TYPE_ONLY;
            source_diagnostic(
                e->source, e->start,
                "TS2661: Cannot export '%s'. Only local declarations can be "
                "exported from a module.",
                e->text);
          }
        }
      }
    }
  }
  /* Class instance types and value declarations appear during binding. Resolve
   * export type clauses afterwards, including declaration-only visits. */
  if (runtime) {
    ExportSlot *slots =
        f->arena.diagnostic_root && frontend_script_kind(m->path) == SCRIPT_TYPED
            ? import_export_slots(f, m)
            : NULL;
    if (f->arena.check_js && f->import_cache->no_emit &&
        frontend_script_kind(m->path) == SCRIPT_JS) {
      collect_commonjs_reads(m);
    }
    import_js_project_roots(f, m);
    frontend_bind(f, m);
    if (f->import_cache->no_emit && frontend_script_kind(m->path) == SCRIPT_TYPED) {
      bind_ambient_assignments(f, m);
    }
    for (; slots; slots = slots->next) {
      if (slots->item->symbol) {
        slots->item->symbol->export_slot = slots->name->symbol;
      }
    }
    Symbol *pending = ((ModuleEntry *)m)->pending_default;
    if (pending) {
      pending->alias = module_export(m, "default", 0);
      if (!pending->alias) {
        source_error(pending->declaration->source, pending->declaration->start,
                     "TS1192: Module has no default export.");
      }
    }
    if (f->arena.check_js && f->import_cache->no_emit &&
        frontend_script_kind(m->path) == SCRIPT_JS) {
      check_commonjs_queries(f, m);
    }
    if (f->import_cache->no_emit && m->scope->queries &&
        (frontend_script_kind(m->path) == SCRIPT_TYPED ||
         (f->arena.check_js && frontend_script_kind(m->path) == SCRIPT_JS))) {
      check_erased_imports(m, m->tree->items);
      for (Symbol *s = m->scope->queries->symbols; s; s = s->next) {
        if (!s->is_type && (s->namespace_module || strchr(s->name, '.'))) {
          bind_namespace_queries(m, m->scope, m->tree->items);
          break;
        }
      }
    }
  } else {
    /* Bind default expressions like exported constants for type queries.
     * Keep the original export intact for a later runtime visit. */
    Node **tail = &m->tree->items;
    Node *value = NULL;
    for (; *tail; tail = &(*tail)->next) {
      if ((*tail)->kind == N_EXPORT && ((*tail)->flags & F_DEFAULT)) {
        value = *tail;
      }
    }
    if (value && frontend_script_kind(m->path) == SCRIPT_TYPED) {
      Node *vars = *tail = class_node(value, N_VARIABLES, NULL);
      vars->flags = F_EXPORT | F_CONST;
      vars->items = class_node(value, N_BIND, NULL);
      vars->items->a = class_node(value, N_NAME, "default");
      vars->items->b = value->a;
    }
    frontend_bind_queries(f, m);
    if (f->arena.check_js && f->import_cache->no_emit &&
        frontend_script_kind(m->path) == SCRIPT_JS) {
      publish_commonjs(f, m);
    }
    *tail = NULL;
  }
  bind_type_exports(f, m, builtins, runtime);
  if (runtime) {
    if (m->required_libraries[LIBRARY_CONSOLE]) {
      /* Only the outermost standalone module has already seen every
       * dependency that could replace a method before a call. */
      m->console_text_only = !m->console_requires_object && !m->next && !m->script &&
                             !m->receiver_imports && !f->website;
      for (SourceModule *dep = f->modules; dep && m->console_text_only;
           dep = dep->next) {
        if (dep != m && (dep->required_libraries[LIBRARY_CONSOLE] ||
                         ends(dep->path, "/javascript/console.c"))) {
          m->console_text_only = 0;
        }
      }
      /* Otherwise the calls' operand kinds decide: see link_operator_rules. */
      if (!m->console_text_only) {
        require_javascript_library(f, m, builtins, &m->javascript_console,
                                   "javascript/console");
      }
    }
    if (m->required_libraries[LIBRARY_MATH]) {
      require_javascript_library(f, m, builtins, &m->javascript_math,
                                 "javascript/math");
    }
    if (m->required_libraries[LIBRARY_JSON]) {
      require_javascript_library(f, m, builtins, &m->javascript_json,
                                 "javascript/json");
    }
    if (m->required_libraries[LIBRARY_OBJECT] & OBJECT_ACCESSORS) {
      m->required_libraries[LIBRARY_OBJECT] |=
          m->required_libraries[LIBRARY_OBJECT] >> OBJECT_NAMED;
    }
    if (m->escapes_object) {
      m->required_libraries[LIBRARY_OBJECT] = OBJECT_ALL;
    }
    m->required_libraries[LIBRARY_OBJECT] &= OBJECT_ALL;
    if (m->required_libraries[LIBRARY_OBJECT]) {
      require_javascript_library(f, m, builtins, &m->javascript_object,
                                 "javascript/object");
    }
    if (m->required_libraries[LIBRARY_REFLECT]) {
      require_javascript_library(f, m, builtins, &m->javascript_reflect,
                                 "javascript/reflect");
    }
    if (m->required_libraries[LIBRARY_PROXY]) {
      require_javascript_library(f, m, builtins, &m->javascript_proxy,
                                 "javascript/proxy");
    }
    if (m->required_libraries[LIBRARY_PROMISE]) {
      require_javascript_library(f, m, builtins, &m->javascript_promise,
                                 "javascript/promise");
    }
    if (m->awaits && m->language && m->language->await_library) {
      require_javascript_library(f, m, builtins, &m->await_library,
                                 m->language->await_library);
    }
    int prototypes = frontend_script_kind(m->source.path) ||
                     (m->language && m->language->prototype_methods);
    if (m->required_libraries[LIBRARY_PRIMITIVE]) {
      m->prototypes |= 1u << PROTOTYPE_WRAPPER;
      if (!(m->language && m->language->nonnull_primitives)) {
        m->prototypes |= 1u << PROTOTYPE_SYMBOL | 1u << PROTOTYPE_BIG;
      }
    }
    if (m->escapes_object_statics) {
      require_javascript_library(f, m, builtins, &m->javascript_object_statics,
                                 "javascript/object-statics");
    }
    /* Any conversion of a value the compiler cannot tell may need
     * Object.prototype's methods. Lowering keeps them where one may. */
    if (prototypes) {
      m->prototypes |= 1u << PROTOTYPE_OBJECT;
    }
    /* The Java frontend calls the bodies of interface methods with a receiver. */
    if (m->required_libraries[LIBRARY_FUNCTION] &&
        (prototypes || (m->language && m->language->nonnull_primitives &&
                        m->required_libraries[LIBRARY_FUNCTION] & FUNCTION_RECEIVER))) {
      m->prototypes |= 1u << PROTOTYPE_FUNCTION;
    }
    if (m->required_libraries[LIBRARY_ARRAY_ASYNC]) {
      require_javascript_library(f, m, builtins, &m->javascript_array_async,
                                 "javascript/array-async");
    }
    f->iterators |= m->iterators;
    if (m->required_libraries[LIBRARY_ITERATOR] ||
        (m->iterators && f->iterators == (ITERATORS_KEPT | ITERATOR_METHODS))) {
      require_javascript_library(f, m, builtins, &m->javascript_iterator,
                                 "javascript/iterator");
    }
    if (m->required_libraries[LIBRARY_COLLECTIONS]) {
      require_javascript_library(f, m, builtins, &m->javascript_collections,
                                 "javascript/collections");
    }
    if (m->required_libraries[LIBRARY_ARGUMENTS]) {
      require_javascript_library(f, m, builtins, &m->javascript_arguments,
                                 "javascript/arguments");
    }
    if (m->required_libraries[LIBRARY_TABLES]) {
      require_javascript_library(f, m, builtins, &m->javascript_tables,
                                 "javascript/collection-source");
    }
    for (int kind = 0; kind < SOURCE_METHOD_KINDS; kind++) {
      if (m->required_libraries[LIBRARY_METHODS] >> kind & 1) {
        require_javascript_library(f, m, builtins, &m->javascript_methods[kind],
                                   source_method_libraries[kind]);
      }
    }
    if (m->required_libraries[LIBRARY_DISPOSABLE]) {
      require_javascript_library(f, m, builtins, &m->javascript_disposable,
                                 "javascript/disposable");
    }
    if (m->required_libraries[LIBRARY_ASYNC_DISPOSABLE]) {
      require_javascript_library(f, m, builtins, &m->javascript_async_disposable,
                                 "javascript/async-disposable");
    }
    if (m->required_libraries[LIBRARY_REGEXP]) {
      require_javascript_library(f, m, builtins, &m->javascript_regexp,
                                 "javascript/regexp");
    }
    if (m->required_libraries[LIBRARY_DATE]) {
      require_javascript_library(f, m, builtins, &m->javascript_date,
                                 "javascript/date");
    }
    if (m->required_libraries[LIBRARY_DATE] &&
        m->required_libraries[LIBRARY_DATE_LOCALE]) {
      require_javascript_library(f, m, builtins, &m->javascript_date_locale,
                                 "javascript/date-locale");
    }
    if (m->required_libraries[LIBRARY_LOCALE]) {
      require_javascript_library(f, m, builtins, &m->javascript_locale,
                                 "javascript/locale");
    }
    if (m->required_libraries[LIBRARY_INTL]) {
      require_javascript_library(f, m, builtins, &m->javascript_intl,
                                 "javascript/intl");
    }
    if (m->required_libraries[LIBRARY_CLONE]) {
      require_javascript_library(f, m, builtins, &m->javascript_clone,
                                 "javascript/clone");
      f->clone_library = m->javascript_clone;
    }
    if (m->required_libraries[LIBRARY_PREDICATES]) {
      require_javascript_library(f, m, builtins, &m->javascript_predicates,
                                 "javascript/number-predicates");
    }
    if (m->required_libraries[LIBRARY_ESCAPE]) {
      require_javascript_library(f, m, builtins, &m->javascript_escape,
                                 "javascript/escape");
    }
    if (m->required_libraries[LIBRARY_ENCODING]) {
      require_javascript_library(f, m, builtins, &m->javascript_encoding,
                                 "javascript/encoding");
    }
    if (m->required_libraries[LIBRARY_TEMPORAL]) {
      require_javascript_library(f, m, builtins, &m->javascript_temporal,
                                 "javascript/temporal");
    }
    if (m->index < 0) {
      append_module(f, m);
    }
    for (ReceiverImport *entry = m->receiver_imports; entry; entry = entry->next) {
      Node *param = entry->function->items;
      if (!param || !(param->flags & F_IMPORT_RECEIVER)) {
        continue;
      }
      Node *request = source_node(&m->source, N_IMPORT, entry->specifier->start);
      request->flags = F_ASYNC;
      request->text = entry->specifier->text;
      const char *file = resolve_path(f, m, request, request->text, 1);
      if (file) {
        request->a = source_node(&m->source, N_STRING, request->start);
        request->a->text = file;
        request->next = m->tree->items;
        m->tree->items = request;
        load_module(f, file, builtins, 1, NULL)->linked_target = 1;
      }
    }
  }
  m->state = 2;
  return m;
}

/* C imports share package and resource resolution with static TS imports. */
static const char *c_import_path(Frontend *f, SourceModule *from, const char *name) {
  Node *node = source_node(&from->source, N_IMPORT, 0);
  return resolve_path(f, from, node, name, !ends(name, ".css"));
}

static SourceModule *load_c_import(Frontend *f, SourceModule *from, const char *path) {
  SourceModule *target = load_module(f, path, f->builtins, 1, NULL);
  ModuleImport *edge = source_alloc(&f->arena, sizeof *edge);
  *edge = (ModuleImport){.target = target, .next = from->c99_imports};
  from->c99_imports = edge;
  return target;
}

SourceModule *frontend_import(Frontend *f, SourceModule *from, const char *name) {
  return load_c_import(f, from, c_import_path(f, from, name));
}

static int binding_call(CExpr *e, const char *name) {
  return e && e->kind == CX_CALL && e->a->kind == CX_NAME && !strcmp(e->a->text, name);
}

static CExpr *binding_payload(CExpr *e) {
  return binding_call(e, "__zxv_box") && e->args ? e->args->next : e;
}

/* Prove the namespace is an ordinary object that only forwards imports.
 * An arbitrary initializer, reassignment or computed key invalidates that
 * guarantee. Keep the actual C module and its initialization in the graph. */
int frontend_forwarded_member(SourceModule *module, const char *object,
                              const char *member) {
  C99 *c = module->c99;
  if (!c || !c->initializer || !c->exports || c->exports->next ||
      strcmp(c->exports->name, object)) {
    return 0;
  }
  CStmt *stmt = c->initializer->body->list;
  if (!stmt || stmt->kind != CS_DECL || !stmt->list || stmt->list->next) {
    return 0;
  }
  CVar *var = (CVar *)stmt->list->expr;
  if (!var || var->storage || !binding_call(var->init, "__zxv_object")) {
    return 0;
  }
  int found = 0;
  for (stmt = stmt->next; stmt; stmt = stmt->next) {
    CExpr *call = stmt->expr;
    if (stmt->kind != CS_EXPR) {
      return 0;
    }
    if (call == c->exports->call) {
      CExpr *value = call->args->next;
      return !stmt->next && value->kind == CX_NAME && (CVar *)value->cast == var &&
             found;
    }
    if (!binding_call(call, "__zxv_set") || !call->args ||
        call->args->kind != CX_NAME || (CVar *)call->args->cast != var ||
        !call->args->next) {
      return 0;
    }
    CExpr *key = binding_payload(call->args->next),
          *value = binding_payload(call->args->next->next);
    if (!key || key->kind != CX_STRING || !binding_call(value, "__zxv_import") ||
        !strcmp(key->text, "__proto__") || key->length != strlen(key->text)) {
      return 0;
    }
    if (!strcmp(key->text, member)) {
      found = 1;
    }
  }
  return 0;
}

SourceModule *frontend_load_path(Frontend *f, const char *path, int runtime) {
  return load_module(f, path, f->builtins, runtime, NULL);
}

SourceModule *frontend_load_text(Frontend *f, const char *path, const char *text) {
  return load_module(f, path, f->builtins, 1, text);
}

SourceModule *frontend_script(Frontend *f, const char *path, const char *source,
                              int classic) {
  SourceModule *m = load_module(f, path, f->builtins, 1, source);
  if (!m->script || (m->script_entry && m->classic != classic)) {
    zx_error("incompatible script type: %s", path);
  }
  if (classic) {
    for (Node *n = m->tree->items; n; n = n->next) {
      if (n->kind == N_IMPORT || n->kind == N_EXPORT || (n->flags & F_EXPORT)) {
        source_error(n->source, n->start,
                     "imports and exports require a module script");
      }
    }
  }
  if (!m->script_entry) {
    m->script_entry = SCRIPT_IMPORT;
  }
  m->classic = classic;
  return m;
}

#ifndef ZIRAN_WITHOUT_TYPESCRIPT
/* A project can select ambient libraries and strict JavaScript checks. Use the
 * source lexer for JSONC comments, escaped keys and trailing commas. Ignore
 * similarly named keys outside compilerOptions and keep non-TS hosts intact. */
static void typescript_options(Frontend *f, const char *entry) {
  unsigned kind = frontend_script_kind(entry);
  if (!kind) {
    return;
  }
  /* An explicit @ts-check also works outside a configured project. */
  f->arena.no_implicit_this = f->arena.no_implicit_any = 1;
  f->arena.strict_null_checks = 1;
  char *dir = source_text(&f->arena, f->entry_dir, strlen(f->entry_dir));
  char *path = package_path(&f->arena, dir, "tsconfig.json");
  while (!package_exists(path)) {
    if (package_exists(package_path(&f->arena, dir, ".git")) || !host_parent(dir)) {
      return;
    }
    path = package_path(&f->arena, dir, "tsconfig.json");
  }
  Source config = {.path = path, .arena = &f->arena};
  config.text = frontend_read_source(f, path, &config.length);
  Lexer l = {.source = &config};
  /* Resolve explicit roots relative to the configuration. Only inherit an
   * enclosing project's options when it names this entry. */
  ProjectFile *types = NULL, *scripts = NULL;
  const char *root = NULL;
  int nesting = 0;
  for (lex_next(&l); l.token.kind != TOK_END; lex_next(&l)) {
    if (l.token.kind == TOK_STRING && nesting == 1 && !strcmp(l.token.text, "files")) {
      lex_next(&l);
      if (token_take(&l, ":") && token_take(&l, "[")) {
        ProjectFile **typed = &types, **js = &scripts;
        while (l.token.kind == TOK_STRING) {
          const char *name = l.token.text;
          unsigned root_kind = frontend_script_kind(name);
          if (root_kind == SCRIPT_TYPED || root_kind == SCRIPT_JS) {
            ProjectFile *file = source_alloc(&f->arena, sizeof *file);
            file->source.path =
                host_absolute(name) ? name : package_path(&f->arena, dir, name);
            file->source.arena = &f->arena;
            if (!strcmp(file->source.path, entry)) {
              root = file->source.path;
            }
            if (root_kind == SCRIPT_JS) {
              *js = file;
              js = &file->next;
            } else {
              *typed = file;
              typed = &file->next;
            }
          }
          lex_next(&l);
          if (!token_take(&l, ",")) {
            break;
          }
        }
      }
      break;
    }
    nesting += token_is(&l, "{") || token_is(&l, "[");
    nesting -= token_is(&l, "}") || token_is(&l, "]");
  }
  if (!root && strcmp(dir, f->entry_dir)) {
    return;
  }
  f->import_cache->roots = types;
  f->import_cache->js_roots = scripts;
  l = (Lexer){.source = &config};
  int depth = 0, options = 0;
  int strict = 1, receiver = -1, parameter = -1, null_checks = -1;
  for (lex_next(&l); l.token.kind != TOK_END; lex_next(&l)) {
    if (l.token.kind == TOK_STRING && depth == 1 &&
        !strcmp(l.token.text, "compilerOptions")) {
      lex_next(&l);
      options = token_take(&l, ":") && token_is(&l, "{");
    } else if (options && depth == 2 && l.token.kind == TOK_STRING &&
               (!strcmp(l.token.text, "noEmit") ||
                !strcmp(l.token.text, "allowImportingTsExtensions") ||
                !strcmp(l.token.text, "rewriteRelativeImportExtensions") ||
                !strcmp(l.token.text, "checkJs") || !strcmp(l.token.text, "strict") ||
                !strcmp(l.token.text, "strictNullChecks") ||
                !strcmp(l.token.text, "noImplicitThis") ||
                !strcmp(l.token.text, "noImplicitAny"))) {
      const char *key = l.token.text;
      lex_next(&l);
      if (token_take(&l, ":") && l.token.kind == TOK_NAME &&
          (token_is(&l, "true") || token_is(&l, "false"))) {
        int value = token_is(&l, "true");
        if (!strcmp(key, "noEmit")) {
          f->import_cache->no_emit = value;
        } else if (!strcmp(key, "allowImportingTsExtensions") ||
                   !strcmp(key, "rewriteRelativeImportExtensions")) {
          f->import_cache->allow_ts_extensions |= value; /* Either one allows them. */
        } else if (!strcmp(key, "checkJs")) {
          f->arena.check_js = value;
        } else if (!strcmp(key, "strict")) {
          strict = value;
        } else if (!strcmp(key, "strictNullChecks")) {
          null_checks = value;
        } else if (!strcmp(key, "noImplicitThis")) {
          receiver = value;
        } else {
          parameter = value;
        }
      }
    } else if (options && depth == 2 && l.token.kind == TOK_STRING &&
               !strcmp(l.token.text, "jsx")) {
      lex_next(&l);
      if (token_take(&l, ":") && l.token.kind == TOK_STRING) {
        /* Native projects retain their host adapters when their editor
         * configuration asks TypeScript to leave JSX intact. */
        const char *root = package_import_root(f);
        f->arena.jsx_preserve =
            !strcmp(l.token.text, "preserve") &&
            !(root && package_exists(package_path(&f->arena, root, PACKAGE_MANIFEST)));
      }
    } else if (options && depth == 2 && l.token.kind == TOK_STRING &&
               !strcmp(l.token.text, "lib")) {
      lex_next(&l);
      if (token_take(&l, ":") && token_take(&l, "[")) {
        int dom = 0;
        while (l.token.kind == TOK_STRING) {
          const char *s = l.token.text;
          if ((s[0] == 'd' || s[0] == 'D') && (s[1] == 'o' || s[1] == 'O') &&
              (s[2] == 'm' || s[2] == 'M') && !s[3]) {
            dom = 1;
          }
          lex_next(&l);
          if (!token_take(&l, ",")) {
            break;
          }
        }
        if (token_is(&l, "]")) {
          f->exclude_dom = !dom;
          continue;
        }
      }
    }
    if (token_is(&l, "{") || token_is(&l, "[")) {
      depth++;
    } else if (token_is(&l, "}") || token_is(&l, "]")) {
      if (--depth == 1) {
        options = 0;
      }
    }
  }
  if (f->import_cache->no_emit) {
    f->arena.diagnostic_root = root;
  }
  if (!f->arena.check_js && kind != SCRIPT_TYPED) {
    f->exclude_dom = 0;
  }
  f->arena.no_implicit_this = receiver < 0 ? strict : receiver;
  f->arena.no_implicit_any = parameter < 0 ? strict : parameter;
  f->arena.strict_null_checks = null_checks < 0 ? strict : null_checks;
}
#endif

#ifndef ZIRAN_WITHOUT_TREE
#include "tree_pipeline.h"
#else
/* Both direct emitters can synthesize a literal print program. Its sole
 * import is resolved by the common module loader before direct lowering. */
static void declare_core(Frontend *f, Scope *scope) {
  static Source source = {"ziran", "", 0, NULL};
  Node *name = source_node(&(Source){"ziran", "", 0, &f->arena}, N_NAME, 0);
  name->source = &source;
  frontend_declare(f, scope, "print", name, 0)->builtin = ZX_BUILTIN_PRINT;
}
#endif

/* The maker of the parents that ECMAScript's plain values share. Without code of that
 * language only buffers and numeric arrays have one, for their members, and the kinds
 * that a library asks for itself. */
static void link_value_parents(Frontend *f) {
  static const char library[] = "/modules/javascript/";
  const char *root =
      f->compiler_root && *f->compiler_root ? f->compiler_root : getenv("ZIRAN_ROOT");
  int needed = 0;
  int parent_free = f->modules != NULL;
  for (SourceModule *m = f->modules; m; m = m->next) {
    const char *at = strstr(m->path, library);
    parent_free &=
        m->tree ? m->tree->literal_print : m->c99 && !((C99 *)m->c99)->uses_value_api;
    needed |= m->tree != NULL || m->libraries != NULL;
    if (at && !strcmp(at + sizeof library - 1, "promise.c")) {
      f->promise_library = m;
    }
  }
  if (!root || !*root || f->package_entry) {
    return;
  }
  /* Ordinary C memory and scalar operations and printing a literal cannot
   * ask for a value parent. Other neutral trees can still read properties. */
  if (parent_free) {
    return;
  }
  f->only_asked_parents = !needed;
  f->parents_path = source_alloc(&f->arena, strlen(root) + 64);
  sprintf(f->parents_path, "%s%sparents.c", root, library);
}

/* A direct module calls a separate initializer before executing its body. */
uint32_t frontend_regexp_installer(Frontend *f, SourceModule *m) {
  if (!m->javascript_regexp) {
    return UINT32_MAX;
  }
  f->regexp = m->javascript_regexp;
  if (!installs_regexp(f, m)) {
    return UINT32_MAX;
  }
  ZxProgram *p = &f->runtime->program;
  uint32_t index = p->function_count++;
  p->functions = grow(p->functions, p->function_count, sizeof *p->functions);
  ZxFunction *fn = &p->functions[index];
  *fn = (ZxFunction){.name = frontend_name(f, "installRegExp"), .module = m->index};
  CodeBuffer code = {0};
  emit_regexp_installers(f, m, &code, index, &fn->registers);
  uint32_t value = fn->registers++;
  append_instruction(&code, fn, ZX_OP_UNDEFINED, NULL, 0, 1, value);
  append_instruction(&code, fn, ZX_OP_RETURN, &value, 1, 0, 0);
  return index;
}

static void prepare_c_module(Frontend *f, SourceModule *m, int early) {
  CompilerProfile phase;
  compiler_profile_enter(&phase, "c99.prepare", m->path);
  prepare_library(f, m, early);
  compiler_profile_leave(&phase);
}

/* Reserve IDs in discovery order. Publish exports in dependency order. A
 * deferred parent import runs the same passes over only its new modules. */
static void lower_modules(Frontend *f, SourceModule *early, int first) {
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (m->index >= first) {
      ModuleEntry *entry = (ModuleEntry *)m;
      if (entry->prepare) {
        entry->prepare(f, m, m == early);
      }
    }
  }
  for (ModuleEntry *e = f->import_cache->first_source; e; e = e->next_source) {
    if (e->module.index >= first && e->lower) {
      e->lower(f, &e->module);
    }
  }
}

static void lower_c_module(Frontend *f, SourceModule *m) {
  CompilerProfile phase;
  compiler_profile_enter(&phase, "c99.lower", m->path);
  LibraryRecord *record = ((ModuleEntry *)m)->library;
  if (record) {
    library_body(record, m);
  } else {
#ifndef ZIRAN_COMPILER_ZX
    struct LibraryStrings log;
    const char *path = record_path(f, m, "ZIRAN_PRELINK_WRITE");
    if (path) {
      start_recording(f, &log);
    }
#endif
    c99_lower(m->c99);
#ifndef ZIRAN_COMPILER_ZX
    if (path) {
      save_recording(f, m, path);
    }
#endif
  }
  ZxModule *zm = &f->runtime->program.modules[m->index];
  for (uint32_t j = 0; j < zm->export_count; j++) {
    char *name =
        zx_to_utf8(f->runtime, f->runtime->program.strings[zm->exports[j].name]);
    Symbol *s = frontend_find(m->scope, name, 0);
    if (s && s->module == m) {
      s->slot = zm->exports[j].slot;
    }
    free(name);
  }
  compiler_profile_leave(&phase);
}

/* The library and the files it brings are written in C, so they need no check. */
static void load_value_parents(Frontend *f) {
  int known = (int)f->runtime->program.module_count;
  f->value_parents = load_module(f, f->parents_path, f->builtins, 1, NULL);
  f->parents_path = NULL;
  lower_modules(f, NULL, known);
}

/* The project folder as the driver finds it for a native build (driver_project):
 * the nearest one with a ziran.toml or .git. Only the first has an [app] table. */
static const char *app_root(Frontend *f) {
  char *path = source_text(&f->arena, f->entry_dir, strlen(f->entry_dir));
  for (;;) {
    if (package_exists(package_path(&f->arena, path, PACKAGE_MANIFEST))) {
      return path;
    }
    if (package_exists(package_path(&f->arena, path, ".git")) || !host_parent(path)) {
      return NULL;
    }
  }
}

/* An application image keeps a setting of its ziran.toml [app] table as a resource. */
static void attach_setting(Frontend *f, const char *name, const char *mime,
                           const char *const *values, const char *expected) {
  const char *root = app_root(f);
  int line = 0;
  const char *setting =
      root ? package_app_detail(f->runtime, &f->arena, root, name, &line) : NULL;
  if (!setting) {
    return;
  }
  while (*values && strcmp(setting, *values)) {
    values++;
  }
  if (!*values) {
    zx_error("%s:%d: %s must be %s, got \"%s\"",
             package_path(&f->arena, root, PACKAGE_MANIFEST), line, name, expected,
             setting);
  }
  ZxProgram *program = &f->runtime->program;
  program->resources =
      grow(program->resources, program->resource_count + 1, sizeof *program->resources);
  ZxResource *resource = &program->resources[program->resource_count++];
  *resource = (ZxResource){.mime = strdup(mime),
                           .bytes = (unsigned char *)strdup(setting),
                           .length = strlen(setting),
                           .value = zx_void()};
}

static void attach_settings(Frontend *f) {
  /* ziran-run starts on the renderer that a native build links (zx/ui/host.c). */
  static const char *const renderers[] = {"cpu", "gpu", NULL};
  attach_setting(f, "renderer", "application/vnd.ziran.renderer", renderers,
                 "\"gpu\" or \"cpu\"");
  /* The module that may load native code of others checks this (modules/sqlite). */
  static const char *const extensions[] = {"sqlite", NULL};
  attach_setting(f, "native_extensions", "application/vnd.ziran.native-extensions",
                 extensions, "\"sqlite\"");
}

/* A package compiled from source is not the entry, yet its exports are still the public
   API a consumer binds against: record them the same way, or the built image loses the
   package's types on the way in. Binary imports already carry merged descriptors and
   are skipped. Only what the entry names reaches the image: the FIRST time every module
   gives the signatures that it declares, and the exports called like a MISSING type.
   Later the exports with such a name are enough, or without MISSING all that are left.
   Returns how many records this wrote. */
static int module_types(Frontend *f, TypeRecorder *records,
                        const unsigned char *missing, int first) {
  ZxProgram *p = &f->runtime->program;
  int wrote = 0;
  for (SourceModule *sm = f->modules; sm; sm = sm->next) {
    if (sm == f->entry || sm->index < 0 ||
        (!sm->tree && !language_direct(sm) && !sm->c99)) {
      continue;
    }
    ZxModule *zm = &p->modules[sm->index];
    int wanted = first || !missing;
    for (uint32_t i = 0; i < zm->export_count && !wanted; i++) {
      wanted = zm->exports[i].descriptor == UINT32_MAX && missing[zm->exports[i].name];
    }
    if (!wanted) {
      continue;
    }
    type_records_module(records);
    if (((ModuleEntry *)sm)->declarations) {
      type_records_tree(records, f, sm, ((ModuleEntry *)sm)->declarations);
    }
    if (sm->c99 && ((C99 *)sm->c99)->declared_public) {
      type_records_c99(records, f, sm, sm->c99);
    }
    for (uint32_t i = 0; i < zm->export_count; i++) {
      ZxExport *e = &zm->exports[i];
      char *name = zx_to_utf8(f->runtime, p->strings[e->name]);
      Symbol *s = frontend_find(sm->scope, name, 0);
      if (s && (first || e->descriptor == UINT32_MAX)) {
        Type *t = frontend_symbol_type(f, s);
        e->descriptor = type_records_signature(records, name);
        if (e->descriptor == UINT32_MAX && (missing ? missing[e->name] : !first)) {
          e->descriptor = type_records_export(records, f, sm, t, s->declaration);
        }
        wrote += e->descriptor != UINT32_MAX;
      }
      free(name);
    }
  }
  return wrote;
}

static void attach_application_settings(Frontend *f) {
  /* Attach after reachability compaction, before the website trailer. An
     image without a descriptor reads as edition "unknown" with no
     capabilities (zx/distribution.h), so only a real edition writes one. */
  if (!zx_image_is_library(f->runtime) && strcmp(distribution_edition(), "unknown")) {
    ZxProgram *program = &f->runtime->program;
    char descriptor[128];
    int length = snprintf(descriptor, sizeof descriptor,
                          "{\"version\":1,\"edition\":\"%s\",\"waltPay\":%s}",
                          distribution_edition(),
                          distribution_capability("waltPay") ? "true" : "false");
    program->resources = grow(program->resources, program->resource_count + 1,
                              sizeof *program->resources);
    ZxResource *resource = &program->resources[program->resource_count++];
    *resource = (ZxResource){.mime = strdup("application/vnd.ziran.distribution+json"),
                             .bytes = (unsigned char *)strdup(descriptor),
                             .length = (size_t)length,
                             .value = zx_void()};
  }
  if (!zx_image_is_library(f->runtime)) {
    attach_settings(f);
  }
}

/* Compiles INPUT into RUNTIME, or returns 0 when a package can give Python dictionaries
 * and PYTHON_MAPS says that none does. */
static int compile_source(ZxRuntime *runtime, const char *input,
                          const char *compiler_root, FILE *bindings,
                          SourceOverlay *overlays, int flags, ScriptCache *script,
                          int python_maps, const char **files, size_t count,
                          const char *const *defines) {
  CompilerProfile phase;
  compiler_profile_enter(&phase, "setup", input);
  char *resolved = host_realpath(input);
  if (!resolved) {
    zx_error("source does not exist: %s", input);
  }
  struct FrontendStringPool pool = {0};
  Frontend f = {.runtime = runtime,
                .compiler_root = compiler_root,
                .overlays = overlays,
                .c_defines = defines,
                .python_maps = python_maps,
                .module_lines = (flags & LINK_MODULE_LINES) != 0,
                .string_pool = &pool};
#ifdef ZIRAN_GPU
  f.mark_source = gpu_build_marks;
#endif
  /* Files are known by their real paths, also those of an SDK behind a link. */
  if (!compiler_root || !*compiler_root) {
    compiler_root = getenv("ZIRAN_ROOT");
  }
  char *real_root =
      compiler_root && *compiler_root ? host_realpath(compiler_root) : NULL;
  if (real_root) {
    f.compiler_root = source_text(&f.arena, real_root, strlen(real_root));
    free(real_root);
  }
  SourceOverlay *headers = NULL;
  if (script || getenv("ZIRAN_C_PART_WRITE")) {
    f.include_inputs = &headers;
  }
  char *directory = source_text(&f.arena, resolved, strlen(resolved));
  host_parent(directory);
  f.entry_dir = directory;
  f.import_cache = source_alloc(&f.arena, sizeof *f.import_cache);
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
  typescript_options(&f, resolved);
  f.arena.check_project = (flags & LINK_CHECK) && f.arena.diagnostic_root;
#endif
  package_source_roots(&f);
  package_library_entry(&f, resolved);
  Scope *builtins = frontend_scope(&f, NULL, NULL);
  f.builtins = builtins;
  compiler_profile_leave(&phase);
  compiler_profile_enter(&phase, "discovery", input);
  if (count && !language_package_pair(input, resolved)) {
    zx_error("entry source language changed after resolving %s", input);
  }
  f.entry = load_sources(&f, resolved, builtins, 1, NULL, files, count, input, NULL);
  frontend_website(&f);
#ifndef ZIRAN_WITHOUT_TREE
  link_javascript(&f);
#endif
  /* No more grammar requests. Overlap parser shutdown with lowering. */
  languages_finish(&f.arena);
  free(resolved);
  compiler_profile_leave(&phase);
  compiler_profile_enter(&phase, "types", input);
  CompilerProfile analysis;
#ifndef ZIRAN_WITHOUT_TREE
  check_trees(&f, input);
#endif
  source_finish_diagnostics(&f.arena);
  /* A noEmit project checks each explicit root separately. Lowering a sibling
   * with its own diagnostics would turn its unresolved names into codegen
   * errors attributed to this root. Build and run still require the graph. */
  if (f.arena.check_project && f.arena.dependency_diagnostics) {
    compiler_profile_leave(&phase);
    languages_wait(&f.arena);
    free(pool.slots);
    c99_free_headers(&f);
    source_free(&f.arena);
    return 1;
  }
  f.late_modules = (int)runtime->program.module_count;
#ifndef ZIRAN_WITHOUT_TREE
  resolve_tree_libraries(&f, input);
#endif
  SourceModule *early = f.modules;
  if (early &&
      (early->next || early->tree || !early->c99 || !c99_reach_local(early->c99))) {
    early = NULL;
  }
  compiler_profile_enter(&analysis, "types.parents", input);
  link_value_parents(&f);
  compiler_profile_leave(&analysis);
  compiler_profile_leave(&phase);
  lower_modules(&f, early, 0);
#ifndef ZIRAN_WITHOUT_TREE
  for (SourceModule *m = f.modules; m; m = m->next) {
    if (m->evals.uses || m->scripts.uses) {
      frontend_lower_eval(&f, m);
    }
  }
#endif
  ZxProgram *p = &runtime->program;
  compiler_profile_enter(&phase, "descriptors", input);
  p->root = f.entry->index;
  p->entry = p->view = -1;
  TypeRecorder *records = type_records_start(runtime);
  /* Declared public types come first: the table's entries must precede
     the shapes that reference them, and a declared signature overrides
     what inference alone reached. A type both forms name is the C one; an
     export both declare keeps the text's signature. */
  if (((ModuleEntry *)f.entry)->declarations) {
    type_records_tree(records, &f, f.entry, ((ModuleEntry *)f.entry)->declarations);
  }
  if (f.entry->c99 && ((C99 *)f.entry->c99)->declared_public) {
    type_records_c99(records, &f, f.entry, f.entry->c99);
  }
  for (uint32_t i = 0; i < p->modules[p->root].export_count; i++) {
    ZxExport *e = &p->modules[p->root].exports[i];
    char *name = zx_to_utf8(runtime, p->strings[e->name]);
    Symbol *s = frontend_find(f.entry->scope, name, 0);
    Type *t = s ? frontend_symbol_type(&f, s) : NULL;
    uint32_t declared = type_records_signature(records, name);
    if (!strcmp(name, "main")) {
      if (!t || t->kind != ZX_FUNCTION || t->arity) {
        source_error(&f.entry->source, 0,
                     "main must be a function taking no arguments");
      }
      p->entry = e->slot;
    }
    if (f.entry->c99 && !strcmp(name, "zx_view")) {
      /* The UI entry crosses the view boundary as a dynamic value: the C
         declaration itself must return zx_value and take nothing, so a
         void or numeric entry stays rejected no matter how the host type
         mapping renders the result. */
      CFn *view = NULL;
      for (CFn *fn = ((C99 *)f.entry->c99)->functions; fn; fn = fn->next) {
        if (!strcmp(fn->name, "zx_view")) {
          view = fn;
          break;
        }
      }
      if (!view || !view->defined || view->is_static || !view->type ||
          !view->type->base || view->type->base->kind != C_VALUE ||
          view->type->param_count || view->type->variadic) {
        source_error(&f.entry->source, 0, "UI entry must be zx_value zx_view(void)");
      }
      p->view = e->slot;
    }
    if (f.entry->tree && !strcmp(name, "zx_view")) {
      if (!t || t->kind != ZX_FUNCTION || t->arity) {
        source_error(&f.entry->source, 0,
                     "zx_view must be a function taking no arguments");
      }
      p->view = e->slot;
    }
    if (f.entry->default_view && !strcmp(name, "default")) {
      p->view = e->slot;
    }
    if (!strcmp(name, "default") && t &&
        (t->kind == TYPE_ELEMENT ||
         (t->kind == ZX_FUNCTION && t->result && t->result->kind == TYPE_ELEMENT))) {
      // A renderer passes props to a component. Only a zero-argument export
      // can serve as the program's implicit view.
      if (t->kind == ZX_FUNCTION && t->arity) {
#ifndef ZIRAN_WITHOUT_TREE
        int component = frontend_jsx_runtime(&f) != NULL;
#else
        int component = 0;
#endif
        if (!component) {
          source_error(&f.entry->source, 0, "default UI entry must take no arguments");
        }
      } else {
        p->view = e->slot;
      }
    }
    /* Capture the public type beside the export while its symbol is at
       hand; the descriptor table rides on the program into the image.
       A declared signature wins over inference. */
    e->descriptor =
        declared != UINT32_MAX
            ? declared
            : type_records_export(records, &f, f.entry, t, s ? s->declaration : NULL);
    free(name);
  }
  /* The entry's own named types, before other modules add theirs. */
  uint32_t type_count = 0;
  uint32_t *types = NULL;
  if (f.entry->c99) {
    types = type_records_declared(records, &type_count);
  } else if (f.entry->tree && p->entry < 0 && p->view < 0) {
    types = type_records_types(records, &f, f.entry, &type_count);
  }
  unsigned char *missing = type_records_missing(p, types, type_count);
  int wrote = module_types(&f, records, missing, 1);
  while (missing && wrote) {
    free(missing);
    missing = type_records_missing(p, types, type_count);
    wrote = missing && module_types(&f, records, missing, 0);
  }
  if (missing && memchr(missing, 2, p->string_count)) {
    module_types(&f, records, NULL, 0);
  }
  free(missing);
  if (getenv("ZIRAN_DUMP_TYPES")) {
    type_records_dump(runtime, stderr);
  }
  if (p->entry < 0 && p->view < 0) {
    type_records_publish(records, types, type_count);
  }
  type_records_finish(records);
  if (p->entry >= 0 && p->view >= 0) {
    source_error(&f.entry->source, 0, "choose a main function or a view, not both");
  }
  if (f.entry->start_slot) {
    /* It ends with the main function, or gives the view. */
    *(p->view >= 0 ? &p->view : &p->entry) = (int)f.entry->start_slot - 1;
  }
  type_records_compact(p, types, type_count, bindings && f.entry->c99);
  compiler_profile_leave(&phase);
  compiler_profile_count("functions.before_link", p->function_count);
  compiler_profile_count("modules.before_link", p->module_count);
  compiler_profile_enter(&phase, "link", input);
  if (!frontend_link(&f, flags)) {
    load_value_parents(&f);
    frontend_link(&f, flags);
  }
  compiler_profile_leave(&phase);
  compiler_profile_count("functions.after_link", p->function_count);
  compiler_profile_count("modules.after_link", p->module_count);
  if (f.python_maps && !python_maps) {
    free(types);
    languages_wait(&f.arena);
    free(pool.slots);
    c99_free_headers(&f);
    source_free(&f.arena);
    return 0;
  }
  if (bindings) {
    /* The descriptors are final after the link; the TS view reads them
       like any other consumer language view, with the module's declared
       public types as extra roots. */
    type_views_ts_roots(f.runtime, bindings, f.entry->c99 ? types : NULL,
                        f.entry->c99 ? type_count : 0);
  }
  free(types);
  attach_application_settings(&f);
  frontend_pack_website(&f);
  languages_wait(&f.arena);
#ifndef ZIRAN_COMPILER_ZX
  /* The frontend retains even imports removed from the linked program. */
  if (script && (f.assets || f.website || f.bindings || f.package_sources ||
                 !script->language->script_inputs(&f, script))) {
    script->source.path = NULL;
  }
#endif
  free(pool.slots);
  c99_free_headers(&f);
  source_free(&f.arena);
  return 1;
}

void compiler_source(ZxRuntime *runtime, const char *input, const char *compiler_root,
                     FILE *bindings, SourceOverlay *overlays, int flags,
                     ScriptCache *script) {
  CompilerProfile phase;
  compiler_profile_enter(&phase, "source", input);
  compiler_profile_count("source.attempts", 1);
  /* Few packages give Python dictionaries, and the support code for them is large. */
  if (!compile_source(runtime, input, compiler_root, bindings, overlays, flags, script,
                      0, NULL, 0, NULL)) {
    compiler_dispose(runtime);
    *runtime = (ZxRuntime){0};
    compiler_profile_count("source.attempts", 1);
    compile_source(runtime, input, compiler_root, bindings, overlays, flags, script, 1,
                   NULL, 0, NULL);
  }
  compiler_profile_leave(&phase);
}

void compiler_source_files(ZxRuntime *runtime, const char *input, const char *root,
                           SourceOverlay *overlays, int flags, const char **files,
                           size_t count, const char *const *defines) {
  compile_source(runtime, input, root, NULL, overlays, flags, NULL, 0, files, count,
                 defines);
}

#if defined(ZIRAN_NATIVE) && !defined(ZIRAN_WITHOUT_C99)
#include "assembly_image.h"
#endif
