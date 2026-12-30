/* Java declarations and expressions use the common class and expression
 * lowering. The intermediate syntax lives only in the compiler arena. */
#include "parser.h"
#include "../../core/language.h"
#include "../typescript/parser.h"
#include "../../../platform/files.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "assignment.h"

typedef struct JavaModule JavaModule;

typedef struct Deferred {
  struct Deferred *next;
  Lexer start, end;
  struct Name *nested;
} Deferred;

typedef struct Name {
  struct Name *next;
  const char *name, *type;
  int is_static;
  const char *parameter, *signature, *overload, *thrown;
  struct Name *functional, *members, *parameters, *arguments;
  const char *base;
  int constructors, is_interface, is_final, is_record, is_method;
  int arity, by_arity, nullable_array, synth_painter;
  struct Name *arities;
  int lazy, steps;
  struct Name *components, *permitted, *nested, *outer, *captures;
  const char *simple;
  Deferred *deferred;
  struct Name *annotations;
  int is_annotation, retained, inherited;
  const char *container;
} Name;

typedef struct Reference {
  struct Reference *next;
  Token token;
  int runtime;
} Reference;

/* Epoch-only Instant consumers need no civil-time enums or zone tables. */
enum { JAVA_EPOCH_INSTANT = 128 };

typedef struct {
  Lexer l;
  Frontend *frontend;
  Source *normalized;
  Token last;
  char *buffer;
  size_t length, capacity, consumed;
  const char *owner, *entry, *view, *result, *package;
  Name *members, *locals, *declared_types, *type_parameters;
  Reference *references;
  Name *sdk_objects, *sdk_enums, *imports, *static_imports, *patterns, *qualified;
  int abstract, is_final, is_native, in_switch, in_constructor, char_sequences;
  int synchronized, monitors, auto_closeable, threads, worker;
  Name *descriptor, *literals, *annotations;
  Name *import_aliases;
  Name *android_actions, *android_emitted, *android_listeners, *android_types,
      *android_qualified;
  int math_calls;
  int big_numbers;
  int logging;
  int xml_transform;
  int naming;
  int character_data;
  int midi;
  int image_stream;
  int image_param;
  int serial_rows;
  int locales;
  int scan;
  int text_format;
  int xml_stax;
  int xml_stax_io;
  int xml_sax;
  int xml_dom, dom_css, dom_html;
  Name *html_elements;
  int archives;
  int xml_data;
  int xml_path;
  int swing_text;
  int styled;
  int awt;
  int factories, entry_order;
  int bits;
  int hex_format;
  unsigned gatt_modes, health_units, health_goals, graphics, rfc822, sparse,
      rs_matrices, half, rs_packer, style_spans, speech;
  int bluetooth_address, view_size, icu_versions, icu_unit_type, text_utils;
  Name *icu_units, *rs_vectors, *paper_sizes;
  int print_geometry, segments, spans, goal_bases, exercises, health_samples;
  int java_text;
  int objects;
  int network_values;
  int charsets;
  int priority;
  int management;
  int wrappers, box_values;
  int futures;
  int synchronizers;
  int multi_ui, synth;
  Name *source_nodes;
  int functions, awt_multicast, awt_adapters, text_hits, source_visitors;
  int io_errors, detail_errors, stack_frames, diagnostics;
  int pipelines, util_errors, sql_errors, rows, trees, inputs, arrays, buffers,
      sequences, maps, vectors, geometry, calendar, swing, atomics, printing, images,
      rasters, samples, data_buffers, amounts, events, builders, class_objects,
      redirect, throwables, typed_catches, services, finalization, in_main, weak_refs;
  JavaModule *module, *modules;
  const char *lambda_throws;
  Source *original;
  size_t *offsets;
  unsigned numeric;
  unsigned serial;
  unsigned depth;
} Java;

static void error(Java *j, const char *message) {
  source_error(j->l.source, j->l.token.start, "Java: %s near '%s'", message,
               j->l.token.text);
}

static const char *format(Java *j, const char *pattern, ...) {
  va_list args, copy;
  va_start(args, pattern);
  va_copy(copy, args);
  int length = vsnprintf(NULL, 0, pattern, args);
  va_end(args);
  if (length < 0) {
    error(j, "cannot format Java declaration");
  }
  char *result = source_alloc(j->l.source->arena, (size_t)length + 1);
  vsnprintf(result, (size_t)length + 1, pattern, copy);
  va_end(copy);
  return result;
}

static void append(Java *j, const char *text, size_t n) {
  if (j->normalized && n && *text != ' ' && *text != '\n') {
    Arena *arena = j->l.source->arena;
    size_t origin = text == j->last.text ? j->last.start : j->l.token.start;
    if (j->offsets) {
      origin = j->offsets[origin];
    }
    SourcePosition *prev = arena->positions;
    if (!prev || prev->generated != j->normalized || prev->origin != origin) {
      SourcePosition *position = source_alloc(arena, sizeof *position);
      *position = (SourcePosition){prev, j->normalized, j->original, j->length, origin};
      arena->positions = position;
    }
  }
  if (n >= SIZE_MAX - j->length) {
    zx_error("Java source too large");
  }
  if (j->length + n + 1 > j->capacity) {
    size_t needed = j->length + n + 1;
    j->capacity = needed > SIZE_MAX / 2 ? needed : needed * 2;
    char *p = source_alloc(j->l.source->arena, j->capacity);
    if (j->length) {
      memcpy(p, j->buffer, j->length);
    }
    j->buffer = p;
  }
  memcpy(j->buffer + j->length, text, n);
  j->length += n;
  j->buffer[j->length] = 0;
}

static void write_word(Java *j, const char *word) {
  append(j, word, strlen(word));
  append(j, " ", 1);
}

static void next(Java *j) {
  j->last = j->l.token;
  lex_next(&j->l);
  /* Preserve source lines through removed modifiers, comments and imports. */
  while (j->consumed < j->l.token.start) {
    if (j->l.source->text[j->consumed++] == '\n') {
      append(j, "\n", 1);
    }
  }
}

static int take(Java *j, const char *word) {
  if (!token_is(&j->l, word)) {
    return 0;
  }
  next(j);
  return 1;
}

static void expect(Java *j, const char *word) {
  if (!take(j, word)) {
    source_error(j->l.source, j->l.token.start, "Java: expected '%s'", word);
  }
}

static const char *identifier(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    error(j, "expected an identifier");
  }
  const char *name = j->l.token.text;
  next(j);
  return name;
}

static int after(Java *j, const char *token) {
  Lexer look = j->l;
  lex_next(&look);
  return token_is(&look, token);
}

static Name *lookup(Name *names, const char *key) {
  for (; names; names = names->next) {
    if (!strcmp(names->name, key)) {
      return names;
    }
  }
  return NULL;
}

static void declare(Java *j, Name **names, const char *name, const char *type,
                    int is_static) {
  Name *n = source_alloc(j->l.source->arena, sizeof *n);
  *n = (Name){.next = *names, .name = name, .type = type, .is_static = is_static};
  *names = n;
}

static void expression(Java *j, const char *target);
static void wrap(Java *j, size_t start, const char *prefix, const char *suffix);
#include "swing_synth.h"
#include "android_callbacks.h"
#include "android_sdk.h"
#include "android_styles.h"
#include "android_speech.h"
#include "android_segments.h"
#include "android_sparse.h"
#include "rs_vectors.h"
#include "rs_matrices.h"
#include "rs_field_packer.h"

const char *java_sdk_binary_name(const char *canonical) {
  const SdkType *type = sdk_type_info(canonical);
  return type ? type->binary : NULL;
}

#include "module_info.h"

/* A named package describes its directory below the source root. */
static char *source_import(Java *j, const char *name, size_t at) {
  Source *source = j->l.source;
  const char *slash = strrchr(source->path, '/');
  if (!slash || (j->package && !strchr(name, '.'))) {
    return NULL;
  }
  size_t root = (size_t)(slash - source->path) + 1;
  if (j->package) {
    size_t length = strlen(j->package);
    if (root < length + 2 || source->path[root - length - 2] != '/') {
      return NULL;
    }
    root -= length + 1;
    for (size_t i = 0; i < length; i++) {
      if (source->path[root + i] != (j->package[i] == '.' ? '/' : j->package[i])) {
        return NULL;
      }
    }
  }
  size_t n = strlen(name);
  char *file = source_alloc(source->arena, root + n + sizeof(".java"));
  memcpy(file, source->path, root);
  for (size_t i = 0; i < n; i++) {
    file[root + i] = name[i] == '.' ? '/' : name[i];
  }
  strcpy(file + root + n, ".java");
  HostFileInfo status;
  if (host_stat(file, 1, &status) || status.kind != HOST_FILE) {
    const char *external = module_source(j, name);
    if (!external) {
      return NULL;
    }
    file = source_text(source->arena, external, strlen(external));
  }
  Source candidate = {.path = file, .arena = source->arena};
  candidate.text = frontend_read_source(j->frontend, file, &candidate.length);
  Lexer header = {.source = &candidate};
  lex_next(&header);
  if (!strchr(name, '.')) {
    if (token_is(&header, "package")) {
      source_error(source, at, "Java: expected an unnamed package in %s", file);
    }
    return file;
  }
  if (!token_take(&header, "package")) {
    source_error(source, at, "Java: %s has no package declaration", file);
  }
  for (const char *part = name, *dot; (dot = strchr(part, '.')); part = dot + 1) {
    size_t length = (size_t)(dot - part);
    if (header.token.kind != TOK_NAME || strlen(header.token.text) != length ||
        strncmp(header.token.text, part, length)) {
      source_error(source, at, "Java: package in %s does not match %s", file, name);
    }
    lex_next(&header);
    if (!token_take(&header, strchr(dot + 1, '.') ? "." : ";")) {
      source_error(source, at, "Java: package in %s does not match %s", file, name);
    }
  }
  return file;
}

static void emit_import(Java *j, const char *simple, const char *target, int runtime) {
  size_t length = strlen(target);
  int types = !runtime || (length >= 5 && !strcmp(target + length - 5, ".d.ts"));
  write_word(j, types ? "import type {" : "import {");
  write_word(j, simple);
  write_word(j, "} from");
  append(j, "\"", 1);
  for (const char *s = target; *s; ++s) {
    if (*s == '\\' || *s == '"') {
      append(j, "\\", 1);
    }
    append(j, s, 1);
  }
  write_word(j, "\";");
}

/* Defer lookup until all top-level types in this compilation unit are known.
 * A signature needs the sibling declaration without embedding that version of
 * the class in a separately compiled client. A value use in either order
 * upgrades the import so constructors and static members remain executable. */
static void reference(Java *j, int runtime) {
  Token token = j->l.token;
  if (!j->normalized || lookup(j->declared_types, token.text) ||
      token_is(&j->l, "int") || token_is(&j->l, "float") || token_is(&j->l, "double") ||
      token_is(&j->l, "boolean") || token_is(&j->l, "void") ||
      token_is(&j->l, "this") || token_is(&j->l, "super")) {
    return;
  }
  for (Reference *r = j->references; r; r = r->next) {
    if (!strcmp(r->token.text, token.text)) {
      r->runtime |= runtime;
      return;
    }
  }
  Reference *r = source_alloc(j->l.source->arena, sizeof *r);
  *r = (Reference){j->references, token, runtime};
  j->references = r;
}

static int sdk_package(Lexer *l) {
  return token_is(l, "android") || token_is(l, "java") || token_is(l, "javax") ||
         token_is(l, "org");
}

/* A nested type can share its simple name with another callback. Use the
 * longest bound name and leave subsequent field selectors for the caller. */
static int qualified_callback(Java *j) {
  if (!j->android_qualified || !sdk_package(&j->l) ||
      lookup(j->locals, j->l.token.text) || lookup(j->members, j->l.token.text) ||
      lookup(j->declared_types, j->l.token.text)) {
    return 0;
  }
  Lexer look = j->l;
  const char *name = look.token.text;
  Name *match = NULL;
  size_t end = 0;
  lex_next(&look);
  while (token_take(&look, ".") && look.token.kind == TOK_NAME) {
    name = format(j, "%s.%s", name, look.token.text);
    if (strlen(name) > 512) {
      break;
    }
    Name *candidate = lookup(j->android_qualified, name);
    if (candidate) {
      match = candidate;
      end = look.token.start;
    }
    lex_next(&look);
  }
  if (!match) {
    return 0;
  }
  while (j->l.token.start < end) {
    next(j);
  }
  j->l.token.text = match->type;
  return 1;
}

/* A qualified source name may be followed by a field or method selector.
 * Only consume a package prefix if a matching Java source unit exists. */
static void qualify(Java *j) {
  if (qualified_callback(j)) {
    return;
  }
  if (j->l.token.kind == TOK_NAME) {
    Name *owner = lookup(j->declared_types, j->l.token.text);
    /* Resolve every declared level, e.g. ExerciseRoute.Location.Builder,
     * leaving a following method or field untouched. */
    Name *part = owner;
    while (part && part->nested && after(j, ".")) {
      Lexer look = j->l;
      lex_next(&look);
      lex_next(&look);
      Name *child = lookup(part->nested, look.token.text);
      if (!child) {
        break;
      }
      next(j);
      next(j);
      j->l.token.text = child->type;
      part = child;
    }
    if (part != owner) {
      return;
    }
    if (j->descriptor) {
      Name *part = lookup(j->descriptor->nested, j->l.token.text);
      if (part && !lookup(j->locals, part->name) && !lookup(j->members, part->name)) {
        j->l.token.text = part->type;
        return;
      }
    }
  }
  if (!j->normalized || j->l.token.kind != TOK_NAME || !after(j, ".") ||
      lookup(j->locals, j->l.token.text) || lookup(j->members, j->l.token.text) ||
      lookup(j->declared_types, j->l.token.text) || token_is(&j->l, "this") ||
      token_is(&j->l, "super") || token_is(&j->l, "System")) {
    return;
  }
  Lexer look = j->l;
  const char *qualified = look.token.text;
  lex_next(&look);
  while (token_take(&look, ".") && look.token.kind == TOK_NAME) {
    const char *simple = look.token.text;
    qualified = format(j, "%s.%s", qualified, simple);
    if (strlen(qualified) > 512) {
      error(j, "qualified name too long");
    }
    const char *file = source_import(j, qualified, j->l.token.start);
    if (file) {
      Name *known = lookup(j->declared_types, simple);
      if (known && (!known->type || strcmp(known->type, qualified))) {
        error(j, "ambiguous qualified source name");
      }
      if (!known) {
        declare(j, &j->qualified, simple, file, 0);
        declare(j, &j->declared_types, simple, qualified, 0);
      }
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      return;
    }
    lex_next(&look);
  }
}

static void package_imports(Java *j) {
  for (Name *name = j->qualified; name; name = name->next) {
    emit_import(j, name->name, name->type, 1);
  }
  for (Reference *r = j->references; r; r = r->next) {
    const char *simple = r->token.text, *name = simple;
    if (lookup(j->declared_types, simple)) {
      continue;
    }
    if (j->package) {
      size_t n = strlen(j->package) + strlen(simple) + 2;
      char *qualified = source_alloc(j->l.source->arena, n);
      snprintf(qualified, n, "%s.%s", j->package, simple);
      name = qualified;
    }
    const char *file = source_import(j, name, r->token.start);
    if (!file) {
      for (Name *scope = j->imports; scope; scope = scope->next) {
        const char *candidate =
            source_import(j, format(j, "%s.%s", scope->name, simple), r->token.start);
        if (candidate) {
          if (file && strcmp(file, candidate)) {
            source_error(j->l.source, r->token.start, "Java: ambiguous import %s",
                         simple);
          }
          file = candidate;
        }
      }
    }
    if (file) {
      j->l.token.start = r->token.start;
      emit_import(j, simple, file, r->runtime);
    }
  }
}

/* Both SDK modules and a source directory may explicitly bind an imported
 * Java name to an entry. A local table can name a separately built ZX
 * library. Ambiguity with another binding or a source unit is an error. */
static const char *binding_table(Java *j, const char *path, const char *name, size_t at,
                                 const char *target) {
  FILE *file = host_fopen(path, "rb");
  if (!file) {
    if (errno != ENOENT && errno != ENOTDIR) {
      zx_error("cannot open Java binding table %s", path);
    }
    return target;
  }
  char qualified[512], entry[256];
  while (fscanf(file, "%511s %255s", qualified, entry) == 2) {
    if (strcmp(name, qualified)) {
      continue;
    }
    if (target) {
      fclose(file);
      source_error(j->l.source, at, "Java: ambiguous import %s", name);
    }
    size_t n = (size_t)(strrchr(path, '/') + 1 - path);
    target = format(j, "%s%s", source_text(j->l.source->arena, path, n), entry);
  }
  int failed = ferror(file);
  if (fclose(file) || failed) {
    zx_error("cannot read Java binding table %s", path);
  }
  return target;
}

/* A callback may refer to itself or to another callback in its contract.
 * Declare each reachable type once. Only explicit imports expose a simple
 * name, so transitive dependencies never shadow an application type. */
static void android_listener(Java *j, size_t i, const char *simple) {
  const char *symbol = android_callbacks[i].symbol;
  if (*symbol) {
    if (lookup(j->android_emitted, symbol)) {
      return;
    }
    declare(j, &j->android_emitted, symbol, NULL, 0);
  }
  /* An imported interface may reference other listeners even if no
   * callback refers back to it. Emit its dependencies in either case. */
  for (unsigned n = android_callbacks[i].begin; n < android_callbacks[i].end; ++n) {
    android_listener(j, android_callback_edges[n], NULL);
  }
  /* Callback signatures can refer to executable library types that the
   * caller never imports directly. */
  if (strstr(android_callbacks[i].members, "$Matcher")) {
    j->scan = 1;
  }
  if (strstr(android_callbacks[i].members, "$GraphicsPoint")) {
    graphics_type(j, GRAPH_POINT);
  }
  if (strstr(android_callbacks[i].members, "$GraphicsRect") ||
      strstr(android_callbacks[i].members, "$GraphicsInsets")) {
    graphics_type(j, GRAPH_RECT);
  }
  if (strstr(android_callbacks[i].members, "$JavaCharSequence")) {
    j->char_sequences = 1;
  }
  /* The inherited marker also identifies application-defined finders. */
  if (!strcmp(android_callbacks[i].name, segment_finder)) {
    write_word(j, format(j, "abstract class %s { '[[java:%s]]'=true; %s }", simple,
                         segment_finder, android_callbacks[i].members));
    return;
  }
  write_word(j, format(j,
                       android_callbacks[i].kind ? "abstract class %s { %s }"
                                                 : "interface %s { %s }",
                       *symbol ? symbol : simple, android_callbacks[i].members));
}

/* Keep SDK types separate from built-ins used by generated helpers. */
static const char *android_type_alias(Java *j, const char *simple) {
  if (!strcmp(simple, "Map") || !strcmp(simple, "Set") || !strcmp(simple, "Array") ||
      !strcmp(simple, "Date")) {
    const char *alias = format(j, "$javaImported%s", simple);
    declare(j, &j->import_aliases, simple, alias, 0);
    return alias;
  }
  return simple;
}

static const char *overload_name(Java *j, Name *method) {
  size_t size = strlen(method->name) + 3 * strlen(method->signature) + 4;
  char *name = source_alloc(j->l.source->arena, size);
  char *dest = name + snprintf(name, size, "%s$$", method->name);
  for (const char *p = method->signature; *p; ++p) {
    if (*p == '[' && p[1] == ']') {
      memcpy(dest, "$array", 6);
      dest += 6;
      ++p;
    } else if (*p == ',') {
      *dest++ = '$';
      *dest++ = '$';
    } else {
      *dest++ = *p == '.' ? '$' : *p;
    }
  }
  *dest = 0;
  return name;
}

static void binding(Java *j, const char *name, const char *simple, size_t at,
                    Name **members) {
  const char *directory = format(j, "%s/modules", j->frontend->compiler_root);
  const char *target = source_import(j, name, at);
  const char *source = j->l.source->path, *slash = strrchr(source, '/');
  const char *local =
      slash ? format(j, "%s/java.bindings",
                     source_text(j->l.source->arena, source, slash - source))
            : NULL;
  if (local) {
    target = binding_table(j, local, name, at, target);
  }
  char **names = NULL;
  int count = host_list(directory, &names);
  if (count < 0) {
    zx_error("cannot list Java binding modules %s: %s", directory, strerror(errno));
  }
  for (int i = 0; i < count; i++) {
    if (names[i][0] != '.') {
      const char *table = format(j, "%s/%s/java.bindings", directory, names[i]);
      if (!local || strcmp(table, local)) {
        target = binding_table(j, table, name, at, target);
      }
    }
    free(names[i]);
  }
  free(names);
  if (!target) {
    if (sdk_class(j, name)) {
      if (!strcmp(name, "javax.swing.plaf.synth.SynthPainter") && !*members) {
        synth_painter_slots(j, members);
      }
      /* Only SDK imports and qualified uses get contracts. A source binding above
       * takes precedence, and repeated imports must not redeclare a type. */
      int shared = java_profile() != JAVA_JDK &&
                   (!strncmp(name, "javax.", 6) || !strncmp(name, "org.", 4) ||
                    !strncmp(name, "java.", 5));
      if ((shared || !strncmp(name, "android.", 8)) &&
          !lookup(j->declared_types, simple)) {
        for (size_t i = 0; i < sizeof android_callbacks / sizeof *android_callbacks;
             ++i) {
          if (!strcmp(name, android_callbacks[i].name)) {
            const char *alias = android_type_alias(j, simple);
            declare(j, &j->android_types, alias, name, 0);
            android_listener(j, i, alias);
            /* Only the requested spelling participates in Java lookup.
             * A reachable contract can also have been emitted transitively. */
            for (size_t n = 0; n < sizeof android_overloads / sizeof *android_overloads;
                 ++n) {
              if (android_overloads[n].owner != i) {
                continue;
              }
              declare(j, members, android_overloads[n].name,
                      android_overloads[n].result, 0);
              Name *m = *members;
              m->arity = android_overloads[n].arity;
              const char *parameter = android_overloads[n].parameter;
              m->by_arity = !*parameter;
              if (m->by_arity) {
                m->overload = format(j, "%s$$arity%d", m->name, m->arity);
              } else {
                m->signature = parameter;
                m->overload = overload_name(j, m);
              }
            }
            const char *symbol = android_callbacks[i].symbol;
            if (*symbol) {
              declare(j, &j->android_listeners, alias, symbol, 0);
              write_word(j, format(j, "type %s = %s;", alias, symbol));
            }
            /* Raw Java actions in Android callbacks accept user classes as
             * well as lambda objects. Record only direct SDK references. */
            if (!strcmp(name, "java.lang.Runnable") ||
                !strcmp(name, "java.util.concurrent.Callable") ||
                !strcmp(name, "java.util.function.Consumer") ||
                !strcmp(name, "java.util.function.IntFunction")) {
              declare(j, &j->android_actions, name, simple, 0);
            }
            return;
          }
        }
        /* A framework object passed to an app callback is opaque. Keep its
         * identity distinct from other imported SDK types even when null. */
        for (size_t i = 0;
             i < sizeof android_callback_refs / sizeof *android_callback_refs; ++i) {
          if (!strcmp(name, android_callback_refs[i].name)) {
            if (!strcmp(name, "java.util.regex.Matcher")) {
              j->scan = 1;
            }
            int graphics = graphics_kind(j, name);
            if (graphics) {
              graphics_type(j, graphics);
            }
            simple = android_type_alias(j, simple);
            declare(j, &j->android_types, simple, name, 0);
            write_word(j, format(j, "type %s = %s;", simple,
                                 android_callback_refs[i].storage));
            break;
          }
        }
      }
      return;
    }
    source_error(j->l.source, at, "Java: unsupported import %s", name);
  }
  /* Keep imported classes distinct from the Array and Map intrinsics in
   * generated helpers. Only type references use these aliases, so fields
   * and local variables retain their Java names. */
  if (!strcmp(simple, "Array") || !strcmp(simple, "Map")) {
    const char *alias = format(j, "$javaImported%s", simple);
    declare(j, &j->import_aliases, simple, alias, 0);
    simple = format(j, "%s as %s", simple, alias);
  }
  emit_import(j, simple, target, 1);
}

/* Bind SDK contracts before the declaration scan and the body pass. Do not
 * expose an unimported simple name or replace a source unit with an SDK type. */
static void qualified_imports(Java *j) {
  if (java_profile() == JAVA_JDK) {
    return;
  }
  for (int i = SPAN_MUTABLE; i <= SPAN_SELECTION; i++) {
    const char *simple = strrchr(span_owners[i], '.') + 1;
    if (uses_text_wildcard(j, simple)) {
      declare(j, &j->declared_types, simple, span_owners[i], 0);
    }
  }
  if (uses_text_wildcard(j, "TextUtils")) {
    declare(j, &j->declared_types, "TextUtils", text_utils_owner, 0);
    text_nested_types(j, &j->declared_types->nested);
  }
  if (uses_text_wildcard(j, "SegmentFinder")) {
    Name *members = NULL;
    binding(j, segment_finder, "SegmentFinder", j->l.token.start, &members);
    declare(j, &j->declared_types, "SegmentFinder", segment_finder, 0);
    j->declared_types->members = members;
    segment_nested_type(j, &j->declared_types->nested);
  }
  Lexer scan = j->l;
  while (scan.token.kind != TOK_END) {
    if (!sdk_package(&scan)) {
      lex_next(&scan);
      continue;
    }
    const char *name = scan.token.text;
    size_t at = scan.token.start;
    lex_next(&scan);
    while (token_take(&scan, ".") && scan.token.kind == TOK_NAME) {
      name = format(j, "%s.%s", name, scan.token.text);
      lex_next(&scan);
      if (strlen(name) > 512) {
        break;
      }
      if (lookup(j->android_qualified, name) || !sdk_public_type(name)) {
        continue;
      }
      int contract = prescribed_type(name) || splitter_type(name) || span_kind(name);
      for (size_t i = 0; i < sizeof android_callbacks / sizeof *android_callbacks;
           i++) {
        if (!strcmp(name, android_callbacks[i].name)) {
          contract = 1;
          break;
        }
      }
      for (size_t i = 0; !contract && i < sizeof android_callback_refs /
                                              sizeof *android_callback_refs;
           i++) {
        if (!strcmp(name, android_callback_refs[i].name)) {
          contract = 1;
          break;
        }
      }
      if (!contract || source_import(j, name, at)) {
        continue;
      }
      const char *alias = format(j, "$qualified%u", ++j->serial);
      Name *members = NULL;
      binding(j, name, alias, at, &members);
      declare(j, &j->declared_types, alias, name, 0);
      j->declared_types->members = members;
      declare(j, &j->android_qualified, name, alias, 0);
    }
  }
}

static void path(Java *j, int imported) {
  int is_static = imported && take(j, "static");
  size_t at = j->l.token.start;
  const char *simple = identifier(j);
  char *name = source_text(j->l.source->arena, simple, strlen(simple));
  while (take(j, ".")) {
    if (imported && !is_static && take(j, "*")) {
      declare(j, &j->imports, name, NULL, 0);
      goal_imports(j, &j->declared_types, name);
      exercise_imports(j, &j->declared_types, name);
      health_sample_imports(j, &j->declared_types, name);
      speech_imports(j, &j->declared_types, name);
      if (java_profile() != JAVA_JDK &&
          (!strcmp(name, print_attributes) || !strcmp(name, print_document) ||
           !strcmp(name, "android.print"))) {
        print_nested_types(j, &j->declared_types, name);
      } else if (java_profile() != JAVA_JDK && !strcmp(name, segment_finder)) {
        segment_nested_type(j, &j->declared_types);
      } else if (java_profile() != JAVA_JDK && !strcmp(name, text_utils_owner)) {
        text_nested_types(j, &j->declared_types);
      }
      expect(j, ";");
      return;
    }
    if (is_static && (token_is(&j->l, "*") || after(j, ";"))) {
      if (take(j, "*")) {
        const char *file = source_import(j, name, at);
        if (!file && sdk_class(j, name)) {
          android_imports(j, name, simple);
          const char *prefix = format(j, "%s#", name);
          size_t length = strlen(prefix);
          const char *table =
              sdk_constants(j->l.source->arena, j->frontend->compiler_root);
          for (size_t index = sdk_lower_bound(table, prefix);
               index < sdk_count(table) &&
               !strncmp(sdk_name(table, index), prefix, length);
               index++) {
            declare(j, &j->static_imports, sdk_name(table, index) + length, simple, 1);
          }
          break;
        }
        if (!file) {
          error(j, "static wildcard import requires a source class");
        }
        Source unit = {.path = file, .arena = j->l.source->arena};
        unit.text = frontend_read_source(j->frontend, file, &unit.length);
        Lexer l = {.source = &unit, .java_literals = 1};
        int depth = 0;
        lex_next(&l);
        while (l.token.kind != TOK_END) {
          if (token_is(&l, "{")) {
            depth++;
          }
          if (token_is(&l, "}")) {
            depth--;
          }
          if (depth == 1 && token_take(&l, "static")) {
            while (token_take(&l, "public") || token_take(&l, "final")) {
            }
            if (l.token.kind == TOK_NAME) {
              lex_next(&l);
              if (l.token.kind == TOK_NAME) {
                declare(j, &j->static_imports, l.token.text, simple, 1);
              }
            }
            continue;
          }
          lex_next(&l);
        }
      } else {
        declare(j, &j->static_imports, identifier(j), simple, 1);
      }
      break;
    }
    simple = identifier(j);
    size_t n = strlen(name) + strlen(simple) + 2;
    if (n > 512) {
      error(j, "qualified name too long");
    }
    char *joined = source_alloc(j->l.source->arena, n);
    snprintf(joined, n, "%s.%s", name, simple);
    name = joined;
  }
  if (imported) {
    if (!strchr(name, '.')) {
      source_error(j->l.source, at, "Java: expected a qualified import");
    }
    if (!is_static && (!strcmp(name, "java.util.ServiceLoader") ||
                       !strcmp(name, "java.lang.ref.WeakReference") ||
                       !strcmp(name, "java.lang.CharSequence") ||
                       !strcmp(name, "java.io.PrintStream") ||
                       !strcmp(name, "java.io.ByteArrayOutputStream"))) {
      expect(j, ";");
      return;
    }
    Name *prior = lookup(j->declared_types, simple);
    Name *members =
        prior && prior->type && !strcmp(prior->type, name) ? prior->members : NULL;
    binding(j, name, simple, at, &members);
    declare(j, &j->declared_types, simple, name, 0);
    j->declared_types->members = members;
    health_sample_imports(j, &j->declared_types->nested, name);
    if (!strcmp(name, tts_owner)) {
      speech_imports(j, &j->declared_types->nested, name);
    } else if (exercise_kind(name) ||
               !strcmp(name, "android.health.connect.datatypes.ExerciseRoute")) {
      exercise_imports(j, &j->declared_types->nested, name);
    } else if (goal_base(name) >= 0) {
      goal_imports(j, &j->declared_types->nested, name);
    } else if (java_profile() != JAVA_JDK &&
               (!strcmp(name, print_attributes) || !strcmp(name, print_document))) {
      print_nested_types(j, &j->declared_types->nested, name);
    } else if (java_profile() != JAVA_JDK && !strcmp(name, segment_finder)) {
      segment_nested_type(j, &j->declared_types->nested);
    } else if (java_profile() != JAVA_JDK && !strcmp(name, text_utils_owner)) {
      text_nested_types(j, &j->declared_types->nested);
    }
  } else {
    j->package = name;
  }
  expect(j, ";");
}

static int integral(const char *name);

/* A declared interface keeps its Java type during parsing. The generated
 * annotation describes the supported element storage of the implementation. */
static const char *collection_type(const char *owner) {
  static const struct {
    const char *name, *storage;
  } types[] = {{"java.util.Collection", "$Sequence"},
               {"java.util.List", "$Sequence"},
               {"java.util.ArrayList", "$Sequence"},
               {"java.util.AbstractList", "$Sequence"},
               {"java.util.AbstractSequentialList", "$Sequence"},
               {"java.util.AbstractCollection", "$Sequence"},
               {"java.util.SequencedCollection", "$Sequence"},
               {"java.util.Queue", "$Sequence"},
               {"java.util.Deque", "$Sequence"},
               {"java.util.AbstractQueue", "$Sequence"},
               {"java.util.concurrent.BlockingQueue", "$Sequence"},
               {"java.util.concurrent.BlockingDeque", "$Sequence"},
               {"java.util.concurrent.TransferQueue", "$Sequence"},
               {"java.util.Dictionary", "$StringMap"},
               {"java.util.AbstractMap", "$StringMap"},
               {"java.util.Map", "$StringMap"},
               {"java.util.Map.Entry", "$Pair"},
               {"java.util.SortedMap", "$StringMap"},
               {"java.util.NavigableMap", "$StringMap"},
               {"java.util.SequencedMap", "$StringMap"},
               {"java.util.concurrent.ConcurrentHashMap", "$StringMap"},
               {"java.util.concurrent.ConcurrentMap", "$StringMap"},
               {"java.util.concurrent.ConcurrentNavigableMap", "$StringMap"},
               {"java.util.HashSet", "$StringSet"},
               {"java.util.LinkedHashSet", "$StringSet"},
               {"java.util.TreeSet", "$StringSet"},
               {"java.util.concurrent.ConcurrentSkipListSet", "$StringSet"},
               {"java.util.concurrent.CopyOnWriteArraySet", "$StringSet"},
               {"java.util.concurrent.ConcurrentHashMap.KeySetView", "$StringSet"},
               {"java.util.Set", "$StringSet"},
               {"java.util.AbstractSet", "$StringSet"},
               {"java.util.SortedSet", "$StringSet"},
               {"java.util.NavigableSet", "$StringSet"},
               {"java.util.SequencedSet", "$StringSet"},
               {NULL, NULL}};

  if (strncmp(owner, "java.util.", 10)) {
    return NULL;
  }
  const size_t n = strcspn(owner, "<");
  for (int i = 0; types[i].name; i++) {
    if (strlen(types[i].name) == n && !strncmp(owner, types[i].name, n)) {
      if (!strcmp(types[i].storage, "$Sequence") &&
          !strcmp(owner + n, "<$Rfc822Token>")) {
        return types[i].storage;
      }
      const char *args = (!strcmp(types[i].storage, "$StringMap") ||
                          !strcmp(types[i].storage, "$Pair"))
                             ? "<string,string>"
                             : "<string>";
      return !owner[n] || !strcmp(owner + n, args) ? types[i].storage : NULL;
    }
  }
  return NULL;
}

static const char *swing_text_type(const char *owner);
static const char *awt_type(const char *owner);
static int ui_delegate_type(const char *owner);
static int swing_type(const char *owner);
static const char *swing_storage(const char *owner);
static int print_set_type(const char *owner);
static const char *print_value_type(const char *owner);

#include "sql_errors.h"
#include "util_errors.h"
#include "io_errors.h"
#include "diagnostics.h"
#include "rows.h"
#include "logging.h"
static const char *net_type(const char *owner);
static void enable_network_values(Java *j);
static const char *management_type(const char *owner);
static void enable_management(Java *j);
#include "xml_stax.h"
#include "text_format.h"
#include "scanner.h"
#include "locales.h"
#include "serial.h"
#include "image_params.h"
#include "image_streams.h"
#include "midi.h"
#include "naming.h"
#include "xml_sax.h"
#include "xml_dom.h"
#include "dom_css.h"
#include "dom_html.h"
#include "xml_transform.h"
#include "archives.h"
#include "xml_bindings.h"
static int future_type(const char *name);
#include "synchronizers.h"
#include "functions.h"
#include "awt_multicast.h"
#include "source_nodes.h"
#include "source_visitors.h"
#include "source_scanners.h"
#include "swing_multi.h"
#include "trees.h"
#include "streams.h"
#include "data_buffers.h"
#include "samples.h"
#include "rasters.h"
#include "images.h"

static int builder_type(Java *j, const char *name) {
  if (!strncmp(name, "java.lang.", 10)) {
    name += 10;
  } else if (lookup(j->declared_types, name)) {
    return 0;
  }
  return !strcmp(name, "StringBuilder") || !strcmp(name, "StringBuffer");
}

static const char *imported_type(Java *j, const char *name) {
  Name *alias = lookup(j->import_aliases, name);
  if (alias) {
    return alias->type;
  }
  Name *declared = lookup(j->declared_types, name);
  if (declared && declared->type &&
      !strcmp(declared->type, "javax.swing.plaf.synth.ColorType")) {
    j->swing = j->synth = 1;
    return "$SynthColorType";
  }
  const char *owner = declared ? declared->type : name;
  if (owner && !strcmp(owner, "org.w3c.dom.css.CSS2Properties")) {
    j->dom_css = 1;
    return "$CSS2Properties";
  }
  const char *html = dom_html_type(j, owner);
  if (html) {
    return html;
  }
  const char *visitor = source_visitor_type(j, owner);
  if (visitor) {
    return visitor;
  }
  if (declared && declared->type && function_type(declared->type) &&
      (!lookup(j->android_types, name) || lookup(j->android_actions, declared->type))) {
    return declared->type;
  }
  if (!declared && !strcmp(name, "Runnable")) {
    return "java.lang.Runnable";
  }
  return name;
}

static const char *mapped_type(Java *j, const char *base) {
  base = imported_type(j, base);
  if (j->source_visitors && source_node_type(base)) {
    return format(j, "(%s|null)", base);
  }
  const SparseArrayType *sparse = sparse_array(j, base);
  if (sparse) {
    return sparse_storage(j, sparse, base);
  }
  if (half_owner(j, base)) {
    return half_type(j);
  }
  if (rs_packer(j, base)) {
    return rs_packer_type(j);
  }
  int matrix = rs_matrix(j, base);
  if (matrix) {
    return rs_matrix_type(j, matrix);
  }
  Name *vector = rs_vector(j, base);
  if (vector) {
    return vector->base;
  }
  int mail = rfc822_kind(j, base);
  if (mail) {
    return rfc822_type(j, mail);
  }
  int graphics = graphics_kind(j, base);
  if (graphics) {
    return graphics_type(j, graphics);
  }
  const StyleSpan *style = style_span(j, base);
  if (style) {
    return style_type(j, style);
  }
  const HealthUnit *unit = health_unit(j, base);
  if (unit) {
    return health_unit_type(j, unit);
  }
  Name *bean_import = lookup(j->declared_types, base);
  const char *imported_owner = bean_import ? bean_import->type : base;
  if (imported_owner && !strcmp(imported_owner, "javax.accessibility.Accessible")) {
    j->swing = 1;
    return "$JavaAccessible";
  }
  const char *synth = synth_type(imported_owner);
  if (synth) {
    j->swing = j->synth = 1;
    return synth;
  }
  if (imported_owner && !strcmp(imported_owner, "javax.swing.plaf.synth.Region")) {
    sdk_descriptor(j, "javax.swing.plaf.synth.Region.PANEL");
    return "$jdkRegion";
  }
  if (imported_owner && ui_delegate_type(imported_owner)) {
    j->swing = 1;
    const char *role = specialized_ui(imported_owner);
    if (role) {
      j->multi_ui = 1;
      return format(j, "$%s", role);
    }
    const char *storage = swing_storage(imported_owner);
    if (!strcmp(storage, "$MultiUIDelegate")) {
      j->multi_ui = 1;
    }
    return storage;
  }
  if (imported_owner && !strcmp(imported_owner, "java.awt.font.TextHitInfo")) {
    j->text_hits = 1;
    return "$TextHit";
  }
  const char *adapter = awt_adapter_type(imported_owner);
  if (adapter) {
    j->awt_adapters = 1;
    return adapter;
  }
  const char *callback = awt_callback_type(imported_owner);
  if (callback) {
    j->awt_multicast = j->events = 1;
    return callback;
  }
  if (imported_owner && !strcmp(imported_owner, "java.awt.AWTEventMulticaster")) {
    j->awt_multicast = 1;
    return "$AwtMulticaster";
  }
  if (imported_owner && !strcmp(imported_owner, "java.util.EventListener")) {
    return "any";
  }
  /* Use the concrete java.time value for Android locals, including when the
   * SDK callback index also contains an opaque Duration declaration. */
  if (imported_owner && java_profile() != JAVA_JDK &&
      !strcmp(imported_owner, "java.time.Duration")) {
    j->calendar |= 1;
    j->amounts = 1;
    return "($Duration|null)";
  }
  if (imported_owner && !strcmp(imported_owner, "java.time.Instant")) {
    j->calendar |= JAVA_EPOCH_INSTANT;
    return "($Calendar|null)";
  }
  const HealthSample *sample = health_sample(imported_owner);
  if (sample) {
    return health_sample_type(j, sample);
  }
  int exercise = exercise_kind(imported_owner);
  if (exercise) {
    return exercise_type(j, exercise);
  }
  int speech = speech_kind(imported_owner);
  if (speech) {
    return speech_type(j, speech);
  }
  const ExerciseGoal *goal = exercise_goal(imported_owner);
  if (goal) {
    return goal_type(j, goal);
  }
  if (goal_base(imported_owner) >= 0) {
    return goal_base_type(j, goal_base(imported_owner));
  }
  /* In the Android SDK MatchResult is an interface with overload slots.
   * User implementations need only the contract, not Matcher state. */
  if (bean_import && bean_import->type &&
      !strcmp(bean_import->type, "java.util.regex.MatchResult") &&
      lookup(j->android_types, base)) {
    return base;
  }
  if (sdk_string_iterator(j, base)) {
    return "{hasNext():boolean;next():string;remove():void}";
  }
  int span = span_kind(bean_import ? bean_import->type : base);
  if (span == SPAN_MUTABLE || span == SPAN_IMMUTABLE) {
    return span_type(j, span);
  }
  if (splitter_type(bean_import ? bean_import->type : base)) {
    return enable_splitter(j);
  }
  if (prescribed_type(bean_import ? bean_import->type : base)) {
    return enable_segments(j);
  }
  int geometry = print_geometry(bean_import ? bean_import->type : base);
  if (geometry) {
    return print_geometry_type(j, geometry);
  }
  if (java_profile() != JAVA_JDK &&
      (icu_unit_type(base) || (bean_import && icu_unit_type(bean_import->type)))) {
    j->icu_unit_type = 1;
    return "$IcuUnit";
  }
  if (java_profile() != JAVA_JDK && (!strcmp(base, icu_version_owner) ||
                                     (bean_import && bean_import->type &&
                                      !strcmp(bean_import->type, icu_version_owner)))) {
    j->icu_versions = 1;
    return "$IcuVersion";
  }
  if (bean_import && bean_import->type &&
      (bean_type(bean_import->type) || scan_type(bean_import->type) ||
       tree_type(bean_import->type) || image_type(bean_import->type) ||
       !strcmp(bean_import->type, "java.io.File"))) {
    base = bean_import->type;
  }
  if ((!strcmp(base, "PrintStream") || !strcmp(base, "ByteArrayOutputStream")) &&
      !lookup(j->declared_types, base)) {
    j->redirect = 1;
    return "$JavaOutput";
  }
  const char *stream = stream_type(base);
  if (stream) {
    if (!strcmp(stream, "$JavaInput")) {
      j->inputs = 1;
    } else {
      j->redirect = 1;
    }
    return stream;
  }
  if (!strcmp(base, "java.lang.StackTraceElement") ||
      (!strcmp(base, "StackTraceElement") && !lookup(j->declared_types, base))) {
    j->stack_frames = j->objects = 1;
    return "$JavaStackFrame";
  }
  if (diagnostic_arities(base) ||
      (bean_import && bean_import->type && diagnostic_arities(bean_import->type))) {
    j->diagnostics = j->throwables = 1;
    return "$Diagnostic";
  }
  if (io_error_type(base)) {
    j->io_errors = j->throwables = 1;
    return "$IoError";
  }
  if (util_error_arity(base) >= 0) {
    j->util_errors = j->throwables = 1;
    return "$UtilError";
  }
  if (sql_error_type(base)) {
    j->sql_errors = j->throwables = 1;
    return "$SQLException";
  }
  if (row_type(base)) {
    j->rows = 1;
    return row_type(base);
  }
  if (bean_type(base)) {
    j->events = 1;
    return bean_type(base);
  }
  if (!strcmp(base, "java.util.BitSet")) {
    j->bits = j->pipelines = 1;
    return "$JavaBits";
  }
  if (!strcmp(base, "java.util.HexFormat")) {
    j->hex_format = 1;
    return "$HexFormat";
  }
  if (logging_type(base)) {
    j->logging = 1;
    return logging_type(base);
  }
  if (xml_transform_type(base)) {
    j->redirect = j->xml_dom = j->xml_transform = 1;
    return xml_transform_type(base);
  }
  if (naming_type(base)) {
    j->naming = 1;
    return naming_type(base);
  }
  if (midi_type(base)) {
    j->midi = j->maps = j->sequences = 1;
    return midi_type(base);
  }
  if (image_stream_type(base)) {
    j->image_stream = j->inputs = j->redirect = j->buffers = 1;
    return image_stream_type(base);
  }
  if (image_param_type(base)) {
    j->image_param = 1;
    enable_images(j);
    return image_param_type(base);
  }
  if (serial_type(base)) {
    j->serial_rows = j->inputs = 1;
    return serial_type(base);
  }
  if (locale_type(base)) {
    j->locales = 1;
    return locale_type(base);
  }
  if (scan_type(base)) {
    j->scan = 1;
    return scan_type(base);
  }
  if (text_format_type(base)) {
    j->text_format = 1;
    return text_format_type(base);
  }
  if (net_type(base)) {
    enable_network_values(j);
    return net_type(base);
  }
  if (management_type(base)) {
    enable_management(j);
    return management_type(base);
  }
  if (xml_stax_type(base)) {
    if (xml_stax_io_type(base)) {
      j->xml_stax_io = j->redirect = 1;
    }
    j->xml_stax = 1;
    return xml_stax_type(base);
  }
  if (xml_sax_type(base)) {
    j->xml_sax = j->throwables = 1;
    return xml_sax_type(base);
  }
  const char *archive = archive_type(j, base);
  if (archive) {
    return archive;
  }
  const char *xml = xml_library_type(j, base);
  if (xml) {
    return xml;
  }
  if (bean_import && imported_owner && xml_dom_type(imported_owner)) {
    base = imported_owner;
  }
  if (xml_dom_type(base)) {
    j->xml_dom = 1;
    return xml_dom_type(base);
  }
  if (future_type(base)) {
    j->threads = j->futures = 1;
    return "$Future";
  }
  if (sync_type(base)) {
    j->threads = j->synchronizers = 1;
    return sync_type(base);
  }
  if (function_type(base)) {
    j->functions = 1;
    return "$JavaFn";
  }
  if (tree_type(base)) {
    j->trees = 1;
    return tree_type(base);
  }
  if (image_type(base)) {
    enable_images(j);
    return image_type(base);
  }
  if (raster_type(base)) {
    enable_rasters(j);
    return "$Raster";
  }
  if (sample_type(base)) {
    enable_samples(j);
    return "$Samples";
  }
  if (data_buffer_type(base) >= 0) {
    enable_data_buffers(j);
    return "$DataBuffer";
  }
  if (builder_type(j, base)) {
    j->builders = 1;
    return "$Builder";
  }
  if (j->source_visitors && source_node_list(base)) {
    j->sequences = 1;
    return "$Sequence";
  }
  if (j->source_visitors && !strcmp(base, "java.util.Set<$JdkEnum>")) {
    j->maps = 1;
    return "$StringSet";
  }
  const char *storage = collection_type(base);
  if (storage && strchr(base, '<')) {
    if (!strcmp(storage, "$Sequence")) {
      j->sequences = 1;
    } else {
      j->maps = 1;
    }
    return storage;
  }
  if (print_value_type(base)) {
    j->printing = 1;
    return print_value_type(base);
  }
  if (print_set_type(base)) {
    j->printing = 1;
    return "$PrintSet";
  }
  if (swing_text_type(base)) {
    j->swing_text = 1;
    return swing_text_type(base);
  }
  /* Callback annotations can name an imported desktop type by its simple
   * name. Resolve it just as we do for a fully qualified local. */
  if (bean_import && imported_owner &&
      (awt_type(imported_owner) || swing_type(imported_owner))) {
    base = imported_owner;
  }
  if (awt_type(base)) {
    j->awt = 1;
    j->geometry = 1;
    j->numeric |= 1;
    return awt_type(base);
  }
  if (swing_type(base)) {
    j->swing = 1;
    return swing_storage(base);
  }
  if ((!strcmp(base, "Exception") || !strcmp(base, "RuntimeException")) &&
      !lookup(j->declared_types, base)) {
    j->throwables = 1;
    return "$JavaThrowable";
  }
  if (!strcmp(base, "Thread") && !lookup(j->declared_types, base)) {
    j->threads = 1;
    return "$JavaThread";
  }
  if (!strcmp(base, "double") || !strcmp(base, "float") || !strcmp(base, "long") ||
      integral(base)) {
    return "number";
  }
  if (!strcmp(base, "Object") && !lookup(j->declared_types, base)) {
    return "unknown";
  }
  if ((!strcmp(base, "Class") || !strncmp(base, "Class<", 6)) &&
      !lookup(j->declared_types, "Class")) {
    /* A Class parameter also needs its type when no class literal occurs. */
    class_object(j, "java.lang.Class");
    return "$JavaClass";
  }
  if (!strcmp(base, "String")) {
    return "string";
  }
  if (!strcmp(base, "CharSequence") && !lookup(j->declared_types, base)) {
    j->char_sequences = 1;
    return "$JavaCharSequence";
  }
  if (!strcmp(base, "Number") && !lookup(j->declared_types, base)) {
    j->wrappers = j->builders = j->math_calls = 1;
    j->numeric |= 3;
    return "$PrimitiveBox";
  }
  if (!strcmp(base, "Integer") && !lookup(j->declared_types, base)) {
    return "Number";
  }
  Name *descriptor = lookup(j->declared_types, base);
  if (descriptor && descriptor->parameters) {
    const char *raw = base;
    for (Name *param = descriptor->parameters; param; param = param->next) {
      raw = format(j, "%s%cany", raw, raw == base ? '<' : ',');
    }
    return format(j, "%s>", raw);
  }
  return base;
}

/* Java treats adjacent closing angles as individual tokens in type lists.
 * Leave the shift operators intact everywhere else. */
static int split_type_close(Lexer *l) {
  if (!token_is(l, ">>") && !token_is(l, ">>>")) {
    return 0;
  }
  l->token.text++;
  l->token.start++;
  return 1;
}

static int skip_type_arguments(Lexer *look, unsigned depth) {
  if (!token_take(look, "<")) {
    return 1;
  }
  if (depth >= 160) {
    return 0;
  }
  do {
    if (token_take(look, "?") && !token_take(look, "extends") &&
        !token_take(look, "super")) {
      continue;
    }
    if (look->token.kind != TOK_NAME) {
      return 0;
    }
    lex_next(look);
    if (!skip_type_arguments(look, depth + 1)) {
      return 0;
    }
  } while (token_take(look, ","));
  return split_type_close(look) || token_take(look, ">");
}

/* The shared checker handles type arguments without runtime descriptors. */
static const char *parameterized(Java *j, const char *name, int declaration) {
  if (!declaration) {
    name = imported_type(j, name);
  }
  if (!take(j, "<")) {
    return name;
  }
  if (!declaration && take(j, ">")) {
    return name;
  }
  /* Resolve generic function targets before adding their arguments. Android
   * callback contracts also use the raw names for opaque SDK references. */
  Name *import = declaration ? NULL : lookup(j->declared_types, name);
  if (import && import->type &&
      (collection_type(import->type) || function_type(import->type))) {
    name = import->type;
  }
  if (++j->depth > 160) {
    error(j, "type nesting too deep");
  }
  const char *prefix = name;
  do {
    if (!declaration) {
      reference(j, 0);
    }
    const char *arg;
    if (!declaration && take(j, "?")) {
      arg = take(j, "extends") ? identifier(j) : "Object";
      if (take(j, "super")) {
        arg = identifier(j);
      }
    } else {
      arg = identifier(j);
    }
    if (declaration) {
      declare(j, &j->type_parameters, arg, NULL, 0);
      if (take(j, "extends")) {
        const char *bound = identifier(j);
        j->type_parameters->type = bound;
        arg = format(j, "%s extends %s", arg, mapped_type(j, bound));
        while (take(j, "&")) {
          arg = format(j, "%s & %s", arg, identifier(j));
        }
      }
    } else {
      if (token_is(&j->l, "<")) {
        if (after(j, ">")) {
          error(j, "expected a type argument");
        }
        arg = parameterized(j, arg, 0);
      }
      arg = mapped_type(j, arg);
    }
    prefix = format(j, "%s%c%s", prefix, prefix == name ? '<' : ',', arg);
  } while (take(j, ","));
  if (!split_type_close(&j->l)) {
    expect(j, ">");
  }
  j->depth--;
  /* R and P erase to Object in the imported JDK visitor contracts. */
  if (j->source_visitors &&
      (!strcmp(name, "$JavaTreeVisitor") || !strcmp(name, "$JavaDocTreeVisitor") ||
       !strcmp(name, "$JavaSimpleTreeVisitor") ||
       !strcmp(name, "$JavaSimpleDocTreeVisitor") ||
       !strcmp(name, "$JavaTreeScanner") || !strcmp(name, "$JavaDocTreeScanner"))) {
    return name;
  }
  return format(j, "%s>", prefix);
}

static const char *type(Java *j) {
  if (token_is(&j->l, "long") && !after(j, "[")) {
    error(j, "unsupported primitive");
  }
  qualify(j);
  reference(j, 0);
  const char *name = parameterized(j, identifier(j), 0);
  while (take(j, "[")) {
    expect(j, "]");
    name = format(j, "%s[]", name);
  }
  return name;
}

static void annotation(Java *j, const char *name) {
  write_word(j, ":");
  size_t n = strcspn(name, "[");
  const char *base = source_text(j->l.source->arena, name, n);
  Name *element = name[n] ? lookup(j->android_listeners, base) : NULL;
  write_word(j, element ? format(j, "(%s|null)", element->type) : mapped_type(j, base));
  if (name[n]) {
    write_word(j, name + n);
  }
}

static const char *initial(const char *name) {
  if (!strcmp(name, "boolean")) {
    return "false";
  }
  if (integral(name) || !strcmp(name, "long") || !strcmp(name, "float") ||
      !strcmp(name, "double")) {
    return "0";
  }
  return "null";
}

static int modifiers(Java *j);
static void skip_body(Java *j);
#include "annotations.h"

static int modifiers(Java *j) {
  j->annotations = NULL;
  Name **tail = &j->annotations;
  j->abstract = j->is_final = j->is_native = j->synchronized = 0;
  int is_static = 0;
  for (;;) {
    if (take(j, "static")) {
      is_static = 1;
    } else if (take(j, "abstract")) {
      j->abstract = 1;
    } else if (take(j, "final")) {
      j->is_final = 1;
    } else if (take(j, "synchronized")) {
      j->synchronized = 1;
    } else if (take(j, "native")) {
      j->is_native = 1;
    } else if (token_is(&j->l, "@") && !after(j, "interface")) {
      read_annotation(j, &tail);
    } else if (token_is(&j->l, "non") && after(j, "-")) {
      next(j);
      expect(j, "-");
      expect(j, "sealed");
    } else if (!take(j, "public") && !take(j, "private") && !take(j, "protected") &&
               !take(j, "strictfp") && !take(j, "transient") && !take(j, "volatile") &&
               !take(j, "sealed")) {
      return is_static;
    }
  }
}

static void block(Java *j);

static int argument_list(Java *j, const char *first) {
  int count = 0;
  expect(j, "(");
  write_word(j, "(");
  if (first) {
    write_word(j, first);
    if (!token_is(&j->l, ")")) {
      write_word(j, ",");
    }
  }
  if (!token_is(&j->l, ")")) {
    for (;;) {
      count++;
      expression(j, NULL);
      if (!take(j, ",")) {
        break;
      }
      write_word(j, ",");
    }
  }
  expect(j, ")");
  write_word(j, ")");
  return count;
}

static void arguments(Java *j) {
  argument_list(j, NULL);
}

/* Keep Java literal rules local to this frontend. A character occupies a
 * single UTF-16 code unit and participates in numeric expressions. */
static void character(Java *j, Token token) {
  const unsigned char *bytes = (const unsigned char *)token.text;
  size_t n = token.text_length;
  if (!n || n > 3 || (n == 1 && bytes[0] >= 128) ||
      (n == 2 && (bytes[0] & 0xe0) != 0xc0) || (n == 3 && (bytes[0] & 0xf0) != 0xe0)) {
    error(j, "expected one UTF-16 character");
  }
  unsigned code = n == 1 ? bytes[0] : bytes[0] & (n == 2 ? 31 : 15);
  for (size_t i = 1; i < n; i++) {
    if ((bytes[i] & 0xc0) != 0x80) {
      error(j, "invalid character literal");
    }
    code = (code << 6) | (bytes[i] & 63);
  }
  char number[16];
  snprintf(number, sizeof number, "%u", code);
  write_word(j, number);
}

static const char *number_literal(Java *j, Token t) {
  const char *text = t.text;
  int decimal = text[0] != '0' || !text[1] || !strchr("xXbB", text[1]);
  next(j);
  int suffix = decimal && j->l.token.start == t.end;
  int single = suffix && (take(j, "f") || take(j, "F"));
  int floating = single || (suffix && (take(j, "d") || take(j, "D"))) ||
                 (decimal && strpbrk(text, ".eE"));
  /* A millisecond timestamp needs more than 32 bits. Accept literal long
   * arguments only where the shared numeric representation is exact. */
  int wide = !floating && j->l.token.start == t.end && (take(j, "L") || take(j, "l"));
  if (wide && t.number > 9007199254740991.0) {
    source_error(j->l.source, t.start,
                 "Java: long literal outside exact numeric range");
  }
  if (single) {
    j->numeric |= 1;
    write_word(j, "$javaF32(");
  }
  if (decimal && !floating && text[0] == '0' && text[1]) {
    const char *digits = text + 1;
    while (*digits == '_') {
      digits++;
    }
    if (!*digits || digits[strspn(digits, "01234567_")]) {
      source_error(j->l.source, t.start, "Java: invalid octal literal");
    }
    append(j, "0o", 2);
    write_word(j, digits);
  } else {
    write_word(j, text);
  }
  if (single) {
    write_word(j, ")");
  }
  return wide ? "long" : single ? "float" : floating ? "double" : "int";
}

static const char *class_object(Java *j, const char *name);

static int reified_array(Java *j, const char *element) {
  return j->class_objects || (!integral(element) && strcmp(element, "long") &&
                              strcmp(element, "float") && strcmp(element, "double") &&
                              strcmp(element, "boolean") && !strchr(element, '['));
}

/* Java reference slots can hold null without widening their declared type. */
static void default_value(Java *j, const char *kind) {
  write_word(j, initial(kind));
  if (!strcmp(initial(kind), "null")) {
    write_word(j, "as unknown as");
    size_t end = strcspn(kind, "[");
    write_word(j, mapped_type(j, source_text(j->l.source->arena, kind, end)));
    write_word(j, kind + end);
  }
}

static void array_initializer(Java *j, const char *element) {
  int reified = reified_array(j, element);
  if (reified) {
    /* An Object[] can mix unrelated values and arrays of different ranks.
     * Use the declared element type instead of inferring it from the first item. */
    int object = !strcmp(element, "Object") && !lookup(j->declared_types, element);
    write_word(j, format(j, object ? "$javaArray<unknown>(%s," : "$javaArray(%s,",
                         class_object(j, format(j, "%s[]", element))));
  }
  expect(j, "{");
  /* An empty initializer has no first element to infer from. Retain the
   * Java component type for var declarations and overloaded calls. */
  int empty = token_is(&j->l, "}");
  write_word(j, empty ? "([" : "[");
  while (!token_is(&j->l, "}")) {
    if (token_is(&j->l, "null") && (after(j, ",") || after(j, "}")) &&
        !strcmp(initial(element), "null")) {
      default_value(j, element);
      next(j);
    } else {
      expression(j, element);
    }
    if (!take(j, ",")) {
      break;
    }
    write_word(j, ",");
  }
  expect(j, "}");
  write_word(j, "]");
  if (empty) {
    size_t end = strcspn(element, "[");
    const char *base = source_text(j->l.source->arena, element, end);
    write_word(j, format(j, " as %s%s[])", mapped_type(j, base), element + end));
  }
  if (reified) {
    write_word(j, ")");
  }
}

/* Insert a numeric conversion only after both operands are known. Keep the
 * generated offsets of the original operands valid for diagnostic mapping. */
static void wrap(Java *j, size_t start, const char *prefix, const char *suffix) {
  size_t n = strlen(prefix), end = j->length;
  Source *normalized = j->normalized;
  j->normalized = NULL;
  append(j, prefix, n);
  j->normalized = normalized;
  memmove(j->buffer + start + n, j->buffer + start, end - start);
  memcpy(j->buffer + start, prefix, n);
  for (SourcePosition *p = j->l.source->arena->positions;
       p && p->generated == normalized && p->offset >= start; p = p->previous) {
    p->offset += n;
  }
  write_word(j, suffix);
}

static int integral(const char *name) {
  return !strcmp(name, "int") || !strcmp(name, "byte") || !strcmp(name, "short") ||
         !strcmp(name, "char");
}

static void convert(Java *j, size_t start, const char *target, const char *from) {
  /* Graphics callback results can be null. Keep their Java reference value
   * when assigning to a local with a non-null TypeScript storage type. */
  if (j->graphics && target && graphics_kind(j, target)) {
    wrap(j, start, "(", ")!");
    return;
  }
  if (target && !strcmp(target, "long")) {
    /* Byte-buffer and array values share the exact integer range of the JS backend. */
    wrap(j, start,
         "((v:number)=>{if(!Number.isSafeInteger(v))throw new Error('long outside "
         "exact numeric range');return v;})(",
         ")");
    return;
  }
  if (target &&
      ((!strcmp(from, "boolean") &&
        (integral(target) || !strcmp(target, "double") || !strcmp(target, "float"))) ||
       (!strcmp(target, "boolean") &&
        (integral(from) || !strcmp(from, "double") || !strcmp(from, "float"))))) {
    error(j, "forbidden boolean conversion");
  }
  if (target && !strcmp(from, "Integer") && !lookup(j->declared_types, from) &&
      (integral(target) || !strcmp(target, "double") || !strcmp(target, "float"))) {
    wrap(j, start, "Number(", ")");
    from = "int";
  }
  if (!target || (!strcmp(target, from) && strcmp(target, "int"))) {
    return;
  }
  if (!strcmp(target, "Integer") && !lookup(j->declared_types, target) &&
      integral(from)) {
    wrap(j, start, "new Number(", ")");
  } else if (!strcmp(target, "float")) {
    j->numeric |= 1;
    wrap(j, start, "$javaF32(", ")");
  } else if (integral(target)) {
    if (!strcmp(from, "double") || !strcmp(from, "float")) {
      j->numeric |= 2;
      wrap(j, start, "$javaI32(", ")");
    }
    if (!strcmp(target, "byte")) {
      wrap(j, start, "((", ") << 24 >> 24)");
    } else if (!strcmp(target, "short")) {
      wrap(j, start, "((", ") << 16 >> 16)");
    } else if (!strcmp(target, "char")) {
      wrap(j, start, "((", ") & 65535)");
    } else {
      wrap(j, start, "((", ") | 0)");
    }
  }
}

static const char *operation_with_range(Java *j, int minimum, int *bounded);

static const char *operation(Java *j, int minimum) {
  int bounded;
  return operation_with_range(j, minimum, &bounded);
}

/* A closing delimiter on its own line participates in the common indent.
 * Strip incidental whitespace before interpreting the Java escapes. */
static void text_block(Java *j, Token token) {
  const char *p = token.text, *end = p + token.text_length;
  while (p < end && strchr(" \t\f", *p)) {
    p++;
  }
  if (p == end || !strchr("\r\n", *p)) {
    error(j, "expected a line break after the text block opener");
  }
  if (*p++ == '\r' && p < end && *p == '\n') {
    p++;
  }
  size_t indent = SIZE_MAX;
  const char *first = p;
  for (;;) {
    const char *line = p;
    while (p < end && strchr(" \t\f", *p)) {
      p++;
    }
    if ((p == end || !strchr("\r\n", *p)) && (size_t)(p - line) < indent) {
      indent = p - line;
    }
    while (p < end && !strchr("\r\n", *p)) {
      p++;
    }
    if (p == end) {
      break;
    }
    if (*p++ == '\r' && p < end && *p == '\n') {
      p++;
    }
  }
  append(j, "\"", 1);
  p = first;
  while (p < end) {
    const char *line = p;
    while (p < end && !strchr("\r\n", *p)) {
      p++;
    }
    const char *last = p;
    while (last > line && strchr(" \t\f", last[-1])) {
      last--;
    }
    int continued = 0;
    for (const char *q =
             line + (indent < (size_t)(last - line) ? indent : (size_t)(last - line));
         q < last; q++) {
      if (*q == '\\') {
        if (++q == last) {
          continued = 1;
          break;
        }
        if (*q == 's') {
          append(j, " ", 1);
        } else {
          append(j, q - 1, 2);
        }
      } else {
        if (*q == '"') {
          append(j, "\\", 1);
        }
        append(j, q, 1);
      }
    }
    if (p < end) {
      if (!continued) {
        append(j, "\\n", 2);
      }
      if (*p++ == '\r' && p < end && *p == '\n') {
        p++;
      }
    }
  }
  write_word(j, "\"");
}

static void switch_body(Java *j, int as_expression);
static const char *signature_type(Java *j);

/* Imported and fully qualified SDK types must select the same slot. */
static const char *dispatch_type(Java *j, const char *type) {
  if (!j->android_types || !type) {
    return type;
  }
  size_t n = strcspn(type, "[");
  const char *key = type[n] ? source_text(j->l.source->arena, type, n) : type;
  Name *ref = lookup(j->android_types, key);
  return ref ? format(j, "%s%s", ref->type, type + n) : type;
}

static Name *resolve_method(Java *j, Name *method, const char *argument, int count) {
  for (Name *m = method; m; m = lookup(m->next, method->name)) {
    if (m->arity == count && argument && m->signature &&
        !strcmp(argument, m->signature)) {
      return m;
    }
  }
  if (argument && count == 1) {
    Name *base = lookup(j->declared_types, argument);
    for (unsigned depth = 0; base && base->base && depth < 160; depth++) {
      for (Name *m = method; m; m = lookup(m->next, method->name)) {
        if (m->signature && !strcmp(m->signature, dispatch_type(j, base->base))) {
          return m;
        }
      }
      base = lookup(j->declared_types, base->base);
    }
    for (Name *m = method; m; m = lookup(m->next, method->name)) {
      if (m->signature &&
          ((!strcmp(argument, "int") && !strcmp(m->signature, "Integer")) ||
           (!strcmp(argument, "Integer") && !strcmp(m->signature, "int")))) {
        return m;
      }
    }
    if (!strcmp(argument, "String")) {
      for (Name *m = method; m; m = lookup(m->next, method->name)) {
        if (m->signature && !strcmp(m->signature, "CharSequence")) {
          return m;
        }
      }
    }
    for (Name *m = method; m; m = lookup(m->next, method->name)) {
      if (m->signature && !strcmp(m->signature, "Object")) {
        return m;
      }
    }
  }
  error(j, count == 1 ? "no applicable single-argument overload"
                      : "no applicable overload");
  return NULL;
}

static Name *resolve_arity(Java *j, Name *method, int count) {
  for (Name *m = method; m; m = lookup(m->next, method->name)) {
    if (m->arity == count) {
      return m;
    }
  }
  error(j, format(j, "no overload of %s with %d arguments", method->name, count));
  return NULL;
}

static const char *overloaded_call(Java *j, Name *method) {
  size_t start = j->length;
  Name *typed = method;
  while (typed && typed->by_arity) {
    typed = lookup(typed->next, method->name);
  }
  if (!typed) {
    int count = argument_list(j, NULL);
    Name *resolved = resolve_arity(j, method, count);
    wrap(j, start, resolved->overload, "");
    return resolved->type;
  }
  expect(j, "(");
  write_word(j, "(");
  size_t value = j->length;
  const char *types = NULL;
  int count = 0;
  if (!token_is(&j->l, ")")) {
    do {
      if (count) {
        write_word(j, ",");
      }
      const char *kind = dispatch_type(j, operation(j, 2));
      types = count ? format(j, "%s,%s", types, kind) : kind;
      count++;
    } while (take(j, ","));
  }
  expect(j, ")");
  Name *resolved = resolve_arity(j, method, count);
  if (!resolved->by_arity) {
    resolved = resolve_method(j, method, types, count);
    if (count == 1) {
      convert(j, value, resolved->signature, types);
    }
  }
  wrap(j, start, resolved->overload, ")");
  return resolved->type;
}

/* An import alias protects generated helpers from shadowing. Java reflection
 * and run-time type markers still identify the original declaration. */
static Name *reified_declaration(Java *j, const char *name) {
  for (Name *alias = j->import_aliases; alias; alias = alias->next) {
    if (!strcmp(alias->type, name)) {
      name = alias->name;
      break;
    }
  }
  return lookup(j->declared_types, name);
}

static const char *class_marker(Java *j, const char *name, int declaration);

static const char *type_test(Java *j, const char *name) {
  Name *binding = lookup(j->declared_types, name);
  const char *owner = binding ? binding->type : name;
  const StyleSpan *style = style_span(j, name);
  if (style) {
    return format(j, "value instanceof %s", style_type(j, style));
  }
  const HealthSample *sample = health_sample(owner);
  if (sample) {
    return format(j, "value instanceof %s", health_sample_type(j, sample));
  }
  int exercise = exercise_kind(owner);
  if (exercise) {
    return format(j, "value instanceof %s", exercise_type(j, exercise));
  }
  int speech = speech_kind(owner);
  if (speech) {
    return format(j, "value instanceof %s", speech_type(j, speech));
  }
  const ExerciseGoal *goal = exercise_goal(owner);
  if (goal) {
    return format(j, "value instanceof %s", goal_type(j, goal));
  }
  if (goal_base(owner) >= 0) {
    return format(j, "value instanceof %s", goal_base_type(j, goal_base(owner)));
  }
  if (half_owner(j, name)) {
    return format(j, "value instanceof %s", half_type(j));
  }
  int graphics = graphics_kind(j, name);
  if (graphics) {
    return format(j, "value instanceof %s", graphics_type(j, graphics));
  }
  const SparseArrayType *sparse = sparse_array(j, name);
  if (sparse) {
    j->sparse |= sparse->flag;
    return format(j, "value instanceof %s", sparse->type);
  }
  if (!strcmp(name, "String")) {
    return "typeof value === 'string'";
  }
  if (!strcmp(name, "boolean")) {
    return "typeof value === 'boolean'";
  }
  if (!strcmp(name, "Object")) {
    return "value != null";
  }
  if (!strcmp(name, "CharSequence") && !lookup(j->declared_types, name)) {
    return format(j,
                  "typeof value === 'string' || (typeof value === 'object' && value "
                  "!== null && %s in value)",
                  class_marker(j, name, 0));
  }
  const char *base = source_text(j->l.source->arena, name, strcspn(name, "<"));
  return format(j, "typeof value === 'object' && value !== null && %s in value",
                class_marker(j, base, 0));
}

#include "class_objects.h"
#include "throwables.h"
#include "arrays.h"
#include "math_calls.h"
#include "pipelines.h"

static const char *fn_static(Java *j) {
  if (j->l.token.kind != TOK_NAME ||
      (!token_is(&j->l, "java") && !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  static const char *fn[] = {
      "java.util.function.IntUnaryOperator",    "java.util.function.LongUnaryOperator",
      "java.util.function.DoubleUnaryOperator", "java.util.function.Function",
      "java.util.function.UnaryOperator",       "java.util.function.Predicate",
      "java.util.function.BinaryOperator"};
  for (int i = 0; i < 7; i++) {
    Lexer look;
    const char *name = sdk_call(j, fn[i], &look);
    if (!name) {
      continue;
    }
    if (i < 5    ? strcmp(name, "identity")
        : i == 5 ? (strcmp(name, "isEqual") && strcmp(name, "not"))
                 : (strcmp(name, "minBy") && strcmp(name, "maxBy"))) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->functions = 1;
    write_word(j, "$makeFn");
    argument_list(j, format(j, "'%s'", name));
    return fn[i];
  }
  return NULL;
}

#include "buffers.h"
#include "sequences.h"
#include "priority.h"
#include "futures.h"
#include "bit_sets.h"
#include "hex_format.h"
#include "java_text.h"
#include "objects.h"
#include "network_values.h"
#include "charsets.h"
#include "management.h"
#include "wrappers.h"
#include "factories.h"
#include "maps.h"
#include "vectors.h"
#include "geometry.h"
#include "amounts.h"
#include "big_numbers.h"
#include "calendar.h"
#include "sql_dates.h"
#include "swing_text.h"
#include "awt.h"
#include "swing.h"
#include "atomics.h"
#include "printing.h"
#include "events.h"
#include "text_hits.h"
#include "builders.h"
#include "finalization.h"

static void class_declaration(Java *j, Name *nested, int local, const char *anonymous,
                              int arity);

static const char *static_owner(Java *j) {
  return j->descriptor->is_interface ? format(j, "$static$%s", j->owner) : j->owner;
}

/* Resolve a qualified SDK constructor once before asking each adapter.
 * A declaration in the source always wins over an imported SDK class. */
static const char *sdk_constructor(Java *j) {
  if (!token_is(&j->l, "new")) {
    return NULL;
  }
  Lexer look = j->l;
  lex_next(&look);
  if (look.token.kind != TOK_NAME) {
    return NULL;
  }
  const char *owner = look.token.text;
  Name *import = lookup(j->declared_types, owner);
  if (import) {
    if (!import->type) {
      return NULL;
    }
    owner = import->type;
  } else if (!strcmp(owner, "StackTraceElement")) {
    owner = "java.lang.StackTraceElement";
  } else if (!builder_type(j, owner) && strcmp(owner, "java") &&
             strcmp(owner, "javax") && strcmp(owner, "org") && strcmp(owner, "com") &&
             strcmp(owner, "android") && !half_owner(j, owner) &&
             !graphics_kind(j, owner) && !style_span(j, owner) &&
             !rfc822_kind(j, owner) && !rs_packer(j, owner) && !rs_vector(j, owner) &&
             !rs_matrix(j, owner) && !sparse_array(j, owner)) {
    return NULL;
  }
  lex_next(&look);
  while (token_take(&look, ".") && look.token.kind == TOK_NAME) {
    owner = format(j, "%s.%s", owner, look.token.text);
    lex_next(&look);
  }
  if (!strcmp(owner, "java.lang.StackTraceElement") && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->stack_frames = j->objects = 1;
    write_word(j, "new $JavaStackFrame");
    int count = argument_list(j, NULL);
    if (count != 4 && count != 7) {
      error(j, "invalid StackTraceElement constructor");
    }
    return owner;
  }
  const char *arities = diagnostic_arities(owner);
  if (arities && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->diagnostics = j->throwables = 1;
    write_word(j, "new $Diagnostic");
    int count = argument_list(j, format(j, "'%s'", owner));
    if (count > 4 || !strchr(arities, '0' + count)) {
      error(j, "invalid Java diagnostic exception constructor");
    }
    return owner;
  }
  const IoErrorType *io_error = io_error_type(owner);
  if (io_error && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->io_errors = j->throwables = 1;
    write_word(j, "new $IoError");
    int count = argument_list(j, format(j, "'%s','%s'", owner, io_error->family));
    if (count > 3 || !strchr(io_error->arities, '0' + count)) {
      error(j, "invalid Java I/O exception constructor");
    }
    return owner;
  }
  if (half_owner(j, owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    write_word(j, format(j, "new %s", half_type(j)));
    half_arguments(j, "C");
    return owner;
  }
  int mail = rfc822_kind(j, owner);
  if (mail && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    write_word(j, format(j, "new %s", rfc822_type(j, mail)));
    if (argument_list(j, NULL) != (mail == RFC_TOKEN ? 3 : 0)) {
      error(j, "invalid RFC 822 constructor");
    }
    return owner;
  }
  int graphics = graphics_kind(j, owner);
  if (graphics && token_is(&look, "(")) {
    graphics_constructor(j, graphics, look);
    return owner;
  }
  const StyleSpan *style = style_span(j, owner);
  if (style && token_is(&look, "(")) {
    style_constructor(j, style, look);
    return owner;
  }
  const HealthSample *sample = health_sample(owner);
  if (sample && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    write_word(j, format(j, "new %s", health_sample_type(j, sample)));
    exercise_arguments(j, sample->signature);
    return owner;
  }
  int exercise = exercise_kind(owner);
  if (exercise && token_is(&look, "(")) {
    exercise_constructor(j, exercise, look);
    return owner;
  }
  int speech = speech_kind(owner);
  if (speech && token_is(&look, "(")) {
    speech_constructor(j, owner, speech, look);
    return owner;
  }
  int span = span_kind(owner);
  if ((span == SPAN_MUTABLE || span == SPAN_IMMUTABLE) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    write_word(j, format(j, "new %s", span_type(j, span)));
    if (argument_list(j, NULL) != 1) {
      error(j, "expected one span source");
    }
    return owner;
  }
  if (splitter_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    expect(j, "(");
    write_word(j, format(j, "new %s(", enable_splitter(j)));
    const char *delimiter = operation(j, 2);
    if ((integral(delimiter) && strcmp(delimiter, "char")) ||
        !strcmp(delimiter, "float") || !strcmp(delimiter, "double")) {
      error(j, "SimpleStringSplitter requires a char delimiter");
    }
    expect(j, ")");
    write_word(j, ")");
    return owner;
  }
  if (prescribed_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    write_word(j, format(j, "new %s", enable_segments(j)));
    if (argument_list(j, NULL) != 1) {
      error(j, "PrescribedSegmentFinder requires one array of boundaries");
    }
    return owner;
  }
  const ExerciseGoal *goal = exercise_goal(owner);
  if (goal && token_is(&look, "(")) {
    goal_constructor(j, goal, look);
    return owner;
  }
  int geometry = print_geometry(owner);
  if (geometry && token_is(&look, "(")) {
    print_geometry_constructor(j, geometry, look);
    return owner;
  }
  const SparseArrayType *sparse = sparse_array(j, owner);
  if (sparse && (token_is(&look, "(") || (!sparse->value && token_is(&look, "<")))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    owner = parameterized(j, owner, 0);
    write_word(j, format(j, "new %s", sparse_storage(j, sparse, owner)));
    if (argument_list(j, NULL) > 1) {
      error(j, "sparse array constructor takes at most one capacity");
    }
    return owner;
  }
  if (rs_packer(j, owner) && token_is(&look, "(")) {
    rs_packer_constructor(j, look);
    return owner;
  }
  int matrix = rs_matrix(j, owner);
  if (matrix && token_is(&look, "(")) {
    rs_matrix_constructor(j, matrix, look);
    return owner;
  }
  Name *vector = rs_vector(j, owner);
  if (vector && token_is(&look, "(")) {
    rs_constructor(j, vector, look);
    return owner;
  }
  if (!strcmp(owner, "java.util.BitSet") && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->bits = j->pipelines = 1;
    write_word(j, "new $JavaBits");
    arguments(j);
    return owner;
  }
  if (logging_type(owner) && token_is(&look, "(") &&
      strcmp(owner, "java.util.logging.Logger") &&
      strcmp(owner, "java.util.logging.LogManager") &&
      strcmp(owner, "java.util.logging.Level") &&
      strcmp(owner, "java.util.logging.Formatter") &&
      strcmp(owner, "java.util.logging.Handler")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->logging = 1;
    const char *type = logging_type(owner);
    write_word(j, format(j, "new %s", type));
    if (!strcmp(type, "$LogHandler")) {
      argument_list(j, format(j, "'%s'", owner + 18));
    } else {
      arguments(j);
    }
    return owner;
  }
  if (xml_transform_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->redirect = j->xml_dom = j->xml_transform = 1;
    write_word(j, format(j, "new %s", xml_transform_type(owner)));
    arguments(j);
    return owner;
  }
  if (naming_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->naming = 1;
    const char *parent = naming_parent(owner);
    if (parent) {
      write_word(j, "$namingProblem");
      if (argument_list(j, format(j, "'%s','%s'", owner, parent)) > 1) {
        error(j, "expected at most one naming exception message");
      }
    } else {
      if (!strcmp(owner, "javax.naming.NamingSecurityException")) {
        error(j, "cannot instantiate abstract NamingSecurityException");
      }
      write_word(j, format(j, "new %s", naming_type(owner)));
      arguments(j);
    }
    return owner;
  }
  if (midi_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->midi = j->maps = j->sequences = 1;
    write_word(j, format(j, "new %s", midi_type(owner)));
    arguments(j);
    return owner;
  }
  if (image_stream_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->image_stream = j->inputs = j->redirect = j->buffers = 1;
    write_word(j, format(j, "new %s", image_stream_type(owner)));
    arguments(j);
    return owner;
  }
  if (image_param_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->image_param = 1;
    enable_images(j);
    write_word(j, format(j, "new %s", image_param_type(owner)));
    arguments(j);
    return owner;
  }
  if (serial_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->serial_rows = j->inputs = 1;
    write_word(j, format(j, "new %s", serial_type(owner)));
    arguments(j);
    return owner;
  }
  if (locale_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->locales = 1;
    write_word(j, format(j, "new %s", locale_type(owner)));
    arguments(j);
    return owner;
  }
  if (scan_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->scan = 1;
    write_word(j, format(j, "new %s", scan_type(owner)));
    arguments(j);
    return owner;
  }
  if (text_format_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->text_format = 1;
    write_word(j, format(j, "new %s", text_format_type(owner)));
    arguments(j);
    return owner;
  }
  if (net_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_network_values(j);
    write_word(j, format(j, "new %s", net_type(owner)));
    arguments(j);
    return owner;
  }
  if (management_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_management(j);
    write_word(j, format(j, "new %s", management_type(owner)));
    arguments(j);
    return owner;
  }
  if (xml_stax_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    if (xml_stax_io_type(owner)) {
      j->xml_stax_io = j->redirect = 1;
    }
    j->xml_stax = 1;
    write_word(j, format(j, "new %s", xml_stax_type(owner)));
    arguments(j);
    return owner;
  }
  if (token_is(&look, "(") && archive_type(NULL, owner)) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    write_word(j, format(j, "new %s", archive_type(j, owner)));
    arguments(j);
    return owner;
  }
  if (xml_sax_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->xml_sax = j->throwables = 1;
    write_word(j, format(j, "new %s", xml_sax_type(owner)));
    arguments(j);
    return owner;
  }
  if ((!strcmp(owner, "java.awt.image.BufferedImage") ||
       !strcmp(owner, "java.awt.image.ComponentColorModel") ||
       !strcmp(owner, "java.awt.image.IndexColorModel") ||
       !strcmp(owner, "java.awt.image.DirectColorModel")) &&
      token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_images(j);
    if (!strcmp(owner, "java.awt.image.IndexColorModel")) {
      j->images |= 2;
    }
    if (!strcmp(owner, "java.awt.image.ComponentColorModel")) {
      j->images |= 4;
    }
    write_word(j, format(j, "new %s", image_type(owner)));
    arguments(j);
    return owner;
  }
  if (sample_type(owner) == 2 && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_samples(j);
    write_word(j, "new $Samples");
    argument_list(j, format(j, "'%s'", owner + 15));
    return owner;
  }
  if ((!strcmp(owner, "java.util.IntSummaryStatistics") ||
       !strcmp(owner, "java.util.LongSummaryStatistics") ||
       !strcmp(owner, "java.util.DoubleSummaryStatistics")) &&
      token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->pipelines = 1;
    write_word(j, "new $Statistics");
    argument_list(j, owner[10] == 'I'   ? "'Int'"
                     : owner[10] == 'D' ? "'Double'"
                                        : "'Long'");
    return owner;
  }
  int arity = util_error_arity(owner);
  if (arity >= 0 && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->util_errors = j->throwables = 1;
    write_word(j, "new $UtilError");
    int count = argument_list(j, format(j, "'%s'", owner + 10));
    if (count > arity ||
        (count < arity && strcmp(owner, "java.util.IllformedLocaleException"))) {
      error(j, "invalid java.util exception constructor");
    }
    return owner;
  }
  if (sql_error_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->sql_errors = j->throwables = 1;
    write_word(j, "new $SQLException");
    argument_list(j, format(j, "'%s'", owner));
    return owner;
  }
  if (!strcmp(owner, "javax.sql.rowset.RowSetMetaDataImpl") && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->rows = 1;
    write_word(j, "new $RowMeta");
    arguments(j);
    return owner;
  }
  if ((!strcmp(owner, "javax.imageio.metadata.IIOMetadataNode") ||
       !strcmp(owner, "javax.xml.transform.dom.DOMSource") ||
       !strcmp(owner, "javax.xml.transform.dom.DOMResult")) &&
      xml_dom_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->xml_dom = 1;
    write_word(j, format(j, "new %s", xml_dom_type(owner)));
    arguments(j);
    return owner;
  }
  if (tree_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->trees = 1;
    write_word(j, format(j, "new %s", tree_type(owner)));
    arguments(j);
    return owner;
  }
  const char *stream = stream_type(owner);
  if (stream && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    if (!strcmp(stream, "$JavaInput")) {
      j->inputs = 1;
    } else {
      j->redirect = 1;
    }
    write_word(j, format(j, "new %s", stream));
    argument_list(j, format(j, "'%s'", owner + 8));
    return owner;
  }
  int bank = data_buffer_type(owner);
  if (bank >= 0 && bank < 6 && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_data_buffers(j);
    write_word(j, "new $DataBuffer");
    argument_list(j, format(j, "%d", bank));
    return owner;
  }
  if (builder_type(j, owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->builders = 1;
    write_word(j, "new $Builder");
    arguments(j);
    return owner;
  }
  if (!strcmp(owner, "java.util.Vector")) {
    Lexer end = look;
    if (token_take(&end, "<") && token_take(&end, "Object") &&
        !lookup(j->declared_types, "Object") && token_take(&end, ">") &&
        token_is(&end, "(")) {
      while (j->l.token.start < end.token.start) {
        next(j);
      }
      j->sequences = 1;
      write_word(j, "new $Sequence");
      argument_list(j, "'Vector'");
      return owner;
    }
  }
  if (token_is(&look, "<")) {
    const char *sequence = sequence_constructor(j, owner, look);
    if (sequence) {
      return sequence;
    }
  }
  if (!strncmp(owner, "java.util.concurrent.atomic.", 28)) {
    return atomic_constructor(j, owner, look);
  }
  if (swing_text_type(owner)) {
    return swing_text_constructor(j, owner, look);
  }
  if (!strcmp(owner, "java.util.concurrent.CompletableFuture")) {
    if (token_take(&look, "<")) {
      if (look.token.kind == TOK_NAME) {
        lex_next(&look);
      }
      if (!token_take(&look, ">")) {
        return NULL;
      }
    }
    if (!token_is(&look, "(")) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->threads = j->futures = 1;
    write_word(j, "new $Future");
    arguments(j);
    return owner;
  }
  if (sync_type(owner) && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->threads = j->synchronizers = 1;
    write_word(j, format(j, "new %s", sync_type(owner)));
    arguments(j);
    return owner;
  }
  if (awt_type(owner)) {
    return awt_constructor(j, owner, look);
  }
  if (!strncmp(owner, "java.awt.geom.", 14)) {
    return geometry_constructor(j, owner, look);
  }
  if (!strncmp(owner, "javax.print.", 12)) {
    return print_constructor(j, owner, look);
  }
  if (swing_type(owner) == 2) {
    return swing_constructor(j, owner, look);
  }
  return event_constructor(j, owner, look);
}

static const char *operand(Java *j, int *bounded) {
  *bounded = 0;
  size_t primary_start = j->length;
  int type_qualifier = 0, nullable_array = 0;
  qualify(j);
  Token t = j->l.token;
  const char *kind = "";
  const ThrowableType *throwable = NULL;
  const char *sdk_type = array_call(j);
  if (!sdk_type) {
    sdk_type = print_view(j);
  }
  if (!sdk_type) {
    sdk_type = locale_call(j);
  }
  if (!sdk_type) {
    sdk_type = scan_call(j);
  }
  if (!sdk_type) {
    sdk_type = text_format_call(j);
  }
  if (!sdk_type) {
    sdk_type = xml_transform_call(j);
  }
  if (!sdk_type) {
    sdk_type = logging_call(j);
  }
  if (!sdk_type) {
    sdk_type = text_hit_call(j);
  }
  if (!sdk_type) {
    sdk_type = awt_multicast_call(j);
  }
  if (!sdk_type) {
    sdk_type = border_factory(j);
  }
  if (!sdk_type) {
    sdk_type = xml_stax_call(j);
  }
  if (!sdk_type) {
    sdk_type = java_math_call(j);
  }
  if (!sdk_type) {
    sdk_type = xml_dom_cast(j);
  }
  if (!sdk_type) {
    sdk_type = affine_factory(j);
  }
  if (!sdk_type) {
    sdk_type = style_call(j);
  }
  if (!sdk_type) {
    sdk_type = bit_set_call(j);
  }
  if (!sdk_type) {
    sdk_type = hex_format_call(j);
  }
  if (!sdk_type) {
    sdk_type = java_text_call(j);
  }
  if (!sdk_type) {
    sdk_type = objects_call(j);
  }
  if (!sdk_type) {
    sdk_type = audio_field(j);
  }
  if (!sdk_type) {
    sdk_type = network_call(j);
  }
  if (!sdk_type) {
    sdk_type = charset_call(j);
  }
  if (!sdk_type) {
    sdk_type = management_call(j);
  }
  if (!sdk_type) {
    sdk_type = wrapper_call(j);
  }
  if (!sdk_type) {
    sdk_type = future_call(j);
  }
  if (!sdk_type) {
    sdk_type = factory_call(j);
  }
  if (!sdk_type) {
    sdk_type = fn_static(j);
  }
  if (!sdk_type) {
    sdk_type = archive_static(j);
  }
  if (!sdk_type) {
    sdk_type = xml_factory_call(j);
  }
  if (!sdk_type) {
    sdk_type = pipeline_call(j);
  }
  if (!sdk_type && token_is(&j->l, "javax")) {
    Lexer end;
    const char *method = sdk_call(j, "javax.sql.rowset.RowSetProvider", &end);
    if (method && !strcmp(method, "newFactory")) {
      while (j->l.token.start < end.token.start) {
        next(j);
      }
      expect(j, "(");
      expect(j, ")");
      j->rows = 1;
      write_word(j, "new $RowFactory()");
      sdk_type = "javax.sql.rowset.RowSetFactory";
    }
  }

  if (!sdk_type && j->l.token.kind == TOK_NAME &&
      (token_is(&j->l, "java") || lookup(j->declared_types, t.text))) {
    static const char *owners[] = {"java.io.InputStream", "java.io.Reader",
                                   "java.io.OutputStream", "java.io.Writer"};
    static const char *names[] = {"nullInputStream", "nullReader", "nullOutputStream",
                                  "nullWriter"};
    for (int i = 0; i < 4; i++) {
      Lexer look;
      const char *method = sdk_call(j, owners[i], &look);
      if (!method || strcmp(method, names[i])) {
        continue;
      }
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      expect(j, "(");
      expect(j, ")");
      if (i < 2) {
        j->inputs = 1;
      } else {
        j->redirect = 1;
      }
      write_word(j, format(j, "new %s('%s')", stream_type(owners[i]), method));
      sdk_type = owners[i];
      break;
    }
  }

  if (!sdk_type && (token_is(&j->l, "java") || token_is(&j->l, "ColorSpace"))) {
    Lexer look;
    const char *name = sdk_call(j, "java.awt.color.ColorSpace", &look);
    if (name && !strcmp(name, "getInstance")) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      enable_images(j);
      write_word(j, "$colorSpace");
      arguments(j);
      sdk_type = "java.awt.color.ColorSpace";
    }
  }
  if (!sdk_type && (token_is(&j->l, "java") || token_is(&j->l, "ColorModel"))) {
    Lexer look;
    const char *name = sdk_call(j, "java.awt.image.ColorModel", &look);
    if (name && !strcmp(name, "getRGBdefault")) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      enable_images(j);
      write_word(j, "$defaultColor");
      expect(j, "(");
      expect(j, ")");
      sdk_type = "java.awt.image.ColorModel";
    }
  }
  if (!sdk_type && (token_is(&j->l, "java") || token_is(&j->l, "Raster"))) {
    Lexer look;
    const char *name = sdk_call(j, "java.awt.image.Raster", &look);
    if (name &&
        (!strcmp(name, "createRaster") || !strcmp(name, "createWritableRaster") ||
         !strcmp(name, "createBandedRaster") ||
         !strcmp(name, "createInterleavedRaster") ||
         !strcmp(name, "createPackedRaster"))) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      enable_rasters(j);
      write_word(j, "$raster");
      argument_list(j, format(j, "'%s'", name));
      sdk_type = !strcmp(name, "createRaster") ? "java.awt.image.Raster"
                                               : "java.awt.image.WritableRaster";
    }
  }
  if (!sdk_type && (token_is(&j->l, "java") || token_is(&j->l, "DataBuffer"))) {
    Lexer look;
    const char *method = sdk_call(j, "java.awt.image.DataBuffer", &look);
    if (method && !strcmp(method, "getDataTypeSize")) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      enable_data_buffers(j);
      write_word(j, "$dataBits");
      arguments(j);
      sdk_type = "int";
    }
  }
  if (!sdk_type) {
    sdk_type = big_number_call(j);
  }
  if (!sdk_type) {
    sdk_type = sdk_constructor(j);
  }
  if (!sdk_type) {
    sdk_type = vector_call(j);
  }
  if (!sdk_type) {
    sdk_type = buffer_call(j);
  }
  if (!sdk_type) {
    sdk_type = calendar_call(j);
  }
  if (!sdk_type) {
    sdk_type = sdk_expression(j);
  }
  if (sdk_type) {
    kind = sdk_type;
  } else if (token_is(&j->l, "ServiceLoader") &&
             !lookup(j->declared_types, "ServiceLoader") && after(j, ".")) {
    service_loader(j);
  } else if (literal_ahead(j)) {
    reference(j, 1);
    const char *name = type(j);
    expect(j, ".");
    expect(j, "class");
    write_word(j, class_object(j, name));
    kind = "Class";
  } else if (token_is(&j->l, "Class") && !lookup(j->declared_types, "Class") &&
             after(j, ".")) {
    next(j);
    expect(j, ".");
    expect(j, "forName");
    write_word(j, "$forName");
    arguments(j);
    kind = "Class";
  } else if (token_is(&j->l, "(")) {
    Lexer look = j->l;
    lex_next(&look);
    if (token_is(&look, "javax") && !lookup(j->locals, "javax")) {
      Lexer path = look;
      const char *owner = path.token.text;
      lex_next(&path);
      while (token_take(&path, ".") && path.token.kind == TOK_NAME) {
        owner = format(j, "%s.%s", owner, path.token.text);
        lex_next(&path);
      }
      if (token_is(&path, ")") && !strcmp(owner, "javax.sql.rowset.BaseRowSet")) {
        while (j->l.token.start < path.token.start) {
          next(j);
        }
        expect(j, ")");
        size_t start = j->length;
        operation(j, 14);
        j->rows = 1;
        wrap(j, start,
             "((v:any)=>{if(v!==null&&!(v instanceof $CachedRows))throw new "
             "Error('ClassCastException');return v as $CachedRows;})(",
             ")");
        return owner;
      }
    }
    const char *cast = look.token.text;
    if (look.token.kind == TOK_NAME && !lookup(j->locals, cast) &&
        (lookup(j->declared_types, cast) || !strcmp(cast, "String") ||
         !strcmp(cast, "Object") || !strcmp(cast, "boolean") ||
         (!strcmp(cast, "CharSequence") && !lookup(j->declared_types, cast)))) {
      lex_next(&look);
      if (token_is(&look, ")") || token_is(&look, "<")) {
        next(j);
        cast = type(j);
        expect(j, ")");
        size_t start = j->length;
        operation(j, 14);
        const char *prefix =
            format(j,
                   "((value: unknown) => { if (value !== null && !(%s)) throw new "
                   "Error('ClassCastException'); return value as %s; })(",
                   type_test(j, cast), mapped_type(j, cast));
        wrap(j, start, prefix, ")");
        return cast;
      }
    }
    if (look.token.kind == TOK_NAME &&
        (integral(cast) || !strcmp(cast, "float") || !strcmp(cast, "double"))) {
      next(j);
      next(j);
      expect(j, ")");
      size_t start = j->length;
      int in_range;
      const char *from = operation_with_range(j, 14, &in_range);
      /* For validated readings the ordinary integer conversion already
       * truncates toward zero and maps NaN to zero. Only an out-of-range
       * value needs the saturating floating-point conversion first. */
      convert(j, start, cast, in_range && integral(cast) ? "int" : from);
      return cast;
    }
    next(j);
    write_word(j, "(");
    kind = operation(j, 2);
    expect(j, ")");
    write_word(j, ")");
  } else if (token_is(&j->l, "-") || token_is(&j->l, "+") || token_is(&j->l, "!") ||
             token_is(&j->l, "~") || token_is(&j->l, "++") || token_is(&j->l, "--")) {
    size_t start = j->length;
    write_word(j, t.text);
    next(j);
    kind = operation(j, 14);
    if (!strcmp(t.text, "-") && integral(kind)) {
      wrap(j, start, "((", ") | 0)");
      return "int";
    }
    return !strcmp(t.text, "!") ? "boolean" : kind;
  } else if (take(j, "switch")) {
    write_word(j, "(() => {");
    switch_body(j, 1);
    write_word(j, "})()");
  } else if (token_is(&j->l, "new") && (throwable = throwable_constructor(j))) {
    construct_throwable(j, throwable);
    kind = throwable->name;
  } else if (take(j, "new")) {
    qualify(j);
    reference(j, 1);
    const char *name = parameterized(j, identifier(j), 0);
    if ((!strcmp(name, "PrintStream") || !strcmp(name, "ByteArrayOutputStream")) &&
        !lookup(j->declared_types, name)) {
      j->redirect = 1;
      write_word(j, "new $JavaOutput");
      argument_list(j, format(j, "'%s'", name));
      kind = format(j, "java.io.%s", name);
    } else if (!strcmp(name, "Thread") && !lookup(j->declared_types, name) &&
               take(j, "(")) {
      j->threads = 1;
      expect(j, "(");
      expect(j, ")");
      expect(j, "->");
      int worker = j->worker;
      j->worker = 1;
      write_word(j, "new $JavaThread((function* ()");
      if (token_is(&j->l, "{")) {
        block(j);
      } else {
        write_word(j, "{");
        expression(j, NULL);
        write_word(j, "; }");
      }
      write_word(j, ")())");
      j->worker = worker;
      expect(j, ")");
      kind = "Thread";
    } else if (take(j, "[")) {
      kind = format(j, "%s[]", name);
      if (take(j, "]")) {
        while (take(j, "[")) {
          expect(j, "]");
          name = kind;
          kind = format(j, "%s[]", name);
        }
        array_initializer(j, name);
      } else {
        if (reified_array(j, name)) {
          write_word(j, format(j, "$javaArray(%s,", class_object(j, kind)));
        }
        write_word(
            j, format(j,
                      "((length: number) => { if (length < 0) throw new "
                      "Error('NegativeArraySizeException'); const result: %s[] = []; "
                      "result.length = length; return result.fill(%s); })(",
                      mapped_type(j, name),
                      !strcmp(initial(name), "null") ? "null as any" : initial(name)));
        expression(j, "int");
        expect(j, "]");
        write_word(j, ")");
        if (reified_array(j, name)) {
          write_word(j, ")");
        }
      }
    } else {
      Name *created = lookup(j->declared_types, name);
      size_t args = j->length;
      int arity = argument_list(j, created && created->outer ? "this" : NULL);
      if (take(j, "{")) {
        // An anonymous constructor forwards the evaluated argument list to
        // the superclass. Its lexical environment captures surrounding locals.
        const char *arguments_text =
            source_text(j->l.source->arena, j->buffer + args, j->length - args);
        j->length = args;
        write_word(j, "new (");
        class_declaration(j, NULL, 1, name, arity);
        write_word(j, ")");
        write_word(j, arguments_text);
      } else {
        const char *ctor =
            !strcmp(name, "RuntimeException") || !strcmp(name, "Exception") ? "Error"
                                                                            : name;
        wrap(j, args, format(j, "new %s", ctor), "");
        if (created && created->lazy) {
          wrap(j, args, format(j, "(() => { %s.$initialize(); return ", ctor),
               "; })()");
        }
      }
      if (j->finalization && created) {
        wrap(j, args, "$register(", ")");
      }
      if (!strcmp(name, "WeakReference") && !created) {
        j->weak_refs = 1;
      }
      kind = name;
    }
  } else if (token_is(&j->l, "Thread") && !lookup(j->declared_types, "Thread") &&
             !lookup(j->locals, "Thread")) {
    next(j);
    expect(j, ".");
    if (take(j, "holdsLock")) {
      j->monitors = 1;
      write_word(j, "$holdsLock");
      arguments(j);
      kind = "boolean";
    } else {
      j->threads = 1;
      if (take(j, "currentThread")) {
        expect(j, "(");
        expect(j, ")");
        write_word(j, "$current");
        kind = "Thread";
      } else if (take(j, "interrupted")) {
        write_word(j, "$interrupted");
        arguments(j);
        kind = "boolean";
      } else if (take(j, "yield")) {
        expect(j, "(");
        expect(j, ")");
        write_word(j, j->worker ? "yield" : "$schedule(false)");
        kind = "void";
      } else if (take(j, "sleep")) {
        expect(j, "(");
        if (j->l.token.kind != TOK_NUMBER || strcmp(j->l.token.text, "0")) {
          error(j, "only zero-duration sleeps are supported");
        }
        next(j);
        expect(j, ")");
        write_word(j, j->worker ? "{ $checkInterrupt(); yield; }"
                                : "{ $checkInterrupt(); $schedule(false); }");
        kind = "void";
      } else {
        error(j, "unsupported Thread method");
      }
    }
  } else if (take(j, "System")) {
    expect(j, ".");
    if (take(j, "gc")) {
      collect_garbage(j);
    } else if (take(j, "runFinalization")) {
      write_word(j, "$runFinalization");
      arguments(j);
    } else if (take(j, "setOut")) {
      j->redirect = 1;
      write_word(j, "$setOut");
      arguments(j);
    } else {
      expect(j, "out");
      if (!j->redirect && take(j, ".")) {
        expect(j, "println");
        write_word(j, "$println(");
        expect(j, "(");
        if (!token_is(&j->l, ")")) {
          size_t start = j->length;
          const char *printed = operation(j, 2);
          if (!strcmp(printed, "char")) {
            wrap(j, start, "String.fromCharCode(", ")");
          } else if (!strcmp(printed, "double") || !strcmp(printed, "float")) {
            j->builders = 1;
            wrap(j, start, "$builderDecimal(", ")");
          } else if (j->vectors) {
            wrap(j, start, "$vectorPrint(", ")");
          }
        }
        expect(j, ")");
        write_word(j, ")");
      } else {
        j->redirect = 1;
        write_word(j, "$out");
        kind = "PrintStream";
      }
    }
  } else if (t.kind == TOK_NUMBER) {
    kind = number_literal(j, t);
  } else if (t.kind == TOK_STRING) {
    if (j->l.source->text[t.start] == '\'') {
      character(j, t);
      kind = "char";
    } else {
      if (t.end - t.start >= 6 && !memcmp(j->l.source->text + t.start, "\"\"\"", 3)) {
        text_block(j, t);
      } else {
        append(j, j->l.source->text + t.start, t.end - t.start);
      }
      kind = "String";
    }
    next(j);
  } else if (t.kind == TOK_NAME) {
    Name *n = lookup(j->locals, t.text);
    if (!n && (n = lookup(j->members, t.text))) {
      write_word(j, n->is_static ? static_owner(j) : "this");
      write_word(j, ".");
    }
    if (!n && j->descriptor->outer &&
        (n = lookup(j->descriptor->outer->members, t.text))) {
      write_word(j, n->is_static ? j->descriptor->outer->name : "this.$outer");
      write_word(j, ".");
    }
    if (n) {
      kind = n->type;
      nullable_array = n->nullable_array;
    } else if (token_is(&j->l, "true") || token_is(&j->l, "false")) {
      kind = "boolean";
    } else if (token_is(&j->l, "this") || token_is(&j->l, j->owner)) {
      kind = j->owner;
    } else if ((n = lookup(j->static_imports, t.text))) {
      write_word(j, imported_type(j, n->type));
      write_word(j, ".");
      n = NULL;
    } else if (after(j, ".")) {
      reference(j, 1);
      kind = t.text;
    }
    const char *name = identifier(j);
    if (n && n->overload) {
      kind = overloaded_call(j, n);
    } else {
      Name *owner = !n ? lookup(j->declared_types, name) : NULL;
      type_qualifier = owner && token_is(&j->l, ".");
      if (owner && owner->lazy && owner != j->descriptor && token_is(&j->l, ".")) {
        Lexer look = j->l;
        lex_next(&look);
        Name *m = lookup(owner->members, look.token.text);
        write_word(j, m && m->is_final && !m->is_method
                          ? name
                          : format(j, "(() => { %s.$initialize(); return %s; })()",
                                   name, name));
      } else if (owner && owner->is_interface && token_is(&j->l, ".")) {
        write_word(j, format(j, "$static$%s", name));
      } else {
        write_word(j, n && n->base && !token_is(&j->l, "(") ? n->base
                      : owner                               ? imported_type(j, name)
                                                            : name);
      }
    }
  } else {
    error(j, "expected an expression");
  }
  /* Array references may be null at a Java call boundary. Dereferencing
   * one checks the receiver at the access, never when passing the value. */
  if (nullable_array && (token_is(&j->l, "[") || token_is(&j->l, "."))) {
    write_word(j, "!");
  }
  /* A listener can receive null. Preserve it through forwarding and only
   * dereference the event on an actual member access. */
  if (kind && token_is(&j->l, ".") && strlen(kind) >= 5 &&
      !strcmp(kind + strlen(kind) - 5, "Event")) {
    Name *import = lookup(j->declared_types, kind);
    if (awt_callback_type(import ? import->type : kind)) {
      write_word(j, "!");
    }
  }
  if (kind && j->source_visitors && token_is(&j->l, ".") && source_node_type(kind)) {
    write_word(j, "!");
  }
  const HealthUnit *reading = NULL;
  for (;;) {
    const HealthUnit *previous_reading = reading;
    reading = NULL;
    if (token_is(&j->l, "(")) {
      arguments(j);
    } else if (take(j, "[")) {
      write_word(j, "[");
      int local_array = t.kind == TOK_NAME && lookup(j->locals, t.text) &&
                        strchr(kind, '[') &&
                        !strcmp(lookup(j->locals, t.text)->type, kind);
      if (local_array) {
        write_word(
            j,
            "((length: number, index: number) => { if (index < 0 || index >= length) "
            "throw new Error(\"Array index out of bounds\"); return index; })(");
        write_word(j, t.text);
        write_word(j, nullable_array ? "!.length," : ".length,");
      }
      expression(j, "int");
      if (local_array) {
        write_word(j, ")");
      }
      expect(j, "]");
      write_word(j, "]");
      kind = strchr(kind, '[') ? source_text(j->l.source->arena, kind, strlen(kind) - 2)
                               : "";
    } else if (take(j, ".")) {
      const char *name = identifier(j);
      /* A module export reached through a type name is not an Object method.
       * Subsequent members operate on the value returned by that export. */
      int instance = !type_qualifier;
      type_qualifier = 0;
      if (instance &&
          (!strcmp(kind, "java.lang.TypeNotPresentException") ||
           !strcmp(kind, "TypeNotPresentException")) &&
          !strcmp(name, "typeName") && token_is(&j->l, "(")) {
        write_word(j, ".missingType");
        arguments(j);
        kind = "String";
        continue;
      }
      if (instance && j->util_errors && util_error_arity(kind) >= 0 &&
          !strcmp(name, "getConversion") && token_is(&j->l, "(")) {
        write_word(j, ".getConversion");
        arguments(j);
        kind = !strcmp(kind, "java.util.UnknownFormatConversionException") ? "String"
                                                                           : "char";
        continue;
      }
      if (instance && j->amounts && java_profile() != JAVA_JDK) {
        Name *ref = lookup(j->android_types, kind);
        if (ref && !strcmp(ref->type, "java.time.Duration")) {
          write_word(j, "!");
        }
      }
      if (instance && j->scan) {
        Name *ref = lookup(j->android_types, kind);
        if (ref && !strcmp(ref->type, "java.util.regex.Matcher")) {
          write_word(j, "!");
        }
      }
      if (instance && (j->exercises || j->health_samples) && token_is(&j->l, "(")) {
        Name *binding = lookup(j->declared_types, kind);
        const char *owner = binding ? binding->type : kind;
        int exercise = exercise_kind(owner);
        const HealthSample *sample = health_sample(owner);
        const char *result = sample     ? health_sample_getter(j, sample, name)
                             : exercise ? exercise_member(j, exercise, name)
                                        : NULL;
        if (result) {
          /* Sample constructors bound the reading, including its unit
           * value. A standalone unit or a route altitude is unrestricted. */
          if (sample && !strcmp(name, sample->getter)) {
            *bounded = sample->signature[0] == 'D';
            if (sample->unit) {
              reading = health_unit(j, result);
            }
          } else if ((exercise == LOCATION && (!strcmp(name, "getLatitude") ||
                                               !strcmp(name, "getLongitude"))) ||
                     (exercise == SEGMENT &&
                      !strcmp(name, "getRateOfPerceivedExertion"))) {
            *bounded = 1;
          }
          kind = result;
          continue;
        }
      }
      if (instance && j->speech && token_is(&j->l, "(")) {
        Name *binding = lookup(j->declared_types, kind);
        const char *owner = binding ? binding->type : kind;
        int speech = speech_kind(owner);
        const char *result = speech ? speech_member(j, speech, owner, name) : NULL;
        if (result) {
          kind = result;
          continue;
        }
      }
      if (instance && j->style_spans && token_is(&j->l, "(")) {
        const StyleSpan *style = style_span(j, kind);
        if (style) {
          const char *result = style_member(j, style, name);
          if (result) {
            kind = result;
            continue;
          }
        }
      }
      if (instance && j->spans && token_is(&j->l, "(")) {
        Name *declared = reified_declaration(j, kind);
        int span = span_kind(declared ? declared->type : kind);
        if (span == SPAN_MUTABLE || span == SPAN_IMMUTABLE) {
          const char *result = span_instance(j, span, name);
          if (result) {
            kind = result;
            continue;
          }
        }
      }
      if (instance && (j->text_utils & TEXT_SPLITTER) && token_is(&j->l, "(")) {
        Name *declared = lookup(j->declared_types, kind);
        if (splitter_type(declared ? declared->type : kind) ||
            sdk_string_iterator(j, kind)) {
          write_word(j, format(j, ".%s", name));
          arguments(j);
          kind = !strcmp(name, "next")       ? "String"
                 : !strcmp(name, "iterator") ? simple_splitter
                 : !strcmp(name, "hasNext")  ? "boolean"
                                             : "void";
          continue;
        }
      }
      if (instance && j->half && half_owner(j, kind) && token_is(&j->l, "(")) {
        const char *result = half_member(j, name);
        if (result) {
          kind = result;
          continue;
        }
      }
      if (instance && j->graphics) {
        int graphics = graphics_kind(j, kind);
        if (graphics) {
          write_word(j, "!");
        }
        const char *result = graphics ? graphics_member(j, graphics, name) : NULL;
        if (result) {
          kind = result;
          continue;
        }
      }
      if (instance && j->health_goals && token_is(&j->l, "(")) {
        Name *declared = lookup(j->declared_types, kind);
        const ExerciseGoal *goal = exercise_goal(declared ? declared->type : kind);
        const char *result = goal ? goal_getter(j, goal, name) : NULL;
        if (result) {
          kind = result;
          continue;
        }
      }
      if (instance && j->health_units && token_is(&j->l, "(")) {
        const HealthUnit *unit = health_unit(j, kind);
        const char *result = unit ? health_method(j, unit, name) : NULL;
        if (result) {
          *bounded = unit == previous_reading && !strcmp(name, unit->getter);
          kind = result;
          continue;
        }
      }
      if (instance && j->sparse && token_is(&j->l, "(")) {
        const SparseArrayType *array = sparse_array(j, kind);
        const char *result = array ? sparse_member(j, array, kind, name) : NULL;
        if (result) {
          kind = result;
          continue;
        }
      }
      if (instance && j->rs_packer && rs_packer(j, kind) && token_is(&j->l, "(")) {
        const char *result = rs_packer_member(j, name);
        if (result) {
          kind = result;
          continue;
        }
      }
      if (instance && j->rs_matrices && token_is(&j->l, "(")) {
        int matrix = rs_matrix(j, kind);
        const char *result = matrix ? rs_matrix_member(j, matrix, name) : NULL;
        if (result) {
          kind = result;
          continue;
        }
      }
      if (instance && j->rs_vectors) {
        const char *component = rs_component_type(j, kind, name);
        if (component) {
          write_word(j, format(j, ".%s", name));
          kind = component;
          continue;
        }
      }
      if (!strcmp(kind, "$caught") && !strcmp(name, "getMessage") && take(j, "(")) {
        expect(j, ")");
        wrap(j, primary_start, "(", " as Error).message");
        kind = "String";
        continue;
      }
      if (instance && j->hex_format && !strcmp(kind, "java.util.HexFormat") &&
          token_is(&j->l, "(")) {
        kind = hex_format_method(j, name);
        continue;
      }
      if (instance && j->futures && future_type(kind) && token_is(&j->l, "(")) {
        kind = future_method(j, kind, name);
        continue;
      }
      if (instance && j->functions && function_type(kind) && token_is(&j->l, "(")) {
        const JavaFn *fn = function_type(kind);
        if (!strcmp(name, "andThen") && !strcmp(fn->method, "accept")) {
          name = "chainConsumer";
        }
        write_word(j, format(j, ".%s", name));
        arguments(j);
        if (!strcmp(name, fn->method)) {
          kind = fn_arg(j, kind, fn->result);
        }
        continue;
      }
      if (instance && j->maps && token_is(&j->l, "(") &&
          (!strcmp(kind, "java.util.concurrent.ConcurrentHashMap") ||
           !strcmp(kind, "java.util.concurrent.ConcurrentHashMap<string,string>"))) {
        const char *result = concurrent_bulk_method(j, name);
        if (result) {
          kind = result;
          continue;
        }
      }
      if (instance && j->maps && !strcmp(name, "spliterator") &&
          !strncmp(kind, "java.util.", 10) && token_is(&j->l, "(")) {
        const char *storage = collection_type(kind);
        if (storage && !strcmp(storage, "$StringSet")) {
          expect(j, "(");
          expect(j, ")");
          j->pipelines = 1;
          wrap(j, primary_start, "$setSplit(", ")");
          kind = "$SplitCursor";
          continue;
        }
      }
      if (instance && j->pipelines && pipeline_kind(kind) && token_is(&j->l, "(")) {
        kind = pipeline_method(j, kind, name);
        continue;
      }
      if (instance && !strcmp(kind, "$jdkLocale") && token_is(&j->l, "(")) {
        j->locales = 1;
      }
      if (instance && !strcmp(name, "getClass") && take(j, "(")) {
        expect(j, ")");
        class_object(j, "String");
        wrap(j, primary_start, "$getClass(", ")");
        kind = "Class";
        continue;
      }
      if (instance && (!strcmp(kind, "Class") || !strncmp(kind, "Class<", 6)) &&
          !strcmp(name, "getName") && take(j, "(")) {
        expect(j, ")");
        write_word(j, ".getName()");
        kind = "String";
        continue;
      }
      if (!strcmp(name, "this") && j->descriptor->outer &&
          !strcmp(kind, j->descriptor->outer->name)) {
        j->length = primary_start;
        write_word(j, "this.$outer");
        continue;
      }
      if (!strcmp(name, "new")) {
        Name *enclosing = lookup(j->declared_types, kind);
        const char *simple = identifier(j);
        Name *part = enclosing ? lookup(enclosing->nested, simple) : NULL;
        if (!part || part->is_static) {
          error(j, "expected an inner class");
        }
        kind = part->type;
        wrap(j, primary_start, format(j, "new %s(", kind), "");
        expect(j, "(");
        if (!token_is(&j->l, ")")) {
          do {
            write_word(j, ",");
            expression(j, NULL);
          } while (take(j, ","));
        }
        expect(j, ")");
        write_word(j, ")");
        continue;
      }
      if (instance && !strcmp(name, "wait") && take(j, "(")) {
        expect(j, ")");
        j->threads = 1;
        wrap(j, primary_start, "{ $suspend(",
             j->worker ? "); yield; $resume(); }" : "); $resume(); }");
        kind = "void";
        continue;
      }
      if (instance && (!strcmp(name, "notify") || !strcmp(name, "notifyAll")) &&
          after(j, ")") && take(j, "(")) {
        expect(j, ")");
        j->monitors = 1;
        wrap(j, primary_start, "$notify(",
             !strcmp(name, "notifyAll") ? ",true)" : ",false)");
        kind = "void";
        continue;
      }
      if ((!strcmp(kind, "$jdkBoxFloat") || !strcmp(kind, "$jdkBoxInt")) &&
          (!strcmp(name, "floatValue") || !strcmp(name, "intValue") ||
           !strcmp(name, "doubleValue")) &&
          take(j, "(")) {
        expect(j, ")");
        write_word(j, format(j, ".%s()", name));
        kind = !strcmp(name, "floatValue") ? "float"
               : !strcmp(name, "intValue") ? "int"
                                           : "double";
        continue;
      }
      if (instance && token_is(&j->l, "(") &&
          (xml_transform_string_method(kind, name) ||
           (logging_type(kind) &&
            (!strcmp(name, "getHead") || !strcmp(name, "getTail") ||
             !strcmp(name, "format") || !strcmp(name, "formatMessage") ||
             !strcmp(name, "getMessage") || !strcmp(name, "getName"))))) {
        write_word(j, format(j, ".%s", name));
        arguments(j);
        kind = "String";
        continue;
      }
      /* LayoutManager2 alignment returns float. Preserve it for binary
       * numeric promotion even when the receiver was declared using var. */
      if (instance && token_is(&j->l, "(") &&
          (!strcmp(kind, "javax.swing.BoxLayout") ||
           !strcmp(kind, "javax.swing.OverlayLayout") ||
           !strcmp(kind, "java.awt.LayoutManager2")) &&
          (!strcmp(name, "getLayoutAlignmentX") ||
           !strcmp(name, "getLayoutAlignmentY"))) {
        write_word(j, format(j, ".%s", name));
        arguments(j);
        kind = "float";
        continue;
      }
      if (instance && token_is(&j->l, "(") && image_param_type(kind) &&
          (!strcmp(name, "getCompressionTypes") ||
           !strcmp(name, "getCompressionQualityDescriptions"))) {
        write_word(j, format(j, ".%s", name));
        arguments(j);
        kind = "String[]";
        continue;
      }
      if (instance && image_stream_type(kind) && !strcmp(name, "readFully") &&
          take(j, "(")) {
        write_word(j, ".readFully(");
        const char *array = operation(j, 2);
        if (take(j, ",")) {
          write_word(j, ",");
          expression(j, "int");
          expect(j, ",");
          write_word(j, ",");
          expression(j, "int");
          const char *types[] = {"byte[]", "char[]",  "short[]",  "int[]",
                                 "long[]", "float[]", "double[]", NULL};
          int k = 0;
          while (types[k] && strcmp(types[k], array)) {
            k++;
          }
          if (!types[k]) {
            error(j, "expected primitive array for ImageIO readFully");
          }
          write_word(j, format(j, ",%d", k));
        } else if (strcmp(array, "byte[]")) {
          error(j, "expected byte array for ImageIO readFully");
        }
        expect(j, ")");
        write_word(j, ")");
        kind = "void";
        continue;
      }
      if (instance && (stream_type(kind) || image_stream_type(kind)) &&
          (!strcmp(name, "toString") || !strcmp(name, "readUTF") ||
           !strcmp(name, "readLine")) &&
          token_is(&j->l, "(")) {
        write_word(j, format(j, ".%s", name));
        arguments(j);
        kind = "String";
        continue;
      }
      if (instance && stream_type(kind) &&
          (!strcmp(name, "print") || !strcmp(name, "println")) &&
          token_is(&j->l, "(")) {
        kind = builder_method(j, kind, name);
        continue;
      }
      if (instance && builder_type(j, kind) && token_is(&j->l, "(")) {
        kind = builder_method(j, kind, name);
        continue;
      }
      /* Java String and CharSequence expose UTF-16 units. The shared string
       * core supplies storage; these bounds and dispatch rules are Java's. */
      int string = !strcmp(kind, "String") && !lookup(j->declared_types, kind);
      int sequence = !strcmp(kind, "CharSequence") && !lookup(j->declared_types, kind);
      if (instance && (string || sequence) && token_is(&j->l, "(")) {
        const char *result = java_text_method(j, primary_start, name, sequence);
        if (result) {
          kind = result;
          continue;
        }
      }
      if (instance && (string || sequence) && !strcmp(name, "length") && take(j, "(")) {
        expect(j, ")");
        if (sequence) {
          wrap(j, primary_start,
               "((value: $JavaCharSequence) => typeof value === 'string' ? "
               "value.length : value.length())(",
               ")");
          j->char_sequences = 1;
        } else {
          write_word(j, ".length");
        }
        kind = "int";
        continue;
      }
      if (instance && (string || sequence) && !strcmp(name, "charAt") && take(j, "(")) {
        wrap(j, primary_start,
             sequence ? "((value: $JavaCharSequence, index: number) => { "
                        "if (typeof value !== 'string') return value.charAt(index); "
                        "if (index < 0 || index >= value.length) throw new "
                        "Error('StringIndexOutOfBoundsException'); "
                        "return value.charCodeAt(index); })("
                      : "((value: string, index: number) => { "
                        "if (index < 0 || index >= value.length) throw new "
                        "Error('StringIndexOutOfBoundsException'); "
                        "return value.charCodeAt(index); })(",
             "");
        write_word(j, ",");
        expression(j, "int");
        expect(j, ")");
        write_word(j, ")");
        if (sequence) {
          j->char_sequences = 1;
        }
        kind = "char";
        continue;
      }
      if (instance && (string || sequence) && !strcmp(name, "toString") &&
          take(j, "(")) {
        expect(j, ")");
        wrap(j, primary_start,
             "((value: $JavaCharSequence) => typeof value === 'string' ? "
             "value : value.toString())(",
             ")");
        j->char_sequences = 1;
        kind = "String";
        continue;
      }
      if (instance && (string || sequence) && !strcmp(name, "subSequence") &&
          take(j, "(")) {
        wrap(j, primary_start,
             "((value: $JavaCharSequence, start: number, end: number): "
             "$JavaCharSequence => { "
             "if (typeof value !== 'string') return value.subSequence(start, end); "
             "if (start < 0 || end < start || end > value.length) throw new "
             "Error('StringIndexOutOfBoundsException'); "
             "return value.substring(start, end); })(",
             "");
        write_word(j, ",");
        expression(j, "int");
        expect(j, ",");
        write_word(j, ",");
        expression(j, "int");
        expect(j, ")");
        write_word(j, ")");
        j->char_sequences = 1;
        kind = "CharSequence";
        continue;
      }
      Name *owner = reified_declaration(j, kind);
      if (j->descriptor && j->descriptor->synth_painter && !strcmp(kind, "super")) {
        owner = lookup(j->declared_types, j->descriptor->base);
      }
      Name *field = !strcmp(kind, j->owner) ? lookup(j->members, name)
                    : owner                 ? lookup(owner->members, name)
                                            : NULL;
      kind = !strcmp(kind, "$Lanes") && instance && !strcmp(name, "toDoubleArray") &&
                     token_is(&j->l, "(")
                 ? "double[]"
             : field                                        ? field->type
             : strchr(kind, '[') && !strcmp(name, "length") ? "int"
                                                            : "";
      write_word(j, ".");
      if (field && field->overload) {
        kind = overloaded_call(j, field);
      } else {
        write_word(j,
                   field && field->base && !token_is(&j->l, "(") ? field->base : name);
      }
    } else {
      if (token_is(&j->l, "++") || token_is(&j->l, "--")) {
        write_word(j, j->l.token.text);
        next(j);
      }
      return kind;
    }
  }
}

/* Source classes are constructed as ZX records. A qualified marker is
 * inherited with the base record and cannot collide with a Java identifier.
 * The tested expression must run exactly once, including for null. */
static const char *class_marker(Java *j, const char *name, int declaration) {
  Name *import = declaration ? NULL : reified_declaration(j, name);
  const char *package = awt_callback_type(name) ? NULL : j->package;
  if (import && import->type) {
    package = NULL;
    name = import->type;
  }
  size_t length = strlen(name) + (package ? strlen(package) : 0) + 20;
  char *marker = source_alloc(j->l.source->arena, length);
  snprintf(marker, length, "\"[[java:%s%s%s]]\"", package ? package : "",
           package ? "." : "", name);
  return marker;
}

/* Use the common parser's precedence. Java promotes narrow integer operands
 * to int and rounds a numeric result before its enclosing operation. */
/* The shared type syntax has already normalized String and boxed Integer.
 * Substitute the actual argument of a single-parameter source declaration. */
static const char *substitute(Java *j, Name *descriptor, const char *target,
                              const char *parameter) {
  if (!parameter || !descriptor->parameters || descriptor->parameters->next ||
      strcmp(parameter, descriptor->parameters->name)) {
    return parameter;
  }
  const char *open = strchr(target, '<');
  if (!open) {
    return descriptor->parameters->type ? descriptor->parameters->type : "Object";
  }
  const char *actual =
      source_text(j->l.source->arena, open + 1, strcspn(open + 1, ">"));
  return !strcmp(actual, "string")   ? "String"
         : !strcmp(actual, "Number") ? "Integer"
                                     : actual;
}

static Name *functional_method(Java *j, const char *target) {
  const JavaFn *fn = function_type(target);
  if (fn) {
    return fn_descriptor(j, target, fn);
  }
  const char *raw = source_text(j->l.source->arena, target, strcspn(target, "<"));
  Name *descriptor = lookup(j->declared_types, raw);
  if (!descriptor || !descriptor->functional) {
    return NULL;
  }
  Name *method = source_alloc(j->l.source->arena, sizeof *method);
  *method = *descriptor->functional;
  method->parameter = substitute(j, descriptor, target, method->parameter);
  Name **tail = &method->arguments;
  for (Name *arg = descriptor->functional->arguments; arg; arg = arg->next) {
    Name *copy = source_alloc(j->l.source->arena, sizeof *copy);
    *copy = *arg;
    copy->type = substitute(j, descriptor, target, arg->type);
    copy->next = NULL;
    *tail = copy;
    tail = &copy->next;
  }
  method->type = substitute(j, descriptor, target, method->type);
  method->thrown = substitute(j, descriptor, target, method->thrown);
  return method;
}

static const char *record_pattern(Java *j, const char *left, const char *tested,
                                  const char *test) {
  Name *record = lookup(j->declared_types, tested);
  if (!record || !record->is_record) {
    error(j, "expected a record pattern");
  }
  const char *target =
      !strncmp(left, tested, strlen(tested)) && left[strlen(tested)] == '<' ? left
                                                                            : tested;
  const char *prefix = format(
      j, "((value: unknown) => { if (!(%s)) return false; const record = value as %s;",
      test, mapped_type(j, target));
  for (Name *c = record->components; c; c = c->next) {
    expect(j, "var");
    const char *binding = identifier(j);
    const char *kind = substitute(j, record, target, c->type);
    declare(j, &j->patterns, binding, kind, 0);
    declare(j, &j->locals, binding, kind, 0);
    prefix = format(j, "%s %s = record.%s();", prefix, binding, c->name);
    if (c->next) {
      expect(j, ",");
    }
  }
  expect(j, ")");
  return format(j, "%s return true; })(", prefix);
}

static const char *operation_with_range(Java *j, int minimum, int *bounded) {
  if (++j->depth > 160) {
    error(j, "expression nesting too deep");
  }
  size_t start = j->length;
  Name *array = NULL;
  if (j->l.token.kind == TOK_NAME && after(j, "[")) {
    array = lookup(j->locals, j->l.token.text);
  }
  const char *left = operand(j, bounded);
  int checked = array && strchr(array->type, '[') && token_is(&j->l, "=") &&
                !strcmp(j->last.text, "]") && !integral(left) && strcmp(left, "long") &&
                strcmp(left, "double") && strcmp(left, "float") &&
                strcmp(left, "boolean");
  for (;;) {
    const char *op = j->l.token.text;
    int level = j->l.token.kind == TOK_OPERATOR || token_is(&j->l, "instanceof")
                    ? parse_precedence(op)
                    : 0;
    if (level < minimum) {
      break;
    }
    *bounded = 0;
    if (take(j, "instanceof")) {
      const char *tested = type(j);
      const char *test = type_test(j, tested);
      const char *prefix = format(j, "((value: unknown) => %s)(", test);
      if (take(j, "(")) {
        prefix = record_pattern(j, left, tested, test);
      } else if (j->l.token.kind == TOK_NAME) {
        const char *binding = identifier(j);
        declare(j, &j->patterns, binding, tested, 0);
        declare(j, &j->locals, binding, tested, 0);
        prefix = format(j,
                        "((value: unknown) => { if (!(%s)) return false; %s = value as "
                        "%s; return true; })(",
                        test, binding, mapped_type(j, tested));
      }
      wrap(j, start, prefix, ")");
      left = "boolean";
      continue;
    }
    if (take(j, "?")) {
      write_word(j, "?");
      const char *yes = operation(j, 2);
      expect(j, ":");
      write_word(j, ":");
      const char *no = operation(j, 3);
      left = !strcmp(yes, no) ? yes : "";
      continue;
    }
    size_t operator_at = j->length;
    write_word(j, !strcmp(op, "==") ? "===" : !strcmp(op, "!=") ? "!==" : op);
    next(j);
    size_t rhs = j->length;
    size_t rhs_token = j->l.token.start;
    int nonzero_literal = j->l.token.kind == TOK_NUMBER && j->l.token.number > 0 &&
                          j->l.token.number <= 2147483647;
    const char *right;
    if (checked && token_is(&j->l, "null") &&
        (after(j, ";") || after(j, ")") || after(j, ","))) {
      /* A null store has the same component type as a null initializer. */
      default_value(j, left);
      next(j);
      right = left;
    } else {
      right = operation(j, level == 2 ? level : level + 1);
    }
    if (level == 2) {
      if (!strcmp(op, "=")) {
        convert(j, rhs, left, right);
        if (checked) {
          class_object(j, array->type);
          wrap(j, rhs, format(j, "$checkedStore(%s,", array->name), ")");
        }
      }
    } else if (level == 4 || level == 5 || level == 9 || level == 10) {
      left = "boolean";
    } else if (level >= 6 && level <= 8 && !strcmp(left, "boolean") &&
               !strcmp(right, "boolean")) {
      /* Eager boolean operators must evaluate both operands, in order. */
      wrap(j, rhs, "Number(", ")");
      j->buffer[operator_at] = ')';
      j->buffer[operator_at + 1] = *op;
      wrap(j, start, "((Number(", ") !== 0)");
    } else if (level == 11 || (integral(left) && integral(right))) {
      if ((!strcmp(op, "/") || !strcmp(op, "%")) &&
          !(nonzero_literal && j->last.start == rhs_token)) {
        wrap(j, rhs,
             "((divisor: number) => { if (divisor === 0) throw new "
             "Error('ArithmeticException'); return divisor; })(",
             ")");
      }
      if (!strcmp(op, "*")) {
        j->buffer[operator_at] = ',';
        j->numeric |= 4;
        wrap(j, start, "$javaMul32(", ")");
      } else if (level >= 12 || !strcmp(op, ">>>")) {
        wrap(j, start, "((", ") | 0)");
      }
      left = "int";
    } else if (!strcmp(op, "+") &&
               (!strcmp(left, "String") || !strcmp(right, "String"))) {
      if (!strcmp(right, "double") || !strcmp(right, "float")) {
        j->builders = 1;
        wrap(j, rhs, "$builderDecimal(", ")");
      } else if (!strcmp(left, "double") || !strcmp(left, "float")) {
        j->builders = 1;
        wrap(j, operator_at, ")", "");
        wrap(j, start, "$builderDecimal(", "");
      }
      left = "String";
    } else if ((!strcmp(op, "+") || !strcmp(op, "-")) &&
               ((!strcmp(left, "long") &&
                 (integral(right) || !strcmp(right, "long"))) ||
                (integral(left) && !strcmp(right, "long")))) {
      /* Retain binary numeric promotion for overloaded calls such as addI64. */
      left = "long";
    } else if (*left && *right &&
               (!strcmp(left, "double") || !strcmp(right, "double"))) {
      left = "double";
    } else if (*left && *right && (!strcmp(left, "float") || !strcmp(right, "float"))) {
      j->numeric |= 1;
      wrap(j, start, "$javaF32(", ")");
      left = "float";
    } else {
      left = "";
    }
  }
  j->depth--;
  return left;
}

static void expression(Java *j, const char *target) {
  Lexer look = j->l;
  int parenthesized = token_take(&look, "(");
  if (parenthesized) {
    unsigned depth = 1;
    while (depth && look.token.kind != TOK_END) {
      if (token_is(&look, "(")) {
        depth++;
      }
      if (token_is(&look, ")")) {
        depth--;
      }
      lex_next(&look);
    }
    parenthesized = !depth && token_is(&look, "->");
  }
  if (target && j->l.token.kind == TOK_NAME && after(j, ":")) {
    Name *method = functional_method(j, target);
    if (!method) {
      error(j, "method reference requires a functional interface");
    }
    if (!lookup(j->locals, j->l.token.text)) {
      reference(j, 1);
    }
    const char *receiver = identifier(j);
    expect(j, ":");
    expect(j, ":");
    const char *member = identifier(j);
    Name *bound = lookup(j->locals, receiver);
    if (bound) {
      write_word(j, "(($receiver");
      annotation(j, bound->type);
      write_word(j, ") => { if ($receiver == null) throw new "
                    "Error('NullPointerException'); return");
    }
    write_word(j, "({");
    write_word(j, method->name);
    write_word(j, ": (");
    if (method->parameter) {
      write_word(j, "$argument");
      annotation(j, method->parameter);
    }
    write_word(j, ") =>");
    if (!strcmp(member, "new")) {
      write_word(j, "new");
      write_word(j, receiver);
    } else {
      write_word(j, bound ? "$receiver" : receiver);
      write_word(j, ".");
      write_word(j, member);
    }
    write_word(j, method->parameter ? "($argument) })" : "() })");
    if (bound) {
      write_word(j, "; })(");
      write_word(j, bound->base ? bound->base : receiver);
      write_word(j, ")");
    }
    return;
  }
  if (target && (parenthesized || (j->l.token.kind == TOK_NAME && after(j, "->")))) {
    Name *method = functional_method(j, target);
    if (!method) {
      error(j, "expected a single-method interface declared in this source");
    }
    Name *scope = j->locals;
    if (parenthesized) {
      expect(j, "(");
    }
    int library = function_type(target) != NULL;
    const char *awt = library ? awt_callback_type(target) : NULL;
    if (awt) {
      j->awt_multicast = 1;
      write_word(j,
                 format(j, "({%s:true,%s:(", class_marker(j, target, 0), method->name));
    } else if (library) {
      j->functions = 1;
      write_word(j, "new $JavaFn((");
    } else {
      write_word(j, "({");
      write_word(j, method->name);
      write_word(j, ": (");
    }
    Name *argument = method->arguments;
    int count = 0;
    if (!parenthesized || !token_is(&j->l, ")")) {
      do {
        if (!argument) {
          error(j, "lambda parameter count mismatch");
        }
        Lexer look = j->l;
        lex_next(&look);
        const char *parameter;
        if (j->l.token.kind == TOK_NAME &&
            (token_is(&look, ",") || token_is(&look, ")") || token_is(&look, "->"))) {
          parameter = identifier(j);
        } else {
          take(j, "final");
          const char *declared = type(j);
          if (strcmp(declared, argument->type)) {
            error(j, "lambda parameter type mismatch");
          }
          parameter = identifier(j);
        }
        if (lookup(j->locals, parameter) != lookup(scope, parameter)) {
          error(j, "duplicate lambda parameter");
        }
        declare(j, &j->locals, parameter, argument->type, 0);
        if (count++) {
          write_word(j, ",");
        }
        write_word(j, parameter);
        /* Erased reference parameters accept null, including the absent
         * value supplied to Map.compute. Keep the Java type in locals. */
        annotation(j, library && !strcmp(argument->type, "String") ? "any"
                                                                   : argument->type);
        argument = argument->next;
      } while (parenthesized && take(j, ","));
    }
    if (argument) {
      error(j, "missing lambda parameter");
    }
    if (parenthesized) {
      expect(j, ")");
    }
    expect(j, "->");
    write_word(j, ")");
    if (token_is(&j->l, "{")) {
      annotation(j, method->type);
    }
    write_word(j, "=>");
    if (token_is(&j->l, "{")) {
      const char *result = j->result, *thrown = j->lambda_throws;
      j->result = method->type;
      j->lambda_throws = method->thrown ? method->thrown : "";
      block(j);
      j->lambda_throws = thrown;
      j->result = result;
    } else {
      expression(j, method->type);
    }
    write_word(j, library && !awt ? ")" : "})");
    j->locals = scope;
    return;
  }
  if (target && strchr(target, '[') && token_is(&j->l, "{")) {
    array_initializer(j, source_text(j->l.source->arena, target, strlen(target) - 2));
    return;
  }
  size_t start = j->length;
  const char *from = operation(j, 2);
  if (target && !strcmp(target, "var") &&
      (!strcmp(from, "$Lanes") || !strcmp(from, "double[]") ||
       !strcmp(from, "double") || !strcmp(from, "float") || builder_type(j, from) ||
       !strcmp(from, "java.util.HexFormat") || swing_type(from) ||
       !strcmp(from, "String") || future_type(from) || stream_type(from) ||
       xml_transform_type(from) || logging_type(from) || naming_type(from) ||
       midi_type(from) || image_stream_type(from) || image_param_type(from) ||
       serial_type(from) || locale_type(from) || scan_type(from) ||
       text_format_type(from) || throwable_type(from) || util_error_arity(from) >= 0 ||
       pipeline_kind(from) || (j->maps && collection_type(from))) &&
      j->locals) {
    j->locals->type = from;
  }
  convert(j, start, target, from);
}

static void statement(Java *j);

static int enhanced_for(Java *j) {
  Lexer look = j->l;
  token_take(&look, "final");
  if (look.token.kind != TOK_NAME) {
    return 0;
  }
  lex_next(&look);
  if (look.token.kind != TOK_NAME) {
    return 0;
  }
  lex_next(&look);
  return token_is(&look, ":");
}

static void block_with_parameters(Java *j, Name *parameters);
#include "threads.h"
#include "statements.h"

static void switch_body(Java *j, int as_expression) {
  if (pattern_switch(j, as_expression)) {
    return;
  }
  int has_default = 0;
  Name *scope = j->locals;
  write_word(j, "switch");
  arguments(j);
  expect(j, "{");
  write_word(j, "{");
  while (!take(j, "}")) {
    if (take(j, "case")) {
      write_word(j, "case");
      if (token_is(&j->l, "-") || token_is(&j->l, "+")) {
        write_word(j, j->l.token.text);
        next(j);
      }
      Token label = j->l.token;
      if (label.kind == TOK_NUMBER) {
        number_literal(j, label);
      } else if (label.kind == TOK_STRING) {
        if (j->l.source->text[label.start] == '\'') {
          character(j, label);
        } else {
          append(j, j->l.source->text + label.start, label.end - label.start);
        }
        next(j);
      } else {
        error(j, "expected a literal switch label");
      }
    } else if (take(j, "default")) {
      has_default = 1;
      write_word(j, "default");
    } else if (!as_expression) {
      statement(j);
      continue;
    } else {
      error(j, "expected a switch expression arm");
    }
    int arrow = take(j, "->");
    if (!arrow) {
      expect(j, ":");
    }
    write_word(j, ":");
    if (as_expression && token_is(&j->l, "{")) {
      j->in_switch++;
      block(j);
      j->in_switch--;
    } else if (!as_expression && arrow) {
      statement(j);
      write_word(j, "break;");
    } else if (as_expression) {
      if (!arrow) {
        expect(j, "yield");
      }
      write_word(j, "return");
      expression(j, NULL);
      expect(j, ";");
      write_word(j, ";");
    }
  }
  if (as_expression && !has_default) {
    error(j, "switch expression requires a default arm");
  }
  write_word(j, "}");
  j->locals = scope;
}

static void statement_body(Java *j) {
  if (take(j, "synchronized")) {
    synchronized_body(j, NULL);
    return;
  }
  if (take(j, "assert")) {
    // Java launchers disable assertions by default. Parse and check both
    // operands while keeping their side effects out of ordinary execution.
    write_word(j, "if (false) { if (!(");
    expression(j, NULL);
    write_word(j, ")) throw new Error(");
    if (take(j, ":")) {
      write_word(j, "String(");
      expression(j, NULL);
      write_word(j, ")");
    }
    expect(j, ";");
    write_word(j, "); }");
    return;
  }
  if (take(j, ";")) {
    write_word(j, "{}");
    return;
  }
  if (j->l.token.kind == TOK_NAME && after(j, ":")) {
    write_word(j, identifier(j));
    expect(j, ":");
    write_word(j, ":");
    statement(j);
    return;
  }
  if (token_is(&j->l, "break") || token_is(&j->l, "continue")) {
    write_word(j, identifier(j));
    if (!token_is(&j->l, ";")) {
      write_word(j, identifier(j));
    }
    expect(j, ";");
    write_word(j, ";");
    return;
  }
  if (take(j, "switch")) {
    switch_body(j, 0);
    return;
  }
  if (take(j, "do")) {
    write_word(j, "do");
    statement(j);
    expect(j, "while");
    write_word(j, "while");
    arguments(j);
    expect(j, ";");
    write_word(j, ";");
    return;
  }
  if (take(j, "for")) {
    Name *scope = j->locals;
    expect(j, "(");
    write_word(j, "for (");
    if (enhanced_for(j)) {
      take(j, "final");
      const char *kind = type(j), *key = identifier(j);
      expect(j, ":");
      write_word(j, "let");
      write_word(j, key);
      write_word(j, "of");
      expression(j, NULL);
      expect(j, ")");
      write_word(j, ")");
      declare(j, &j->locals, key, kind, 0);
      statement(j);
      j->locals = scope;
      return;
    }
    if (take(j, ";")) {
      write_word(j, ";");
    } else {
      statement(j);
    }
    if (!token_is(&j->l, ";")) {
      expression(j, NULL);
    }
    expect(j, ";");
    write_word(j, ";");
    if (!token_is(&j->l, ")")) {
      expression(j, NULL);
    }
    expect(j, ")");
    write_word(j, ")");
    statement(j);
    j->locals = scope;
    return;
  }

  if (token_is(&j->l, "{")) {
    block(j);
    return;
  }
  if (token_is(&j->l, "if") || token_is(&j->l, "while")) {
    int conditional = token_is(&j->l, "if");
    write_word(j, j->l.token.text);
    next(j);
    arguments(j);
    statement(j);
    if (conditional && take(j, "else")) {
      write_word(j, "else");
      statement(j);
    }
    return;
  }
  if (take(j, "return") || (j->in_switch && take(j, "yield"))) {
    write_word(j, "return");
    if (token_is(&j->l, ";") && j->in_constructor) {
      write_word(j, "this");
    }
    if (!token_is(&j->l, ";")) {
      expression(j, j->result);
    }
  } else if (take(j, "throw")) {
    if (j->lambda_throws && token_is(&j->l, "new") && after(j, "Exception") &&
        strcmp(j->lambda_throws, "Exception") &&
        strcmp(j->lambda_throws, "Throwable")) {
      error(j, "unhandled checked exception in lambda");
    }
    write_word(j, "throw");
    expression(j, NULL);
  } else if (take(j, "try")) {
    if (take(j, "(")) {
      size_t at = j->length;
      resource_block(j);
      if (!token_is(&j->l, "catch") && !token_is(&j->l, "finally")) {
        return;
      }
      wrap(j, at, "try ", "");
    } else {
      write_word(j, "try");
      block(j);
    }
    if (!take(j, "catch")) {
      expect(j, "finally");
      write_word(j, "finally");
      block(j);
      return;
    }
    expect(j, "(");
    const char *caught = identifier(j);
    while (take(j, ".")) {
      caught = format(j, "%s.%s", caught, identifier(j));
    }
    Name *caught_import = lookup(j->declared_types, caught);
    if (caught_import && caught_import->type &&
        (sql_error_type(caught_import->type) ||
         util_error_arity(caught_import->type) >= 0 ||
         diagnostic_arities(caught_import->type) ||
         io_error_type(caught_import->type) || naming_exception(caught_import->type))) {
      caught = caught_import->type;
    }
    if (!caught_import && lookup(j->imports, "java.sql") &&
        (!strcmp(caught, "SQLException") ||
         !strcmp(caught, "SQLFeatureNotSupportedException"))) {
      caught = format(j, "java.sql.%s", caught);
    }
    if (!strncmp(caught, "java.lang.", 10)) {
      caught += 10;
    }
    const char *variable = identifier(j);
    write_word(j, format(j, "catch (%s) {", variable));
    if (rs_packer_exception(j, caught)) {
      j->throwables = 1;
      write_word(j,
                 format(j,
                        "if (!(%s instanceof $JavaThrowable) || %s.typeName !== "
                        "'android.renderscript.RSIllegalArgumentException') throw %s;",
                        variable, variable, variable));
    } else if (naming_exception(caught)) {
      j->naming = 1;
      write_word(
          j,
          format(j, "if (!(%s instanceof $NameProblem) || !%s.matches('%s')) throw %s;",
                 variable, variable, caught, variable));
    } else if (diagnostic_arities(caught)) {
      j->diagnostics = j->throwables = 1;
      write_word(
          j,
          format(j,
                 "if (!(%s instanceof $Diagnostic) || %s.typeName !== '%s') throw %s;",
                 variable, variable, caught, variable));
    } else if (io_error_type(caught)) {
      j->io_errors = j->throwables = 1;
      write_word(
          j, format(j, "if (!(%s instanceof $IoError) || !%s.matches('%s')) throw %s;",
                    variable, variable, caught, variable));
    } else if (util_error_arity(caught) >= 0) {
      j->util_errors = j->throwables = 1;
      write_word(
          j,
          format(j,
                 "if (!(%s instanceof $UtilError) || %s.typeName !== '%s') throw %s;",
                 variable, variable, caught, variable));
    } else if (!strcmp(caught, "java.sql.SQLException") ||
               !strcmp(caught, "java.sql.SQLFeatureNotSupportedException")) {
      j->sql_errors = j->throwables = 1;
      if (!strcmp(caught, "java.sql.SQLException")) {
        write_word(
            j,
            format(
                j,
                "if (!(%s instanceof $SQLException) && (%s as Error).message !== "
                "'SQLException' && (%s as Error).message !== 'SerialException' && (%s "
                "as Error).message !== 'SQLFeatureNotSupportedException') throw %s;",
                variable, variable, variable, variable, variable));
      } else {
        write_word(
            j,
            format(j,
                   "if (!(%s instanceof $SQLException ? %s.typeName === "
                   "'java.sql.SQLFeatureNotSupportedException' : (%s as Error).message "
                   "=== 'SQLFeatureNotSupportedException')) throw %s;",
                   variable, variable, variable, variable));
      }
    } else if (strcmp(caught, "Exception") && strcmp(caught, "RuntimeException")) {
      if (strcmp(caught, "UnsatisfiedLinkError") &&
          strcmp(caught, "ReflectiveOperationException") &&
          strcmp(caught, "IllegalAccessException") &&
          strcmp(caught, "NoSuchFieldException") &&
          strcmp(caught, "InterruptedException") &&
          strcmp(caught, "IllegalThreadStateException") &&
          strcmp(caught, "IllegalMonitorStateException") &&
          strcmp(caught, "IllegalArgumentException") &&
          strcmp(caught, "IllegalStateException") &&
          strcmp(caught, "UnsupportedOperationException") &&
          strcmp(caught, "ArithmeticException") &&
          strcmp(caught, "NumberFormatException") &&
          strcmp(caught, "IndexOutOfBoundsException") &&
          strcmp(caught, "StringIndexOutOfBoundsException") &&
          strcmp(caught, "ArrayIndexOutOfBoundsException") &&
          strcmp(caught, "ArrayStoreException") &&
          strcmp(caught, "ClassNotFoundException") &&
          strcmp(caught, "ClassCastException") &&
          strcmp(caught, "NullPointerException") &&
          strcmp(caught, "NegativeArraySizeException") &&
          strcmp(caught, "StackOverflowError")) {
        error(j, "unsupported exception type");
      }
      if (!strcmp(caught, "StackOverflowError")) {
        /* The engine throws this one, with its own text. */
        write_word(j,
                   format(j,
                          "if ((%s as Error).message !== "
                          "'stack overflow (function call depth exceeded)') throw %s;",
                          variable, variable));
      } else {
        j->typed_catches = 1;
        write_word(j, format(j, "if (!$javaCatches(%s, '%s')) throw %s;", variable,
                             caught, variable));
      }
    }
    expect(j, ")");
    Name *scope = j->locals;
    declare(j, &j->locals, variable, "$caught", 0);
    block(j);
    j->locals = scope;
    write_word(j, "}");
    if (take(j, "finally")) {
      write_word(j, "finally");
      block(j);
    }
    return;
  } else {
    modifiers(j);
    if (token_is(&j->l, "class") || token_is(&j->l, "interface")) {
      class_declaration(j, NULL, 1, NULL, 0);
      return;
    }
    qualify(j);
    if ((sdk_package(&j->l) || token_is(&j->l, "com")) &&
        !lookup(j->locals, j->l.token.text) && !lookup(j->members, j->l.token.text)) {
      Lexer path = j->l;
      const char *owner = path.token.text;
      lex_next(&path);
      while (token_take(&path, ".") && path.token.kind == TOK_NAME) {
        owner = format(j, "%s.%s", owner, path.token.text);
        size_t at = path.token.start;
        lex_next(&path);
        if (((path.token.kind == TOK_NAME || token_is(&path, "[")) &&
             (awt_callback_type(owner) || awt_adapter_type(owner) ||
              !strcmp(owner, "java.awt.font.TextHitInfo") ||
              !strcmp(owner, "java.awt.AWTEventMulticaster") ||
              !strcmp(owner, "java.util.EventListener") || sync_type(owner) ||
              function_type(owner) || swing_text_type(owner) || awt_type(owner) ||
              swing_type(owner) || print_set_type(owner) || print_value_type(owner) ||
              data_buffer_type(owner) >= 0 || sample_type(owner) ||
              raster_type(owner) || image_type(owner) || stream_type(owner) ||
              !strcmp(owner, "java.nio.Buffer") || !strcmp(owner, "java.util.BitSet") ||
              !strcmp(owner, "java.util.HexFormat") || logging_type(owner) ||
              xml_transform_type(owner) || naming_type(owner) || midi_type(owner) ||
              image_stream_type(owner) || image_param_type(owner) ||
              serial_type(owner) || locale_type(owner) || scan_type(owner) ||
              text_format_type(owner) || net_type(owner) || management_type(owner) ||
              xml_stax_type(owner) || xml_sax_type(owner) || xml_dom_type(owner) ||
              archive_type(NULL, owner) || xml_library_type(NULL, owner) ||
              tree_type(owner) || bean_type(owner) || row_type(owner) ||
              sql_error_type(owner) || util_error_arity(owner) >= 0 ||
              !strcmp(owner, "java.lang.StackTraceElement") ||
              diagnostic_arities(owner) || io_error_type(owner) ||
              sparse_array(j, owner) || rs_vector(j, owner) || rs_packer(j, owner) ||
              rs_matrix(j, owner) || print_geometry(owner) || icu_unit_type(owner) ||
              half_owner(j, owner) || graphics_kind(j, owner) ||
              rfc822_kind(j, owner) || style_span(j, owner) || health_unit(j, owner) ||
              speech_kind(owner) || exercise_kind(owner) || health_sample(owner) ||
              exercise_goal(owner) || goal_base(owner) >= 0)) ||
            (token_is(&path, "<") &&
             (future_type(owner) || function_type(owner) || collection_type(owner) ||
              sparse_array(j, owner)))) {
          while (j->l.token.start < at) {
            next(j);
          }
          j->l.token.text = owner;
          break;
        }
      }
    }
    Lexer look = j->l;
    lex_next(&look);
    int local = j->l.token.kind == TOK_NAME && !token_is(&j->l, "new") &&
                skip_type_arguments(&look, 0) &&
                (look.token.kind == TOK_NAME ||
                 (token_take(&look, "[") && token_is(&look, "]")));
    if (local) {
      const char *kind = signature_type(j);
      int inferred = !strcmp(kind, "var");
      write_word(j, "let");
      for (;;) {
        const char *name = identifier(j);
        declare(j, &j->locals, name, kind, 0);
        if (lookup(j->declared_types, name)) {
          j->locals->base = format(j, "$local%u", ++j->serial);
        }
        write_word(j, j->locals->base ? j->locals->base : name);
        if (!inferred) {
          /* Raw SDK actions also accept objects implementing the interface.
           * Keep the qualified Java type in locals for overload selection. */
          Name *action = lookup(j->android_actions, kind);
          Name *binding = lookup(j->declared_types, kind);
          const char *owner = binding && binding->type ? binding->type : kind;
          /* A Buffer local uses the same cursor and storage as its concrete
           * heap view. Preserve opaque SDK types in callback signatures. */
          if (!strcmp(owner, "java.nio.Buffer")) {
            j->buffers = 1;
            write_word(j, ": $HeapBuffer");
          } else if (action) {
            write_word(j, format(j, ": %s", action->type));
          } else {
            annotation(j, kind);
          }
          if (token_is(&j->l, "=") && after(j, "null") && !integral(kind) &&
              strcmp(kind, "boolean") && strcmp(kind, "float") &&
              strcmp(kind, "double") && strcmp(kind, "long")) {
            write_word(j, "| null");
          }
        }
        if (take(j, "=")) {
          write_word(j, "=");
          expression(j, kind);
        } else if (inferred) {
          error(j, "var requires an initializer");
        }
        if (inferred || !take(j, ",")) {
          break;
        }
        write_word(j, ",");
      }
    } else if (j->l.token.kind == TOK_NAME && (after(j, "=") || after(j, "/="))) {
      const char *name = identifier(j);
      Name *n = lookup(j->locals, name);
      if (!n && (n = lookup(j->members, name))) {
        write_word(j, n->is_static ? static_owner(j) : "this");
        write_word(j, ".");
      }
      write_word(j, n && n->base ? n->base : name);
      if (take(j, "/=")) {
        if (n && integral(n->type)) {
          write_word(j, "= ((");
          if (n == lookup(j->members, name)) {
            write_word(j, n->is_static ? static_owner(j) : "this");
            write_word(j, ".");
          }
          write_word(j, name);
          write_word(j, "/ (");
          expression(j, NULL);
          write_word(j, ")) | 0)");
        } else {
          write_word(j, "/=");
          expression(j, NULL);
        }
      } else {
        expect(j, "=");
        write_word(j, "=");
        expression(j, n ? n->type : NULL);
      }
    } else {
      expression(j, NULL);
    }
  }
  expect(j, ";");
  write_word(j, ";");
}

static void statement(Java *j) {
  if (++j->depth > 160) {
    error(j, "statement nesting too deep");
  }
  statement_body(j);
  j->depth--;
}

static void block_statement(Java *j) {
  size_t start = j->length;
  Name *patterns = j->patterns;
  statement(j);
  while (j->patterns != patterns) {
    Name *pattern = j->patterns;
    wrap(j, start,
         format(j, "let %s = null as unknown as %s; ", pattern->name,
                mapped_type(j, pattern->type)),
         "");
    j->patterns = pattern->next;
  }
}

static void block_with_parameters(Java *j, Name *parameters) {
  if (++j->depth > 160) {
    error(j, "block nesting too deep");
  }
  Name *scope = j->locals;
  Name *types = j->declared_types;
  expect(j, "{");
  write_word(j, "{");
  for (Name *p = parameters; p; p = p->next) {
    if (!strcmp(p->type, "float")) {
      write_word(j, p->name);
      j->numeric |= 1;
      write_word(j, "= $javaF32(");
      write_word(j, p->name);
      write_word(j, ");");
    }
  }
  while (!take(j, "}")) {
    int abrupt = token_is(&j->l, "return") || token_is(&j->l, "throw") ||
                 token_is(&j->l, "continue") || token_is(&j->l, "break");
    block_statement(j);
    if (abrupt && !token_is(&j->l, "}")) {
      error(j, "unreachable statement");
    }
  }
  write_word(j, "}");
  j->locals = scope;
  j->declared_types = types;
  j->depth--;
}

static void block(Java *j) {
  block_with_parameters(j, NULL);
}

/* Long locals, parameters and results use the same checked conversions
 * as long array elements. Keep scalar casts separate. */
static const char *signature_type(Java *j) {
  if (token_is(&j->l, "long") && !after(j, "[")) {
    next(j);
    return "long";
  }
  return type(j);
}

/* Keep each functional parameter in declaration order for lambda inference. */
static Name *functional_parameters(Java scan) {
  scan.normalized = NULL;
  scan.buffer = NULL;
  scan.capacity = scan.length = 0;
  Name *head = NULL, **tail = &head;
  if (!take(&scan, "(") || token_is(&scan.l, ")")) {
    return NULL;
  }
  do {
    take(&scan, "final");
    const char *kind = signature_type(&scan);
    if (take(&scan, "...")) {
      kind = format(&scan, "%s[]", kind);
    }
    const char *key = identifier(&scan);
    Name *arg = source_alloc(scan.l.source->arena, sizeof *arg);
    arg->name = key;
    arg->type = kind;
    *tail = arg;
    tail = &arg->next;
  } while (take(&scan, ","));
  expect(&scan, ")");
  return head;
}

/* Java member lookup is independent of declaration order. Collect names
 * before parsing initializers and method bodies, respecting nested blocks. */
static void skip_body(Java *j) {
  expect(j, "{");
  int depth = 1;
  while (depth) {
    if (j->l.token.kind == TOK_END) {
      error(j, "unterminated block");
    }
    if (token_is(&j->l, "{")) {
      depth++;
    }
    if (token_is(&j->l, "}")) {
      depth--;
    }
    next(j);
  }
}

#include "records.h"

/* Distinct arities can share one allocation function without inspecting
 * erased runtime argument types. Initializers run once before the chosen body. */
static int fixed_arity(Java scan, const char **signature) {
  scan.normalized = NULL;
  scan.buffer = NULL;
  scan.length = scan.capacity = 0;
  expect(&scan, "(");
  int count = 0;
  const char *types = NULL;
  while (!token_is(&scan.l, ")")) {
    take(&scan, "final");
    const char *parameter = signature_type(&scan);
    if (take(&scan, "...")) {
      return -1;
    }
    identifier(&scan);
    if (signature) {
      if (strchr(parameter, '<')) {
        signature = NULL;
      } else {
        if (scan.descriptor && !scan.descriptor->is_interface) {
          Name *generic = lookup(scan.type_parameters, parameter);
          if (generic) {
            parameter = generic->type ? generic->type : "Object";
          }
        }
        parameter = dispatch_type(&scan, parameter);
        types = count ? format(&scan, "%s,%s", types, parameter) : parameter;
      }
    }
    count++;
    if (!take(&scan, ",")) {
      break;
    }
  }
  if (signature) {
    *signature = types;
  }
  return count;
}

static void dispatch_constructors(Java *j) {
  if (j->descriptor->base || j->descriptor->outer || j->descriptor->is_record) {
    error(j, "overloaded constructors require an ordinary base class");
  }
  write_word(j, "constructor(...$args: any[]) {");
  for (Name *a = j->descriptor->arities; a; a = a->next) {
    if (lookup(a->next, a->name) || *a->name == '-') {
      error(j, "constructors require distinct fixed arities");
    }
    write_word(j,
               format(j, "if ($args.length === %s) { this.$init%s(", a->name, a->name));
    for (int i = 0; i < atoi(a->name); i++) {
      write_word(j, format(j, "%s$args[%d]", i ? "," : "", i));
    }
    write_word(j, "); return this; }");
  }
  write_word(j, "throw new Error('NoSuchMethodError'); }");
}

static void class_names(Java *j) {
  Java scan = *j;
  scan.normalized = NULL;
  scan.buffer = NULL;
  scan.capacity = scan.length = 0;
  Deferred **tail = &j->descriptor->deferred;
  while (!token_is(&scan.l, "}")) {
    if (take(&scan, ";")) {
      continue;
    }
    Lexer start = scan.l;
    int is_static = modifiers(&scan);
    if (token_is(&scan.l, "class") || token_is(&scan.l, "interface")) {
      is_static |= token_is(&scan.l, "interface") || j->descriptor->is_interface;
      next(&scan);
      const char *key = identifier(&scan);
      const char *binary_name = format(j, "%s$%s", j->owner, key);
      declare(j, &j->descriptor->nested, key, binary_name, is_static);
      declare(j, &j->declared_types, binary_name, NULL, is_static);
      Name *nested = j->declared_types;
      nested->simple = key;
      if (!is_static) {
        nested->outer = j->descriptor;
      }
      while (!token_is(&scan.l, "{")) {
        if (scan.l.token.kind == TOK_END) {
          error(&scan, "missing nested class body");
        }
        next(&scan);
      }
      skip_body(&scan);
      *tail = source_alloc(j->l.source->arena, sizeof **tail);
      **tail = (Deferred){.start = start, .end = scan.l, .nested = nested};
      tail = &(*tail)->next;
      continue;
    }
    if (token_is(&scan.l, "{")) {
      if (is_static) {
        j->descriptor->lazy = 1;
      }
      skip_body(&scan);
      continue;
    }
    scan.type_parameters = j->type_parameters;
    parameterized(&scan, "", 1);
    if (j->descriptor->is_record && token_is(&scan.l, j->owner) && after(&scan, "{")) {
      next(&scan);
      skip_body(&scan);
      j->descriptor->constructors++;
      continue;
    }
    int constructor = token_is(&scan.l, j->descriptor->simple) && after(&scan, "(");
    if (constructor) {
      j->descriptor->constructors++;
    }
    const char *kind = constructor ? "void" : signature_type(&scan);
    const char *name = identifier(&scan);
    if (constructor) {
      declare(j, &j->descriptor->arities, format(j, "%d", fixed_arity(scan, NULL)),
              NULL, 0);
    }
    if (j->descriptor->is_interface && !token_is(&scan.l, "(")) {
      is_static = 1;
    }
    if (!constructor) {
      Name *previous = lookup(j->members, name);
      declare(j, &j->members, name, kind, is_static);
      Name *method = j->members;
      method->is_method = token_is(&scan.l, "(");
      method->arity = method->is_method ? fixed_arity(scan, &method->signature) : -1;
      if (j->descriptor->is_interface && method->is_method) {
        method->arguments = functional_parameters(scan);
        if (method->arity == 1) {
          method->parameter = method->arguments->type;
        }
      }
      method->is_final = scan.is_final;
      if (previous) {
        for (Name *p = previous; p; p = lookup(p->next, name)) {
          if (p->arity < 0 || method->arity < 0 || p->is_static != method->is_static ||
              (p->arity == method->arity &&
               (!p->signature || !method->signature ||
                !strcmp(p->signature, method->signature)))) {
            error(&scan, "overloads require distinct fixed parameter signatures");
          }
        }
        /* Only members sharing an arity need a typed slot. */
        method->by_arity = 1;
        for (Name *p = previous; p; p = lookup(p->next, name)) {
          if (method->arity == p->arity) {
            method->by_arity = 0;
            p->by_arity = 0;
            p->overload = overload_name(j, p);
          } else if (!p->overload) {
            p->by_arity = 1;
            p->overload = format(j, "%s$$arity%d", p->name, p->arity);
          }
        }
        method->overload = method->by_arity
                               ? format(j, "%s$$arity%d", name, method->arity)
                               : overload_name(j, method);
      }
    }
    int braces = 0;
    while (scan.l.token.kind != TOK_END) {
      if (!braces && !constructor && token_is(&scan.l, "throws")) {
        Lexer look = scan.l;
        lex_next(&look);
        j->members->thrown = look.token.text;
      }
      if (take(&scan, "{")) {
        braces++;
      } else if (take(&scan, "}")) {
        if (!braces) {
          error(&scan, "expected ';' or method body");
        }
        if (!--braces && !token_is(&scan.l, ";")) {
          break;
        }
      } else if (!braces && take(&scan, ";")) {
        break;
      } else {
        next(&scan);
      }
    }
    if (j->descriptor->is_interface && is_static) {
      *tail = source_alloc(j->l.source->arena, sizeof **tail);
      **tail = (Deferred){.start = start, .end = scan.l};
      tail = &(*tail)->next;
    }
  }
}

static void callback_annotation(Java *j, const char *name) {
  size_t n = strcspn(name, "[");
  const char *base = source_text(j->l.source->arena, name, n);
  Name *listener = lookup(j->android_listeners, base);
  int graphics = graphics_kind(j, base);
  Name *ref = lookup(j->android_types, base);
  if (ref && !strcmp(ref->type, "java.util.regex.Matcher")) {
    write_word(j, format(j, ": ($Matcher|null)%s", name + n));
  } else if (graphics) {
    write_word(j, format(j, ": (%s|null)%s", graphics_type(j, graphics), name + n));
  } else if (listener) {
    write_word(j, format(j, ": (%s|null)%s", listener->type, name + n));
  } else {
    annotation(j, name);
  }
}

static void member(Java *j, int interface) {
  if (take(j, ";")) {
    return;
  }
  int is_static = modifiers(j) || (j->descriptor->is_interface && !interface);
  if (is_static) {
    write_word(j, "static");
  }
  if (token_is(&j->l, "{")) {
    if (!is_static) {
      write_word(j, format(j, "'[[initializer:%u]]' = (() =>", ++j->serial));
    } else {
      write_word(j, format(j, "$step%d()", j->descriptor->steps++));
    }
    block(j);
    if (!is_static) {
      write_word(j, ")();");
    }
    return;
  }
  if (j->descriptor->is_record && token_is(&j->l, j->owner) && after(j, "{")) {
    next(j);
    canonical_constructor(j, 1);
    return;
  }
  int abstract = j->abstract && !interface;
  int native = j->is_native;
  int synchronized = j->synchronized;
  if (abstract) {
    write_word(j, "abstract");
  }
  Name *scope = j->type_parameters;
  const char *generics = parameterized(j, "", 1);
  int constructor = token_is(&j->l, j->descriptor->simple) && after(j, "(");
  const char *kind = constructor ? "void" : signature_type(j);
  const char *name = identifier(j);
  Name *method = constructor ? NULL : lookup(j->members, name);
  if (method && method->overload) {
    const char *signature = NULL;
    int count = fixed_arity(*j, &signature);
    Name *slot = resolve_arity(j, method, count);
    name = slot->by_arity ? slot->overload
                          : resolve_method(j, method, signature, count)->overload;
  }
  if (constructor && j->descriptor->constructors > 1) {
    write_word(j, format(j, "$init%d", fixed_arity(*j, NULL)));
  } else {
    write_word(j, constructor ? "constructor" : name);
  }
  if (*generics && !constructor) {
    write_word(j, generics);
  }
  if (!take(j, "(")) {
    annotation(j, kind);

    write_word(j, "=");
    if (take(j, "=")) {
      int delay = is_static && j->descriptor->lazy && !method->is_final;
      if (delay) {
        write_word(j, format(j, "%s as any; static $step%d() { %s.%s =", initial(kind),
                             j->descriptor->steps++, j->owner, name));
      }
      expression(j, kind);
      if (delay) {
        write_word(j, "; }");
      }
    } else {
      default_value(j, kind);
    }
    expect(j, ";");
    write_word(j, ";");
    return;
  }
  /* A scanner reduces the most recent child with the prior result. Either
   * result can be null, including after visiting a syntactic leaf. */
  const char *base = j->descriptor->base;
  int reduction =
      base && !is_static && !strcmp(name, "reduce") &&
      (!strcmp(base, "$JavaTreeScanner") || !strcmp(base, "$JavaDocTreeScanner"));
  int enclosing_main = j->in_main;
  j->in_main = is_static && !strcmp(name, "main");
  j->result = kind;
  j->locals = j->descriptor->captures;
  write_word(j, "(");
  if (constructor && j->descriptor->outer) {
    write_word(j, format(j, "$enclosing: %s", j->descriptor->outer->name));
    if (!token_is(&j->l, ")")) {
      write_word(j, ",");
    }
  }
  if (!token_is(&j->l, ")")) {
    for (;;) {
      take(j, "final");
      const char *parameter = signature_type(j);
      int variadic = take(j, "...");
      if (variadic) {
        write_word(j, "...");
        parameter = format(j, "%s[]", parameter);
      }
      const char *key = identifier(j);
      if (constructor && *generics) {
        for (Name *v = j->type_parameters; v != scope; v = v->next) {
          if (!strcmp(v->name, parameter)) {
            parameter = v->type ? v->type : "Object";
          }
        }
      }
      declare(j, &j->locals, key, parameter, 0);
      write_word(j, key);
      Name *action = lookup(j->android_actions, parameter);
      if (action) {
        write_word(j, format(j, ": %s|null", action->type));
      } else {
        callback_annotation(j, parameter);
        if (reduction) {
          write_word(j, "|null");
        }
        size_t n = strcspn(parameter, "[");
        if (!variadic && parameter[n] &&
            lookup(j->android_types, source_text(j->l.source->arena, parameter, n))) {
          j->locals->nullable_array = 1;
          write_word(j, "|null");
        }
      }
      if (!take(j, ",")) {
        break;
      }
      write_word(j, ",");
    }
  }
  expect(j, ")");
  write_word(j, ")");
  if (!constructor) {
    callback_annotation(j, kind);
    if (reduction) {
      write_word(j, "|null");
    }
  }
  if (take(j, "throws")) {
    do {
      reference(j, 0);
      identifier(j);
    } while (take(j, ","));
  }
  if (native) {
    expect(j, ";");
    write_word(j, "{ throw new Error('UnsatisfiedLinkError'); }");
  } else if (synchronized) {
    synchronized_body(j, is_static ? j->owner : "this");
  } else if (interface || abstract) {
    expect(j, ";");
    write_word(j, ";");
  } else {
    j->in_constructor = constructor;
    if (constructor && j->descriptor->outer) {
      write_word(j, "{ this.$outer = $enclosing;");
    }
    if (j->descriptor->lazy && (is_static || constructor)) {
      write_word(j, format(j, "{ %s.$initialize();", j->owner));
    }
    block_with_parameters(j, constructor ? NULL : j->locals);
    if (j->descriptor->lazy && (is_static || constructor)) {
      write_word(j, "}");
    }
    if (constructor && j->descriptor->outer) {
      write_word(j, "}");
    }
    j->in_constructor = 0;
  }
  if (is_static && !strcmp(name, "main")) {
    if (j->entry || strcmp(kind, "void") || !j->locals || j->locals->next ||
        strcmp(j->locals->type, "String[]")) {
      error(j, "expected one static void main(String[] args)");
    }
    j->entry = j->owner;
  }
  if (is_static && !strcmp(name, "zx_view")) {
    if (j->view || !strcmp(kind, "void") || j->locals) {
      error(j, "expected one static Object zx_view()");
    }
    j->view = j->owner;
  }
  j->in_main = enclosing_main;
  j->locals = NULL;
  j->type_parameters = scope;
}

/* Unicode escapes precede tokenization, even inside comments. Only an
 * eligible backslash starts an escape. Map translated bytes back to their
 * spelling when the shared checker reports a source location. */
static void unicode_input(Java *j) {
  Source *original = j->original;
  const char *text = original->text;
  if (!strstr(text, "\\u")) {
    return;
  }
  size_t size = original->length;
  char *bytes = source_alloc(original->arena, size + 1);
  size_t *offsets = source_alloc(original->arena, (size + 1) * sizeof *offsets);
  size_t n = 0, slashes = 0;
  int escaped = 0;
  for (size_t i = 0; i < size;) {
    size_t at = i;
    unsigned c = (unsigned char)text[i++];
    if (c == '\\' && i < size && text[i] == 'u' && (escaped || !(slashes % 2))) {
      while (i < size && text[i] == 'u') {
        i++;
      }
      c = 0;
      for (int k = 0; k < 4; k++) {
        if (i == size || !text[i] || !strchr("0123456789abcdefABCDEF", text[i])) {
          source_error(original, at, "Java: invalid Unicode escape");
        }
        unsigned d = (unsigned char)text[i++];
        c = 16 * c + (d <= '9' ? d - '0' : (d | 32) - 'a' + 10);
      }
      if (c >= 2048) {
        offsets[n] = at;
        bytes[n++] = (char)(224 | (c >> 12));
        offsets[n] = at;
        bytes[n++] = (char)(128 | ((c >> 6) & 63));
      } else if (c >= 128) {
        offsets[n] = at;
        bytes[n++] = (char)(192 | (c >> 6));
      }
      escaped = 1;
    } else {
      escaped = 0;
    }
    slashes = c == '\\' ? slashes + 1 : 0;
    offsets[n] = at;
    bytes[n++] = (char)(escaped && c >= 128 ? 128 | (c & 63) : c);
  }
  offsets[n] = size;
  bytes[n] = 0;
  Source *input = source_alloc(original->arena, sizeof *input);
  *input = (Source){original->path, bytes, n, original->arena};
  j->l.source = input;
  j->offsets = offsets;
}

/* Member types are emitted with Java binary names outside the enclosing
 * declaration. Parse them after their owner's full member list is known.
 * Local and anonymous classes stay inside the block that captures their locals. */
static void class_declaration(Java *j, Name *nested, int local, const char *anonymous,
                              int arity) {
  if (++j->depth > 160) {
    error(j, "class nesting too deep");
  }
  Java scope = *j;
  int interface = !anonymous && take(j, "interface");
  int record = !anonymous && !interface && take(j, "record");
  int enumeration = !anonymous && !interface && !record && take(j, "enum");
  if (!anonymous && !interface && !record && !enumeration) {
    expect(j, "class");
  }
  if (!local) {
    write_word(j, "export");
  }
  write_word(j, interface                   ? "interface"
                : !anonymous && j->abstract ? "abstract class"
                                            : "class");
  const char *simple =
      anonymous ? format(j, "$anonymous%u", ++j->serial) : identifier(j);
  j->owner = nested ? nested->name : simple;
  if (!nested) {
    declare(j, &j->declared_types, j->owner, NULL, 0);
  }
  j->descriptor = nested ? nested : j->declared_types;
  j->descriptor->simple = simple;
  if (!anonymous) {
    j->descriptor->annotations = j->annotations;
    check_class_annotations(j, j->descriptor);
  }
  if (local) {
    j->descriptor->captures = scope.locals;
  }
  j->locals = NULL;
  j->descriptor->is_interface = interface;
  j->descriptor->is_final = j->is_final || record || enumeration;
  j->descriptor->is_record = record;
  j->members = NULL;
  j->type_parameters = NULL;
  if (!anonymous) {
    write_word(j, parameterized(j, j->owner, 1));
  } else {
    Name *base = lookup(j->declared_types, anonymous);
    if (!base || !base->is_interface) {
      write_word(j, "extends");
      write_word(j, anonymous);
      j->descriptor->base = anonymous;
    } else if (arity) {
      error(j, "anonymous interface implementation has no superclass arguments");
    }
  }
  j->descriptor->parameters = j->type_parameters;
  if (record) {
    record_header(j);
  }
  if (!anonymous && take(j, "extends")) {
    write_word(j, "extends");
    do {
      reference(j, !interface);
      const char *base = type(j);
      Name *parent = lookup(j->declared_types, base);
      if (parent && parent->is_final) {
        error(j, "cannot extend final class");
      }
      if (parent && parent->permitted && !lookup(parent->permitted, j->owner)) {
        error(j, "subtype not permitted");
      }
      j->descriptor->base = base;
      Name *listener = lookup(j->android_listeners, base);
      const char *adapter = awt_adapter_type(parent ? parent->type : base);
      if (adapter) {
        j->awt_adapters = 1;
        write_word(j, adapter);
      } else if (parent && parent->type &&
                 (ui_delegate_type(parent->type) || synth_type(parent->type) ||
                  !strcmp(parent->type, "javax.imageio.metadata.IIOMetadataNode") ||
                  !strcmp(parent->type, "javax.swing.filechooser.FileView"))) {
        write_word(j, mapped_type(j, base));
      } else if (parent && parent->type &&
                 !strcmp(parent->type, "java.awt.AWTEventMulticaster")) {
        j->awt_multicast = 1;
        write_word(j, "$AwtMulticaster");
      } else {
        write_word(j, listener ? listener->type : base);
      }
      if (!interface || !take(j, ",")) {
        break;
      }
      write_word(j, ",");
    } while (1);
  }
  Name *interfaces = NULL;
  if (anonymous && !j->descriptor->base) {
    declare(j, &interfaces, anonymous, NULL, 0);
  }
  if (!anonymous && take(j, "implements")) {
    write_word(j, "implements");
    do {
      const char *implemented = type(j);
      if (!strcmp(implemented, "AutoCloseable") &&
          !lookup(j->declared_types, implemented)) {
        j->auto_closeable = 1;
      }
      Name *parent = lookup(j->declared_types, implemented);
      if (parent && parent->permitted && !lookup(parent->permitted, j->owner)) {
        error(j, "implementor not permitted");
      }
      const char *callback = awt_callback_type(parent ? parent->type : implemented);
      Name *action = lookup(j->android_actions, implemented);
      if (!action) {
        action = lookup(j->android_listeners, implemented);
      }
      if (action) {
        write_word(j, action->type);
      } else if (callback) {
        j->awt_multicast = 1;
        write_word(j, callback);
      } else if (parent && parent->type && bean_interface(parent->type)) {
        j->events = 1;
        write_word(j, bean_interface(parent->type));
      } else if (!strcmp(implemented, "CharSequence") && !parent) {
        j->char_sequences = 1;
        write_word(j, "$JavaSequence");
      } else {
        write_word(j, implemented);
      }
      declare(j, &interfaces,
              source_text(j->original->arena, implemented, strcspn(implemented, "<")),
              NULL, 0);
      if (token_is(&j->l, ",")) {
        write_word(j, ",");
      }
    } while (take(j, ","));
  }
  if (!anonymous && take(j, "permits")) {
    do {
      reference(j, 0);
      declare(j, &j->descriptor->permitted, identifier(j), NULL, 0);
    } while (take(j, ","));
  }
  if (!anonymous) {
    expect(j, "{");
  }
  write_word(j, "{");
  if (anonymous && j->descriptor->base) {
    write_word(j, "constructor(");
    for (int i = 0; i < arity; i++) {
      write_word(j, format(j, "%s$a%d: any", i ? "," : "", i));
    }
    write_word(j, ") { super(");
    for (int i = 0; i < arity; i++) {
      write_word(j, format(j, "%s$a%d", i ? "," : "", i));
    }
    write_word(j, "); }");
  }
  if (enumeration) {
    enum_constants(j);
  }
  class_names(j);
  if (j->descriptor->base && j->synth) {
    Name *base = lookup(j->declared_types, j->descriptor->base);
    if (base &&
        (base->synth_painter ||
         (base->type && !strcmp(base->type, "javax.swing.plaf.synth.SynthPainter")))) {
      j->descriptor->synth_painter = 1;
      synth_painter_slots(j, &j->members);
    }
  }
  if (j->descriptor->constructors > 1) {
    dispatch_constructors(j);
  }
  if (record) {
    record_members(j);
  }
  j->descriptor->members = j->members;
  if (j->descriptor->lazy) {
    write_word(
        j,
        format(j, "'[[initialize:%s]]' = (() => { %s.$initialize(); return true; })();",
               j->owner, j->owner));
  }
  if (!interface) {
    for (Name *n = interfaces; n; n = n->next) {
      if (j->source_visitors) {
        source_node_defaults(j, n->name);
      }
      write_word(j, class_marker(j, n->name, 0));
      write_word(j, "= true;");
    }
    if (j->class_objects) {
      /* Reflection metadata is internal. Its recursive descriptor shape is not
       * part of the instance contract a separately compiled client consumes. */
      write_word(j, format(j, "$javaClass?: unknown = %s;", class_object(j, j->owner)));
    }
    write_word(j, class_marker(j, j->owner, 1));
    write_word(j, "= true;");
  }
  if (interface) {
    for (Name *m = j->members; m; m = m->next) {
      if (m->is_static) {
        continue;
      }
      if (j->descriptor->functional) {
        j->descriptor->functional = NULL;
        break;
      }
      j->descriptor->functional = m;
    }
  }
  if (j->descriptor->outer) {
    write_word(j, format(j, "$outer: %s;", j->descriptor->outer->name));
    if (!j->descriptor->constructors) {
      write_word(j, format(j, "constructor(o: %s) { this.$outer = o; }",
                           j->descriptor->outer->name));
    }
  }
  Deferred *part = j->descriptor->deferred;
  while (!take(j, "}")) {
    if (part && part->start.token.start == j->l.token.start) {
      j->l = part->end;
      j->consumed = j->l.token.start;
      part = part->next;
    } else {
      member(j, interface);
    }
  }
  if (j->descriptor->lazy) {
    write_word(j, format(j,
                         "static $state = 0; static $initialize(): void { if "
                         "(%s.$state === 3) throw new Error('NoClassDefFoundError'); "
                         "if (%s.$state === 0) { %s.$state = 1; try {",
                         j->owner, j->owner, j->owner));
    for (int i = 0; i < j->descriptor->steps; i++) {
      write_word(j, format(j, "%s.$step%d();", j->owner, i));
    }
    write_word(j, format(j, "%s.$state = 2; } catch(e) { %s.$state = 3; throw e; } } }",
                         j->owner, j->owner));
  }
  write_word(j, "}");
  Lexer end = j->l;
  int companion = 0;
  for (part = j->descriptor->deferred; part; part = part->next) {
    if (part->nested) {
      continue;
    }
    if (!companion++) {
      write_word(j, format(j, "class $static$%s {", j->owner));
    }
    j->l = part->start;
    j->consumed = j->l.token.start;
    member(j, 0);
  }
  if (companion) {
    write_word(j, format(j, "} %sconst %s = $static$%s;", local ? "" : "export ",
                         j->owner, j->owner));
  }
  for (part = j->descriptor->deferred; part; part = part->next) {
    if (!part->nested) {
      continue;
    }
    j->l = part->start;
    j->consumed = j->l.token.start;
    modifiers(j);
    class_declaration(j, part->nested, local, NULL, 0);
  }
  j->l = end;
  j->consumed = end.token.start;
  j->owner = scope.owner;
  j->descriptor = scope.descriptor;
  j->members = scope.members;
  j->locals = scope.locals;
  j->type_parameters = scope.type_parameters;
  j->result = scope.result;
  j->in_constructor = scope.in_constructor;
  if (anonymous) {
    j->declared_types = scope.declared_types;
  }
  j->depth--;
}

/* The normal parser validates the entry signature first. Only a class with
 * no other members, inheritance or initialization and a single literal call
 * can discard both the class and the unobserved argument array. */
static Node *print_entry(Source *source, Lexer tokens) {
  token_take(&tokens, "public");
  token_take(&tokens, "final");
  if (!token_take(&tokens, "class") || tokens.token.kind != TOK_NAME ||
      token_is(&tokens, "System")) {
    return NULL;
  }
  lex_next(&tokens);
  if (!token_take(&tokens, "{")) {
    return NULL;
  }
  token_take(&tokens, "public");
  if (!token_take(&tokens, "static") || !token_take(&tokens, "void") ||
      !token_take(&tokens, "main") || !token_take(&tokens, "(") ||
      !token_take(&tokens, "String") || !token_take(&tokens, "[") ||
      !token_take(&tokens, "]") || tokens.token.kind != TOK_NAME ||
      token_is(&tokens, "System")) {
    return NULL;
  }
  lex_next(&tokens);
  if (!token_take(&tokens, ")") || !token_take(&tokens, "{")) {
    return NULL;
  }
  size_t at = tokens.token.start;
  if (!token_take(&tokens, "System") || !token_take(&tokens, ".") ||
      !token_take(&tokens, "out") || !token_take(&tokens, ".") ||
      !token_take(&tokens, "println") || !token_take(&tokens, "(")) {
    return NULL;
  }
  Token literal = tokens.token;
  const char *spelling = tokens.source->text + literal.start;
  if (literal.kind != TOK_STRING || *spelling != '"' ||
      (literal.end - literal.start >= 6 && !memcmp(spelling, "\"\"\"", 3))) {
    return NULL;
  }
  lex_next(&tokens);
  if (!token_take(&tokens, ")") || !token_take(&tokens, ";") ||
      !token_take(&tokens, "}") || !token_take(&tokens, "}") ||
      tokens.token.kind != TOK_END) {
    return NULL;
  }
  return source_print_line(source, at, literal.text, literal.text_length);
}

const char *java_calendar_source(Source *source, const char *root) {
  Java j = {.l = {.source = source}, .calendar = 1};
  if (!root || !*root) {
    source_error(source, 0, "calendar conversions require the compiler root");
  }
  write_word(
      &j, format(&j,
                 "import {java_epoch as $epoch,java_civil as $civil,java_month_length "
                 "as $monthLength} from \"%s/src/compiler/frontends/java/calendar.c\";",
                 root));
  write_word(&j, calendar_source(&j));
  emit_sdk_enums(&j);
  return j.buffer;
}

const char *java_monitor_source(void) {
  return monitors;
}

static const char jdk_profile[] = "const $androidLibcore=false; ";

const char *java_jdk_profile(void) {
  return jdk_profile;
}

const char *const *java_network_sources(void) {
  static const char *const parts[] = {network_value_support, java_point_support,
                                      java_text_support,     pipeline_support,
                                      builder_support,       NULL};
  return parts;
}

static Node *java_parse(Frontend *frontend, Source *source, const char **files,
                        size_t count, int entry) {
  (void)files, (void)count, (void)entry;
  Source *normalized = source_alloc(source->arena, sizeof *normalized);
  Java j = {.l = {.source = source, .java_literals = 1},
            .frontend = frontend,
            .original = source,
            .normalized = normalized};
  unicode_input(&j);
  next(&j);
  Lexer tokens = j.l;
  inspect_selectors(&j);
  write_word(&j, "import { print as $println } from \"ziran\";");
  if (take(&j, "package")) {
    path(&j, 0);
  }
  module_graph(&j);
  while (take(&j, "import")) {
    path(&j, 1);
  }
  qualified_imports(&j);
  if (j.l.token.kind == TOK_END) {
    error(&j, "expected class or interface");
  }
  while (j.l.token.kind != TOK_END) {
    modifiers(&j);
    if (take(&j, ";")) {
      continue;
    }
    if (take(&j, "@")) {
      annotation_interface(&j);
      if (j.class_objects) {
        class_object(&j, j.declared_types->name);
      }
      continue;
    }
    class_declaration(&j, NULL, 0, NULL, 0);
  }
  if (j.entry) {
    write_word(&j, "export function main() {");
    write_word(&j, j.entry);
    write_word(&j, j.threads ? ".main([]); $finishThreads(); }" : ".main([]); }");
  }
  if (j.view) {
    /* A static zx_view() makes the program a window, as in C. */
    write_word(
        &j, format(&j, "export function zx_view() { return %s.zx_view(); }", j.view));
  }
  /* A tag can be used solely as a getSpans filter. Register it before
   * emitting numeric and formatting helpers needed by the span class. */
  for (Name *literal = j.literals; literal; literal = literal->next) {
    Name *binding = lookup(j.declared_types, literal->name);
    int speech = speech_kind(binding ? binding->type : literal->name);
    if (speech) {
      speech_type(&j, speech);
    }
    const StyleSpan *style = style_span(&j, literal->name);
    if (style) {
      style_type(&j, style);
    }
  }
  package_imports(&j);
  archive_prepare(&j);
  xml_prepare(&j);
  if (j.logging) {
    j.calendar |= 3;
    logging_levels(&j);
    wrap(&j, 0, logging_support, "");
  }
  if (j.scan) {
    j.java_text = j.builders = j.pipelines = 1;
  }
  if (j.locales) {
    sdk_descriptor(&j, "java.util.Locale.ROOT");
    wrap(&j, 0, locale_support, "");
    wrap(&j, 0, locale_data, "");
  }
  emit_descriptors(&j);
  if (j.naming) {
    j.maps = j.sequences = 1;
    wrap(&j, 0, naming_support, "");
  }
  if (j.character_data) {
    wrap(&j, 0, character_support, "");
    wrap(&j, 0, character_data, "");
  }
  if (j.midi) {
    wrap(&j, 0, midi_support, "");
  }
  if (j.image_stream) {
    wrap(&j, 0, image_stream_support, "");
  }
  if (j.image_param) {
    wrap(&j, 0, image_param_support, "");
  }
  if (j.serial_rows) {
    wrap(&j, 0, serial_support, "");
  }
  if (j.rows) {
    j.sql_errors = j.throwables = 1;
    wrap(&j, 0, row_support, "");
  }
  if (j.dom_html) {
    for (Name *e = j.html_elements; e; e = e->next) {
      wrap(&j, 0, e->type, "");
    }
    wrap(&j, 0, dom_html_element, "");
  }
  if (j.dom_css) {
    wrap(&j, 0, dom_css_properties, "");
  }
  if (j.xml_dom) {
    wrap(&j, 0, xml_dom_support, "");
  }
  if (j.trees) {
    wrap(&j, 0, tree_support, "");
  }
  if (j.inputs) {
    wrap(&j, 0, input_support, "");
  }
  if (j.redirect || j.logging) {
    wrap(&j, 0, output_support, "");
  }
  if (j.printing) {
    j.builders = 1;
    j.numeric |= 7;
  }
  if (j.builders || j.redirect || j.logging || j.vectors) {
    wrap(&j, 0, builder_support, "");
  }
  for (Name *node = j.source_nodes; node; node = node->next) {
    wrap(&j, 0, node->type, "");
  }
  if (j.source_visitors) {
    wrap(&j, 0, java_source_references, "");
  }
  if (j.source_visitors & 4) {
    wrap(&j, 0, java_tree_scanner, "");
  }
  if (j.source_visitors & 8) {
    wrap(&j, 0, java_doctree_scanner, "");
  }
  if (j.source_visitors & 1) {
    wrap(&j, 0, java_tree_visitor, "");
  }
  if (j.source_visitors & 2) {
    wrap(&j, 0, java_doctree_visitor, "");
  }
  if (j.text_hits) {
    wrap(&j, 0, text_hit_support, "");
  }
  if (j.awt_adapters) {
    wrap(&j, 0, awt_adapter_support, "");
  }
  if (j.awt_multicast) {
    wrap(&j, 0, awt_multicast_support, "");
  }
  if (j.events || j.swing) {
    wrap(&j, 0, event_support, "");
  }
  if (j.printing) {
    class_object(&j, "javax.print.attribute.Attribute");
    wrap(&j, 0, printing_support, "");
  }
  if (j.atomics) {
    wrap(&j, 0, atomic_support, "");
  }
  if (j.styled) {
    wrap(&j, 0, styled_support, "");
  }
  if (j.swing_text) {
    wrap(&j, 0, swing_text_support, "");
  }
  if (j.swing) {
    j.awt = j.geometry = 1;
    j.numeric |= 1;
  }
  if (j.awt) {
    wrap(&j, 0, awt_support, "");
  }
  if (j.synth) {
    wrap(&j, 0, synth_support, "");
    wrap(&j, 0, synth_painter_support, "");
  }
  if (j.multi_ui) {
    j.sequences = 1;
    wrap(&j, 0, swing_multi_support, "");
  }
  if (j.swing) {
    wrap(&j, 0, swing_support, "");
  }
  if (j.images) {
    if (j.images & 2) {
      wrap(&j, 0, indexed_color_support, "");
    }
    if (j.images & 4) {
      wrap(&j, 0, component_color_support, "");
    }
    wrap(&j, 0, image_support, "");
    emit_hint_labels(&j);
  }
  if (j.rasters) {
    wrap(&j, 0, raster_support, "");
  }
  if (j.samples) {
    wrap(&j, 0, sample_support, "");
  }
  if (j.data_buffers) {
    wrap(&j, 0, data_buffer_support, "");
  }
  if (j.math_calls) {
    wrap(&j, 0, math_support, "");
  }
  if (j.big_numbers) {
    wrap(&j, 0, big_number_support, "");
  }
  if (j.amounts) {
    wrap(&j, 0, amount_support, "");
  }
  if (j.calendar) {
    const char *root = frontend->compiler_root;
    if (!root || !*root) {
      error(&j, "calendar conversions require the compiler root");
    }
    if (j.calendar & 16) {
      wrap(&j, 0, sql_date_support, "");
    }
    wrap(&j, 0, calendar_source(&j), "");
    wrap(
        &j, 0,
        format(&j,
               "import { java_epoch as $epoch, java_civil as $civil, java_month_length "
               "as $monthLength } from \"%s/src/compiler/frontends/java/calendar.c\"; ",
               root),
        "");
  }
  if (j.geometry) {
    wrap(&j, 0, geometry_support, "");
  }
  if (j.vectors) {
    wrap(&j, 0, vector_support, "");
  }
  if (j.entry_order) {
    wrap(&j, 0, entry_order_support, "");
  }
  if (j.factories) {
    wrap(&j, 0, factory_support, "");
  }
  if (j.management) {
    wrap(&j, 0, management_support, "");
  }
  if (j.maps) {
    wrap(&j, 0, map_support, "");
  }
  if (j.priority) {
    wrap(&j, 0, priority_support, "");
  }
  if (j.sequences) {
    wrap(&j, 0, sequence_support, "");
  }
  if (j.buffers) {
    wrap(&j, 0, buffer_support, "");
  }
  if (j.arrays) {
    wrap(&j, 0, arrays_support, "");
  }
  if (j.numeric) {
    const char *root = frontend->compiler_root;
    if (!root || !*root) {
      error(&j, "numeric conversions require the compiler root");
    }
    const char *names[] = {"java_f32 as $javaF32", "java_i32 as $javaI32",
                           "java_mul32 as $javaMul32"};
    for (unsigned i = 0; i < 3; i++) {
      if (j.numeric & (1u << i)) {
        wrap(&j, 0,
             format(&j,
                    "import { %s } from \"%s/src/compiler/frontends/java/numeric.c\"; ",
                    names[i], root),
             "");
      }
    }
  }
  if (j.icu_versions) {
    wrap(&j, 0, icu_version_support, "");
  }
  emit_sparse_arrays(&j);
  if (j.rs_packer) {
    wrap(&j, 0, rs_packer_objects, "");
    wrap(&j, 0, rs_packer_storage, "");
  }
  emit_rs_vectors(&j);
  emit_rs_matrices(&j);
  emit_icu_units(&j);
  if (j.segments) {
    wrap(&j, 0, segment_support, "");
  }
  emit_print_geometry(&j);
  emit_exercises(&j);
  emit_health_goals(&j);
  emit_health_units(&j);
  if (j.half) {
    wrap(&j, 0, half_values, "");
    wrap(&j, 0, half_parse, "");
    wrap(&j, 0, half_rounding, "");
    wrap(&j, 0, half_support, "");
    if (!(j.graphics & GRAPH_FLOAT)) {
      wrap(&j, 0, graphics_float_support, "");
    }
  }
  emit_graphics(&j);
  if (j.speech) {
    emit_speech(&j);
  }
  if (j.style_spans) {
    emit_style_spans(&j);
  }
  emit_rfc822(&j);
  emit_text_utils(&j);
  if (j.spans) {
    wrap(&j, 0, selection_support, "");
    wrap(&j, 0, span_mutation, "");
    wrap(&j, 0, span_support, "");
    wrap(&j, 0, format(&j, "const $allTags=%s;", class_object(&j, "Object")), "");
  }
  emit_bluetooth(&j);
  emit_view_size(&j);
  emit_sdk_enums(&j);
  emit_class_objects(&j);
  if (j.finalization) {
    finalization_roots(&j);
  }
  if (j.weak_refs) {
    wrap(&j, 0, weak_references, "");
  }
  if (j.services) {
    wrap(&j, 0, service_support, "");
  }
  if (j.functions) {
    wrap(&j, 0, function_support, "");
  }
  if (j.pipelines) {
    wrap(&j, 0, pipeline_support, "");
  }
  if (j.diagnostics) {
    wrap(&j, 0, diagnostic_support, "");
  }
  if (j.io_errors) {
    wrap(&j, 0, io_error_support, "");
  }
  if (j.util_errors) {
    wrap(&j, 0, util_error_support, "");
  }
  if (j.sql_errors) {
    wrap(&j, 0, sql_error_support, "");
  }
  if (j.xml_transform) {
    wrap(&j, 0, xml_transform_support, "");
  }
  if (j.scan) {
    wrap(&j, 0, scan_support, "");
  }
  if (j.text_format) {
    wrap(&j, 0, text_format_support, "");
  }
  if (j.xml_stax_io) {
    wrap(&j, 0, xml_stax_io_support, "");
  }
  if (j.xml_stax) {
    wrap(&j, 0, xml_stax_support, "");
  }
  if (j.xml_sax) {
    wrap(&j, 0, xml_sax_support, "");
  }
  if (j.stack_frames) {
    wrap(&j, 0, stack_frame_support, "");
  }
  if (j.detail_errors) {
    wrap(&j, 0, detail_error_support, "");
  }
  if (j.throwables) {
    wrap(&j, 0, throwable_support, "");
  }
  if (j.typed_catches) {
    wrap(&j, 0, catch_support, "");
  }
  if (j.bits) {
    wrap(&j, 0, bit_set_support, "");
  }
  if (j.hex_format) {
    wrap(&j, 0, hex_format_support, "");
  }
  if (j.java_text || (j.text_utils & (TEXT_OFFSETS | TEXT_CLASSIFY))) {
    wrap(&j, 0, java_point_support, "");
  }
  if (j.java_text) {
    wrap(&j, 0, java_text_support, "");
  }
  if (j.objects) {
    wrap(&j, 0, objects_support, "");
  }
  if (j.network_values) {
    wrap(&j, 0, network_value_support, "");
  }
  if (j.charsets) {
    wrap(&j, 0, charset_support, "");
  }
  if (j.wrappers || j.box_values) {
    wrap(&j, 0, box_values, "");
  }
  if (j.wrappers) {
    wrap(&j, 0, wrapper_support, "");
  }
  if (j.futures) {
    wrap(&j, 0, future_support, "");
  }
  if (j.synchronizers) {
    wrap(&j, 0, synchronizer_support, "");
  }
  if (j.threads) {
    wrap(&j, 0, thread_support, "");
  } else if (j.monitors) {
    wrap(&j, 0, monitors, "");
  }
  if (j.char_sequences) {
    wrap(&j, 0,
         "export interface $JavaSequence { length(): number; charAt(index: number): "
         "number; "
         "subSequence(start: number, end: number): $JavaCharSequence; toString(): "
         "string; } "
         "export type $JavaCharSequence = string | $JavaSequence; ",
         "");
  }
  if (j.auto_closeable) {
    wrap(&j, 0, "interface AutoCloseable { close(): void; } ", "");
  }
  if (j.calendar || j.network_values || j.xml_sax) {
    wrap(&j, 0,
         java_profile() == JAVA_ANDROID_SOURCE ? "const $androidLibcore=true; "
                                               : jdk_profile,
         "");
  }
  *normalized = (Source){source->path, j.buffer, j.length, source->arena};
  Node *root = source_parse(normalized, 0);
  java_assignments(root);
  if (j.entry && !j.redirect && !frontend->modules->next) {
    Node *line = print_entry(source, tokens);
    if (line) {
      return line;
    }
  }
  return root;
}

const Language java_language = {.parse = java_parse};
