/* Kotlin syntax is normalized in the compiler arena before binding. No host
 * Kotlin compiler, JVM or source text is required to execute the image. */
#include "parser.h"
#include "../../shared/jvm/jvm.h"
#include "../../../platform/files.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef const char *Text;

/* Primitive types share the normalized number type. Keep their arithmetic
 * category until Kotlin operator selection is complete. */
typedef enum { NON_NUMERIC, INTEGER, WIDE_INTEGER, SINGLE, FLOATING } Numeric;

/* The numeric kinds shared by every `a to b` read since the count was reset. */
typedef struct {
  unsigned count, mixed;
  Numeric part[2];
} PairKinds;

/* Unsuffixed integer literals above Int.MAX_VALUE have type Long. Check the
 * magnitude before lowering the token, including Kotlin digit separators. */
static Numeric integer_literal_kind(Text token) {
  unsigned radix = 10, magnitude = 0;
  if (*token == '0' && token[1] && strchr("xXbB", token[1])) {
    radix = strchr("xX", token[1]) ? 16 : 2;
    token += 2;
  }
  for (; *token; token++) {
    unsigned char c = (unsigned char)*token;
    if (c == '_') {
      continue;
    }
    unsigned value = isdigit(c) ? c - '0' : tolower(c) - 'a' + 10;
    if (magnitude > (2147483647u - value) / radix) {
      return WIDE_INTEGER;
    }
    magnitude = magnitude * radix + value;
  }
  return INTEGER;
}

static Numeric numeric_type(Text name) {
  if (!strcmp(name, "Int") || !strcmp(name, "Byte") || !strcmp(name, "Short")) {
    return INTEGER;
  }
  if (!strcmp(name, "Long")) {
    return WIDE_INTEGER;
  }
  if (!strcmp(name, "Float")) {
    return SINGLE;
  }
  if (!strcmp(name, "Double")) {
    return FLOATING;
  }
  return NON_NUMERIC;
}

typedef struct Name {
  Text name;
  struct Name *next;
  Numeric numeric, callback_result;
  Text declared_type, access, slots, parameters, element_type;
  unsigned component, required_args, fixed_args;
  int variadic, signature_known;
  int content, pending_init, suspends, nullable;
} Name;

typedef struct Binding {
  Text name, value;
  struct Binding *next;
} Binding;

typedef struct {
  Source *src;
  const char *compiler_root;
  size_t pos, start;
  int newline;
  Text token, lambda_label;
  Name *cache_outer, *cache_inputs;
  int cached_spacer;
  Name *return_targets;
  Text function_exit;
  int in_use, use_used, serializable_used;
  int filter_input;
  int json_used, sequence_used, in_sequence, builder_used, effect_used, snackbar_used,
      list_state_used, picker_used;
  unsigned depth, method_arity;
  Name *fields, *locals, *enum_entries, *wildcards;
  Text enum_owner;
  unsigned init_depth;
  Text class_label, extension_label;
  int volatile_member, activity_star, activity_receiver, activity_entry, has_main;
  int ranges, sum, receiver, division, group_by, map_used;
  int coerce, substring, narrow, list_init;
  int number_format, decimal, char_predicate, count_matching, pair, uri, android_uri,
      result;
  Text uri_import, random_import;
  int random_used, local_delegates;
  Name *properties, *composables;
  int coroutine_star, lazy_star, lazy_builder, material_star, layout_star,
      layout_receiver, collecting, check_any_members;
  Text room_tables;
  int room_version, room_open, datastore_used, android_context;
  int camera_used, android_view_used;
  int health_used, barcode_used, digest_used, byte_transform;
  int background_used;
  int uuid_used, utf8_used, intent_used, broadcast_used, alarm_used, notification_used,
      power_used, media_used, sensors_used, shortcut_used;
  int room_dao, room_star, room_entity, time_star, calendar, zoned_time, monitor_used,
      monitor_annotation;
  int lifecycle_used, flow_collect_used, content_access_used, activity_launcher_used,
      activity_result_used, permission_used, resume_used, scroll_used, compose_star,
      saveable_star, compose_used, box_used, flow_used, button_used, field_used,
      material_used, dialog_used, rendering, compose_annotation, hidden_function;
  size_t unit_if;
  Name *results, *suspending;
  Numeric selector_kind;
  int location_used;
  int blocking_used, zip_used;
  int ble_used, jobs_used, https_used, files_used, gatt_used, bytes_used, pcm_used;
  int suspend_modifier, in_suspend, coroutine_used, mutex_used, exception_types;
  int equality_used, state_flow_used;
  Numeric receiver_kind;
  Name *extensions, *getters, *annotations, *extension_getters, *class_methods;
  struct ClassLiteral *literals;
  Name *property_keys, *function_keys;
  Binding *type_imports, *source_types, *data_fields, *method_params;
  Binding *imports, *interfaces, *constructors;
  Text backing, reified;
  Name *reified_functions;

  unsigned serial;
  Binding *private_names;
  /* Generated identifiers and bundled files declared with zxImage. */
  Binding *images;
  Text package_name;
  Binding *android_receivers, *android_services, *android_activities,
      *intent_data_classes, *enum_classes;
  Text android_application, android_application_name;
  size_t private_position;
  unsigned file_id;
  Name *class_outer_locals, *maps_of_lists, *map_flows, *map_states;
  Binding *element_types;
  PairKinds pairs;
  Binding *number_types;
  Numeric lambda_kind;
  int char_items;
  Name *declarations, *references, *map_expressions, *list_expressions;
  Name *digests, *byte_arrays, *async_expressions, *color_expressions;
  Name *set_expressions, *char_arrays, *intent_expressions, *wake_locks, *media_players,
      *notification_builders, *string_expressions, *text_flows, *list_maps,
      *char_expressions;
} Parser;

static Text fmt(Parser *p, Text format, ...) {
  va_list a;
  va_start(a, format);
  int n = vsnprintf(NULL, 0, format, a);
  va_end(a);
  if (n < 0) {
    source_error(p->src, p->start, "invalid Kotlin expression");
  }
  char *s = source_alloc(p->src->arena, (size_t)n + 1);
  va_start(a, format);
  vsnprintf(s, (size_t)n + 1, format, a);
  va_end(a);
  return s;
}

#include "characters.h"
#include "decimal.h"
#include "floats.h"
#include "random.h"

static void bind_name(Parser *p, Name **list, Text name) {
  Name *n = source_alloc(p->src->arena, sizeof *n);
  *n = (Name){.name = name, .next = *list, .numeric = NON_NUMERIC};
  *list = n;
}

static Name *find_name(Name *list, Text name) {
  for (; list; list = list->next) {
    if (!strcmp(name, list->name)) {
      return list;
    }
  }
  return NULL;
}

static int has(Name *list, Text name) {
  return find_name(list, name) != NULL;
}

static void associate(Parser *p, Binding **head, Text name, Text value) {
  Binding *b = source_alloc(p->src->arena, sizeof *b);
  *b = (Binding){name, value, *head};
  *head = b;
}

static Text lookup(Binding *b, Text key) {
  for (; b; b = b->next) {
    if (!strcmp(b->name, key)) {
      return b->value;
    }
  }
  return NULL;
}

static int letter(unsigned char c) {
  return isalpha(c) || c == '_' || c >= 128;
}

static int digit(unsigned char c) {
  return isdigit(c);
}

/* Kotlin accepts Unicode letters and decimal digits after an identifier's
 * first character. In a string template the next scalar can be literal text. */
#include "identifier_ranges.h"

static size_t identifier_end(Text s, size_t i) {
  for (;;) {
    unsigned c = (unsigned char)s[i];
    if (c < 128) {
      if (!letter(c) && !digit(c)) {
        return i;
      }
      ++i;
      continue;
    }
    if (c < 0xc2 || c > 0xf4) {
      return i;
    }
    unsigned width = c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    unsigned scalar = c & (0x7f >> width);
    for (unsigned j = 1; j < width; j++) {
      unsigned tail = (unsigned char)s[i + j];
      if ((tail & 0xc0) != 0x80) {
        return i;
      }
      scalar = (scalar << 6) | (tail & 63);
    }
    if ((width == 3 && scalar < 0x800) || (width == 4 && scalar < 0x10000)) {
      return i;
    }
    size_t lo = 0, hi = sizeof identifier_ranges / sizeof identifier_ranges[0];
    while (lo < hi) {
      size_t mid = lo + (hi - lo) / 2;
      if (identifier_ranges[mid][1] < scalar) {
        lo = mid + 1;
      } else {
        hi = mid;
      }
    }
    if (lo == sizeof identifier_ranges / sizeof identifier_ranges[0] ||
        identifier_ranges[lo][0] > scalar) {
      return i;
    }
    i += width;
  }
}

static void enter(Parser *p);
static Text next(Parser *p);

/* A template expression uses Kotlin tokens, including nested strings and
 * comments. Only its matching brace returns to the outer literal. */
static size_t string_end(Parser *p) {
  Text s = p->src->text;
  char quote = s[p->start];
  int raw = !strncmp(s + p->start, "\"\"\"", 3);
  size_t i = p->start + (raw ? 3 : 1);
  while (s[i]) {
    if (s[i] == quote && (!raw || (s[i + 1] == quote && s[i + 2] == quote))) {
      return i + (raw ? 3 : 1);
    }
    if (!raw && s[i] == '\\' && s[i + 1]) {
      i += 2;
    } else if (quote == '"' && s[i] == '$' && s[i + 1] == '{') {
      Parser q = *p;
      enter(&q);
      q.pos = i + 2;
      unsigned level = 1;
      while (level) {
        next(&q);
        if (!*q.token) {
          source_error(p->src, i, "unfinished template");
        }
        if (!strcmp(q.token, "{")) {
          level++;
        } else if (!strcmp(q.token, "}")) {
          level--;
        }
      }
      i = q.pos;
    } else {
      i++;
    }
  }
  source_error(p->src, p->start, raw ? "unfinished raw string" : "unfinished string");
}

static Text next(Parser *p) {
  Text old = p->token, s = p->src->text;
  size_t i = p->pos;
  for (;;) {
    while (isspace((unsigned char)s[i])) {
      i++;
    }
    if (!strncmp(s + i, "//", 2)) {
      while (s[i] && s[i] != '\n') {
        i++;
      }
    } else if (!strncmp(s + i, "/*", 2)) {
      unsigned depth = 1;
      i += 2;
      while (depth) {
        if (!s[i]) {
          source_error(p->src, i, "unfinished comment");
        }
        if (!strncmp(s + i, "/*", 2)) {
          depth++;
          i += 2;
        } else if (!strncmp(s + i, "*/", 2)) {
          depth--;
          i += 2;
        } else {
          i++;
        }
      }
    } else {
      break;
    }
  }
  p->newline = memchr(s + p->pos, '\n', i - p->pos) != NULL;
  p->start = i;
  char c = s[i];
  if (c) {
    i++;
  }
  if (c == '`') {
    size_t begin = i;
    while (letter(s[i]) || digit(s[i])) {
      i++;
    }
    if (i == begin || s[i] != '`') {
      source_error(p->src, p->start, "invalid quoted identifier");
    }
    p->token = fmt(p, "_kt_%.*s", (int)(i - begin), s + begin);
    p->pos = i + 1;
    return old;
  } else if (letter(c)) {
    i = identifier_end(s, p->start);
    if (i == p->start) {
      source_error(p->src, i, "invalid identifier character");
    }
  } else if (digit(c) || (c == '.' && digit(s[i]))) {
    if (c == '0' && strchr("xXbB", s[i]) && s[i]) {
      i++;
      while (isxdigit((unsigned char)s[i]) || s[i] == '_') {
        i++;
      }
    } else {
      while (digit(s[i]) || s[i] == '_') {
        i++;
      }
      if (c != '.' && s[i] == '.' && digit(s[i + 1])) {
        i++;
        while (digit(s[i])) {
          i++;
        }
      }
      if (s[i] == 'e' || s[i] == 'E') {
        i++;
        if (s[i] == '+' || s[i] == '-') {
          i++;
        }
        while (digit(s[i])) {
          i++;
        }
      }
      if (s[i] == 'F' || s[i] == 'f') {
        i++;
      }
    }
    if (s[i] == 'L') {
      i++;
    }
  } else if (c == '"' || c == '\'') {
    i = string_end(p);
  } else if (c == '!' && (!strncmp(s + i, "in", 2) || !strncmp(s + i, "is", 2)) &&
             !letter(s[i + 2]) && !digit(s[i + 2])) {
    i += 2;
  } else if (c) {
    static Text const ops[] = {"..<", "===", "!==", "..", "?:", "?.", "!!", "++",
                               "--",  "==",  "!=",  "<=", ">=", "&&", "||", "+=",
                               "-=",  "*=",  "/=",  "%=", "->", NULL};
    for (int k = 0; ops[k]; k++) {
      if (!strncmp(s + p->start, ops[k], strlen(ops[k]))) {
        i = p->start + strlen(ops[k]);
        break;
      }
    }
  }
  p->pos = i;
  p->token = source_text(p->src->arena, s + p->start, i - p->start);
  return old;
}

static int at(Parser *p, Text s) {
  return !strcmp(p->token, s);
}

static int take(Parser *p, Text s) {
  if (!at(p, s)) {
    return 0;
  }
  next(p);
  return 1;
}

static void need(Parser *p, Text s) {
  if (!take(p, s)) {
    source_error(p->src, p->start, "expected '%s', found '%s'", s, p->token);
  }
}

static Text name(Parser *p) {
  if (!letter(*p->token)) {
    source_error(p->src, p->start, "expected identifier");
  }
  if (p->private_position && p->start == p->private_position) {
    Text renamed = lookup(p->private_names, p->token);
    if (renamed) {
      next(p);
      return renamed;
    }
  }
  return next(p);
}

static void enter(Parser *p) {
  if (++p->depth > 200) {
    source_error(p->src, p->start, "Kotlin nesting limit");
  }
}

static Text typed_expr(Parser *, int, Numeric *);

static Text expr(Parser *p, int min) {
  Numeric ignored;
  return typed_expr(p, min, &ignored);
}

static Text block(Parser *);
static Text statement(Parser *);
static Text property_value_type(Parser *, Text);

typedef enum { TOP_FUNCTION, METHOD, ANONYMOUS_FUNCTION, LOCAL_FUNCTION } FunctionKind;

static Text function(Parser *, FunctionKind);

static Text qualified(Parser *p) {
  Text n = name(p);
  while (take(p, ".")) {
    if (take(p, "*")) {
      return "*";
    }
    n = name(p);
  }
  return n;
}

/* Source annotations are checked as metadata. Their arguments do not execute
 * as part of the annotated function or property. */
static int runtime_symbol(Parser *p, Text n, Text symbol) {
  const char prefix[] = "androidx.compose.runtime.";
  Text path = lookup(p->type_imports, n);
  if (!path && strchr(n, '.')) {
    path = n;
  }
  if (path) {
    return !strncmp(path, prefix, sizeof prefix - 1) &&
           !strcmp(path + sizeof prefix - 1, symbol);
  }
  return p->compose_star && !strcmp(n, symbol) && !has(p->annotations, n) &&
         !has(p->results, n);
}

#include "room.h"
#include "room_database.h"

static void annotation_item(Parser *p) {
  Text n = qualified(p);
  /* OptIn arguments are compile-time marker classes. Resolve them here so
   * a missing marker cannot become a runtime Java class literal. */
  Text annotation_path = lookup(p->type_imports, n);
  if (annotation_path ? !strcmp(annotation_path, "kotlin.OptIn")
                      : !strcmp(n, "OptIn")) {
    need(p, "(");
    do {
      Text marker = name(p), path = lookup(p->type_imports, marker);
      while (take(p, ".")) {
        marker = fmt(p, "%s.%s", marker, name(p));
        path = marker;
      }
      if (!(path ? (!strcmp(
                        path,
                        "androidx.compose.foundation.layout.ExperimentalLayoutApi") ||
                    !strcmp(path, "kotlinx.coroutines.ExperimentalCoroutinesApi"))
                 : ((p->layout_star && !strcmp(marker, "ExperimentalLayoutApi")) ||
                    (p->coroutine_star &&
                     !strcmp(marker, "ExperimentalCoroutinesApi"))))) {
        source_error(p->src, p->start, "unresolved opt-in marker %s", marker);
      }
      need(p, ":");
      need(p, ":");
      need(p, "class");
    } while (take(p, ",") && !at(p, ")"));
    need(p, ")");
    return;
  }
  if (annotation_path ? !strcmp(annotation_path, "kotlin.jvm.Synchronized")
                      : (!strcmp(n, "Synchronized") && !has(p->annotations, n))) {
    if (p->monitor_annotation ||
        (!at(p, "fun") && !at(p, "private") && !at(p, "public") && !at(p, "internal") &&
         !at(p, "override"))) {
      source_error(p->src, p->start, "expected synchronized method");
    }
    p->monitor_annotation = 1;
    return;
  }
  if (annotation_path ? (!strcmp(annotation_path, "kotlin.jvm.Volatile") ||
                         !strcmp(annotation_path, "kotlin.concurrent.Volatile"))
                      : (!strcmp(n, "Volatile") && !has(p->annotations, n))) {
    Parser look = *p;
    while (take(&look, "private") || take(&look, "internal") || take(&look, "public")) {
    }
    if (!p->class_label || p->volatile_member || !at(&look, "var")) {
      source_error(p->src, p->start, "expected mutable volatile member");
    }
    p->volatile_member = 1;
    return;
  }
  /* Throws describes the JVM signature. ZX exceptions propagate directly. */
  if (annotation_path ? !strcmp(annotation_path, "kotlin.jvm.Throws")
                      : (!strcmp(n, "Throws") && !has(p->annotations, n))) {
    need(p, "(");
    do {
      Text exception = qualified(p), path = lookup(p->type_imports, exception);
      if (path) {
        exception = path;
      }
      if (strcmp(exception, "java.io.IOException") &&
          strcmp(exception, "java.lang.SecurityException") &&
          strcmp(exception, "SecurityException") &&
          strcmp(exception, "IllegalArgumentException") &&
          strcmp(exception, "IllegalStateException") &&
          strcmp(exception, "Exception")) {
        source_error(p->src, p->start, "unsupported Throws exception %s", exception);
      }
      need(p, ":");
      need(p, ":");
      need(p, "class");
    } while (take(p, ",") && !at(p, ")"));
    need(p, ")");
    Parser look = *p;
    while (take(&look, "private") || take(&look, "public") || take(&look, "internal") ||
           take(&look, "override")) {
    }
    if (!at(&look, "fun")) {
      source_error(p->src, p->start, "expected function after Throws");
    }
    return;
  }
  if (room_symbol(p, n, "Database")) {
    room_database_annotation(p);
    return;
  }
  if (room_symbol(p, n, "Dao")) {
    if (!at(p, "interface")) {
      source_error(p->src, p->start, "expected Room interface");
    }
    p->room_dao = 1;
    return;
  }
  if (room_symbol(p, n, "Entity")) {
    if (p->room_entity) {
      source_error(p->src, p->start, "duplicate Room entity");
    }
    p->room_entity = 1;
    if (take(p, "(")) {
      need(p, ")");
    }
    if (!at(p, "data") && !at(p, "class") && !at(p, "internal") && !at(p, "private") &&
        !at(p, "public")) {
      source_error(p->src, p->start, "expected Room entity class");
    }
    return;
  }
  if (runtime_symbol(p, n, "Composable")) {
    p->compose_annotation = 1;
    return;
  }
  int lint =
      !strcmp(n, "android.annotation.SuppressLint") ||
      (annotation_path && !strcmp(annotation_path, "android.annotation.SuppressLint"));
  if (!lint && !has(p->annotations, n) && strcmp(n, "Suppress") &&
      strcmp(n, "Deprecated") && strcmp(n, "Target") && strcmp(n, "Retention") &&
      strcmp(n, "JvmName") && strcmp(n, "JvmStatic") && strcmp(n, "MustBeDocumented") &&
      strcmp(n, "Repeatable")) {
    source_error(p->src, p->start, "unsupported Kotlin annotation %s", n);
  }
  if (take(p, "(")) {
    while (!take(p, ")")) {
      expr(p, 0);
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
  }
}

static void annotations(Parser *p) {
  while (take(p, "@")) {
    if (letter(*p->token)) {
      Parser q = *p;
      next(&q);
      if (at(&q, ":")) {
        name(p);
        need(p, ":");
      }
    }
    if (take(p, "[")) {
      do {
        annotation_item(p);
      } while (!take(p, "]"));
    } else {
      annotation_item(p);
    }
  }
}

#include "zoned_time.h"
#include "android_pcm.h"
#include "android_gatt.h"
#include "android_ble.h"
#include "android_location.h"
#include "android_camera.h"
#include "android_barcode.h"
#include "android_health.h"
#include "android_calendar.h"
#include "android_background.h"
#include "android_context.h"
#include "android_receivers.h"
#include "android_services.h"
#include "android_activities.h"
#include "android_alarms.h"
#include "android_power.h"
#include "android_player.h"
#include "android_sensors.h"
#include "android_notifications.h"
#include "android_shortcuts.h"
#include "private_files.h"
#include "jobs.h"
#include "java_values.h"
#include "https.h"
#include "tls.h"

static Text state_flow_type(Parser *, Text, Text);

static Text type_with_result(Parser *p, Numeric *callback_result);

static Text type(Parser *p) {
  return type_with_result(p, NULL);
}

static Text type_with_result(Parser *p, Numeric *callback_result) {
  enter(p);
  annotations(p);
  if (p->compose_annotation) {
    source_error(p->src, p->start, "unsupported composable function type");
  }
  if (take(p, "*")) {
    p->depth--;
    return "any";
  }
  if (take(p, "suspend")) {
    if (!at(p, "(")) {
      source_error(p->src, p->start, "expected suspend function type");
    }
    type(p);
    p->depth--;
    return "any";
  }
  int projected = take(p, "out") || take(p, "in");
  if (take(p, "(")) {
    Text single = NULL;
    Text args = "";
    int index = 0;
    while (!take(p, ")")) {
      Text t = type(p);
      single = t;
      args = fmt(p, "%s%sarg%d:%s", args, index ? "," : "", index, t);
      index++;
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
    if (index == 1 && !at(p, "->")) {
      p->depth--;
      if (take(p, "&")) {
        need(p, "Any");
        return fmt(p, "%s & {}", single);
      }
      return take(p, "?") ? fmt(p, "(%s)|null", single) : single;
    }
    need(p, "->");
    if (callback_result) {
      *callback_result = numeric_type(p->token);
    }
    Text result = type(p);
    p->depth--;
    return fmt(p, "(%s)=>%s", args, result);
  }
  Text n = name(p);
  Text local = lookup(p->private_names, n);
  if (local) {
    n = local;
  }
  while (at(p, ".")) {
    Parser look = *p;
    next(&look);
    if (!letter(*look.token)) {
      break;
    }
    *p = look;
    n = fmt(p, "%s.%s", n, name(p));
  }
  Text t = n;
  Text imported_type = lookup(p->type_imports, n);
  if (!lookup(p->source_types, n) &&
      (imported_type
           ? !strcmp(imported_type, "kotlinx.coroutines.sync.Mutex")
           : !strcmp(n, "Mutex") && has(p->wildcards, "kotlinx.coroutines.sync."))) {
    p->mutex_used = 1;
    t = "$KMutex";
  }
  if (coroutine_symbol(p, n, imported_type, "Job") ||
      coroutine_symbol(p, n, imported_type, "CompletableJob")) {
    p->jobs_used = 1;
    t = "$KJob";
  } else if (coroutine_symbol(p, n, imported_type, "CoroutineScope")) {
    p->jobs_used = 1;
    t = "$KScope";
  }
  if (!strcmp(n, "androidx.lifecycle.Lifecycle.State") ||
      (!strcmp(n, "Lifecycle.State") && ((lookup(p->type_imports, "Lifecycle") &&
                                          !strcmp(lookup(p->type_imports, "Lifecycle"),
                                                  "androidx.lifecycle.Lifecycle")) ||
                                         has(p->wildcards, "androidx.lifecycle.")))) {
    p->state_flow_used = p->lifecycle_used = 1;
    t = "$KLifeState";
  }
  if (!lookup(p->source_types, n)) {
    Text stream = lookup(p->type_imports, n);
    if (!strcmp(stream ? stream : n, "java.nio.ByteBuffer")) {
      p->bytes_used = 1;
      t = "$KByteBuffer";
    }
    if (!strcmp(stream ? stream : n, "java.io.DataInputStream")) {
      p->bytes_used = 1;
      t = "$KDataInputStream";
    }
    int input = stream
                    ? !strcmp(stream, "java.io.InputStream")
                    : !strcmp(n, "java.io.InputStream") ||
                          (!strcmp(n, "InputStream") && has(p->wildcards, "java.io."));
    int output =
        stream ? !strcmp(stream, "java.io.OutputStream")
               : !strcmp(n, "java.io.OutputStream") ||
                     (!strcmp(n, "OutputStream") && has(p->wildcards, "java.io."));
    if (input || output) {
      t = input ? "{read:(buffer?:number[],offset?:number,length?:number)=>number,"
                  "bufferedReader:()=>any,buffered:()=>any,close:()=>void}"
                : "{write:(data:any,offset?:number,length?:number)=>void,"
                  "bufferedWriter:()=>any,close:()=>void}";
    }
  }
  Text android_type = android_context_type(p, n);
  if (android_type) {
    t = android_type;
  }
  if (kotlin_uuid(p, n, imported_type)) {
    t = "$KUUID";
  }
  Text time_type = kotlin_time_type(p, n, imported_type);
  if (time_type) {
    t = time_type;
  }
  if ((imported_type && !strcmp(imported_type, "java.time.LocalDate")) ||
      (!imported_type && p->time_star && !strcmp(n, "LocalDate") &&
       !lookup(p->source_types, n))) {
    p->calendar = 1;
    t = "$Calendar";
  }
  if (imported_type && !strcmp(imported_type, "android.net.Uri")) {
    p->android_uri = 1;
    t = "$AndroidUri";
  }
  if (p->random_import && !strcmp(n, p->random_import)) {
    p->random_used = 1;
    t = "$KRandom";
  }
  if (take(p, "<")) {
    Text item = type(p);
    if (imported_type && !strcmp(imported_type, "androidx.lifecycle.LiveData") &&
        !strcmp(item, "$KCameraState")) {
      t = "$KCameraLiveData<$KCameraState>";
    } else if (!strcmp(n, "KProperty") && lookup(p->type_imports, n) &&
               !strcmp(lookup(p->type_imports, n), "kotlin.reflect.KProperty")) {
      t = "{name:string}";
    } else if (!strcmp(n, "Pair")) {
      need(p, ",");
      Text second = type(p);
      p->pair = 1;
      t = fmt(p, "$Pair<%s,%s>", item, second);
    } else {
      while (take(p, ",")) {
        Text arg = type(p);
        item = fmt(p, "%s,%s", item, arg);
      }
      if (!strcmp(n, "Array") || !strcmp(n, "List") || !strcmp(n, "MutableList") ||
          !strcmp(n, "Collection") || !strcmp(n, "Set") || !strcmp(n, "MutableSet")) {
        /* List<T?> is an array of nullable elements, not a union with null[]. */
        t = fmt(p, strchr(item, '|') || strstr(item, "=>") ? "(%s)[]" : "%s[]", item);
      } else if ((!strcmp(n, "Map") || !strcmp(n, "MutableMap") ||
                  !strcmp(n, "LinkedHashMap")) &&
                 !lookup(p->source_types, n) && !imported_type) {
        p->map_used = 1;
        t = fmt(p, "$KMap<%s>", item);
      } else if (coroutine_symbol(p, n, imported_type, "Deferred") ||
                 coroutine_symbol(p, n, imported_type, "CompletableDeferred")) {
        p->jobs_used = 1;
        t = "$KDeferred";
      } else if (!lookup(p->source_types, n) &&
                 (imported_type
                      ? !strcmp(imported_type, "kotlinx.coroutines.flow.Flow")
                      : !strcmp(n, "kotlinx.coroutines.flow.Flow") ||
                            (!strcmp(n, "Flow") &&
                             has(p->wildcards, "kotlinx.coroutines.flow.")))) {
        p->state_flow_used = 1;
        t = fmt(p, "$KFlow<%s>", item);
      } else if ((t = state_flow_type(p, n, item))) {
        /* Resolved a kotlinx.coroutines.flow type. */
      } else if (!strcmp(n, "Sequence") && !lookup(p->source_types, n)) {
        p->sequence_used = 1;
        t = fmt(p, "$Sequence<%s>", item);
      } else {
        t = fmt(p, "%s<%s>", n, item);
      }
    }
    need(p, ">");
  } else if (!strcmp(n, "Boolean")) {
    t = "boolean";
  } else if (!strcmp(n, "String") || !strcmp(n, "Char")) {
    t = "string";
  } else if (!strcmp(n, "Unit")) {
    t = "void";
  } else if (!strcmp(n, "Any")) {
    t = "any";
  } else if (!strcmp(n, "Int") || !strcmp(n, "Double") || !strcmp(n, "Float") ||
             !strcmp(n, "Short") || !strcmp(n, "Long") || !strcmp(n, "Byte")) {
    t = "number";
  } else if (strlen(n) >= 5 && !strcmp(n + strlen(n) - 5, "Array")) {
    t = "number[]";
  }
  if (!strcmp(n, "Continuation") && lookup(p->type_imports, n) &&
      !strcmp(lookup(p->type_imports, n), "kotlin.coroutines.Continuation")) {
    p->coroutine_used = 1;
  }
  if (!lookup(p->source_types, n)) {
    if (!strcmp(imported_type ? imported_type : n,
                "androidx.compose.foundation.layout.PaddingValues") ||
        (!imported_type && p->layout_star && !strcmp(n, "PaddingValues"))) {
      t = "{left:number|(()=>number),right:number|(()=>number),"
          "top:number|(()=>number),bottom:number|(()=>number)}";
    }
    if (!strcmp(imported_type ? imported_type : n,
                "androidx.compose.ui.graphics.vector.ImageVector") ||
        (!imported_type && !strcmp(n, "ImageVector") &&
         has(p->wildcards, "androidx.compose.ui.graphics.vector."))) {
      t = "string[]";
    }
    if (!strcmp(imported_type ? imported_type : n,
                "androidx.compose.ui.graphics.Color") ||
        (!imported_type && !strcmp(n, "Color") &&
         has(p->wildcards, "androidx.compose.ui.graphics."))) {
      t = "number";
    }
    if (!strcmp(n, "java.io.Serializable") ||
        (imported_type && !strcmp(imported_type, "java.io.Serializable"))) {
      p->serializable_used = 1;
      t = "$KSerializable";
    }
    if (!strcmp(imported_type ? imported_type : n,
                "javax.net.ssl.HttpsURLConnection") ||
        (!imported_type && !strcmp(n, "HttpsURLConnection") &&
         has(p->wildcards, "javax.net.ssl."))) {
      p->https_used |= 1;
      t = "$KHttpsConnection";
    }
    Text tls = tls_type(p, n, imported_type);
    if (tls) {
      t = tls;
    }
    if (imported_type && !strcmp(imported_type, "java.io.IOException")) {
      p->exception_types |= 4;
      t = "IOException";
    }
    if ((!imported_type && !strcmp(n, "SecurityException")) ||
        (imported_type && !strcmp(imported_type, "java.lang.SecurityException"))) {
      p->exception_types |= 8;
      t = "SecurityException";
    }
    if (!strcmp(n, "IllegalArgumentException")) {
      p->exception_types |= 1;
    }
    if (!strcmp(n, "IllegalStateException")) {
      p->exception_types |= 2;
    } else if (!strcmp(n, "NoSuchElementException")) {
      p->exception_types |= 16;
    }
  }
  if (projected && at(p, "&")) {
    source_error(p->src, p->start, "invalid projected intersection");
  }
  if (take(p, "&")) {
    need(p, "Any");
    t = fmt(p, "%s & {}", t);
  }
  if (take(p, "?")) {
    t = fmt(p, "%s|null", t);
  }
  p->depth--;
  return t;
}

static Text parameters(Parser *p) {
  if (!take(p, "<")) {
    return "";
  }
  Text list = "";
  do {
    annotations(p);
    int reify = take(p, "reified");
    if (!reify && !take(p, "out")) {
      take(p, "in");
    }
    Text n = name(p);
    if (reify) {
      p->reified = n;
    }
    Text constraint = take(p, ":") ? fmt(p, " extends %s", type(p)) : "";
    list = fmt(p, "%s%s%s%s", list, *list ? "," : "", n, constraint);
  } while (take(p, ","));
  need(p, ">");
  return fmt(p, "<%s>", list);
}

static Text constraints(Parser *p, Text generic) {
  if (!take(p, "where")) {
    return generic;
  }
  Text result = "";
  do {
    Text n = name(p);
    need(p, ":");
    Text t = type(p);
    if (!strstr(generic, n)) {
      source_error(p->src, p->start, "unknown type parameter %s", n);
    }
    result = fmt(p, "%s%s%s extends %s", result, *result ? "," : "", n, t);
  } while (take(p, ","));
  return fmt(p, "<%s>", result);
}

enum {
  INLINE_ITERATION = -1,
  SUSPEND_LAMBDA = -2,
  NOTIFICATION_LAMBDA = -3,
  WAKE_LOCK_LAMBDA = -4,
  GRANT_LAMBDA = -21,
  GRANTS_LAMBDA = -22,
  EDITOR_LAMBDA = -24,
  INTENT_LAMBDA = -20,
  CHAR_ARRAY_LAMBDA = -23,
  MEDIA_LAMBDA = -5,
  DRAW_LAMBDA = -6,
  DISPOSABLE_LAMBDA = -7,
  CLEANUP_LAMBDA = -8,
  RESUME_LAMBDA = -9,
  START_LAMBDA = -13,
  TAP_LAMBDA = -10,
  DRAG_LAMBDA = -11,
  STRING_BUILDER_LAMBDA = -12
};

static Text named_lambda(Parser *, int, Text);

/* Preserve suspension at each parameter position, including forward calls
 * from another member of the same class. */
static Text signature_slots(Parser look, Text *names) {
  if (!take(&look, "(")) {
    return "";
  }
  Text result = "";
  int depth = 0, slot = 0;
  Text previous = "";
  while (*look.token) {
    if (!depth && at(&look, ")")) {
      break;
    }
    if (!depth && take(&look, ",")) {
      slot = 0;
      continue;
    }
    if (!depth && !slot && take(&look, ":")) {
      if (names) {
        *names = fmt(&look, "%s%s,", *names, previous);
      }
      result = fmt(&look, "%s%s", result,
                   at(&look, "suspend") ? "s"
                   : at(&look, "(")     ? "f"
                                        : "v");
      slot = 1;
      continue;
    }
    if (!depth && slot && at(&look, "=") && *result) {
      /* Keep callback kind when a default also makes the slot optional. */
      int last = (int)strlen(result) - 1;
      char kind = result[last] == 'f' ? 'F' : result[last] == 's' ? 'S' : 'd';
      result = fmt(&look, "%.*s%c", last, result, kind);
    }
    if (at(&look, "(") || at(&look, "[") || at(&look, "{") || at(&look, "<")) {
      depth++;
    }
    if (at(&look, ")") || at(&look, "]") || at(&look, "}") || at(&look, ">")) {
      if (!depth) {
        break;
      }
      depth--;
    }
    previous = next(&look);
  }
  return result;
}

static Text callback_slots(Parser look) {
  return signature_slots(look, NULL);
}

static Text argument_slots(Parser *p, Text label) {
  if (!label) {
    return "";
  }
  Name *entry = !strncmp(label, "this.", 5) ? find_name(p->fields, label + 5)
                                            : find_name(p->results, label);
  if (!entry && strchr(label, '.')) {
    entry = find_name(p->properties, label);
  }
  return entry && entry->slots ? entry->slots : "";
}

static Text counted_arguments(Parser *p, Text label, unsigned *count) {
  need(p, "(");
  Text args = "", slots = argument_slots(p, label);
  Text params =
      label ? lookup(p->method_params, !strncmp(label, "this.", 5) && p->class_label
                                           ? fmt(p, "%s.%s", p->class_label, label + 5)
                                           : label)
            : NULL;
  while (!take(p, ")")) {
    if (count) {
      ++*count;
    }
    if (params && *params) {
      Text end = strchr(params, ',');
      Parser look = *p;
      Text key = letter(*look.token) ? next(&look) : NULL;
      if (key && take(&look, "=")) {
        while (end && ((size_t)(end - params) != strlen(key) ||
                       strncmp(key, params, end - params))) {
          args = fmt(p, "%s%sundefined", args, *args ? "," : "");
          if (count) {
            ++*count;
          }
          if (*slots) {
            slots++;
          }
          params = end + 1;
          end = strchr(params, ',');
        }
        if (!end) {
          source_error(p->src, p->start, "unknown or out-of-order parameter %s", key);
        }
        *p = look;
      }
      if (end) {
        params = end + 1;
      }
    }
    Text a = label && at(p, "{")
                 ? named_lambda(
                       p, (*slots == 's' || *slots == 'S') ? SUSPEND_LAMBDA : 0, label)
                 : expr(p, 0);
    if (*slots) {
      slots++;
    }
    args = fmt(p, "%s%s%s", args, *args ? "," : "", a);
    if (!take(p, ",")) {
      need(p, ")");
      break;
    }
  }
  return args;
}

static Text argument_list(Parser *p, Text label) {
  return counted_arguments(p, label, NULL);
}

static Text arguments(Parser *p) {
  return argument_list(p, NULL);
}

static const char builder_support[] =
    "class $StringBuilder {\n"
    "value:string;\n"
    "constructor(initial:any=''){if(typeof initial==='number'&&initial<0)throw "
    "{$exception:'NegativeArraySizeException'};this.value=typeof "
    "initial==='number'?'':initial;}\n"
    "append(v:any){this.value+=String(v);return this;}\n"
    "get length():number{return this.value.length;}\n"
    "toString():string{return this.value;}\n"
    "}\n";
static const char sequence_support[] =
    "class $SequenceIterator {\n"
    "source:any;pending:any=null;failed=false;\n"
    "constructor(source:any){this.source=source;}\n"
    "hasNext():boolean{\n"
    "if(this.failed)throw {$exception:'IllegalStateException'};\n"
    "if(this.pending===null){this.failed=true;this.pending=this.source.next();this."
    "failed=false;}\n"
    "return !this.pending.done;}\n"
    "next():any{if(!this.hasNext())throw {$exception:'NoSuchElementException'};\n"
    "const result=this.pending.value;this.pending=null;return result;}\n"
    "asSequence():any{const input=this;let consumed=false;\n"
    "return new $Sequence<any>(()=>{if(consumed)throw "
    "{$exception:'IllegalStateException'};consumed=true;return input;});}\n"
    "}\n"
    "function $asSequence(source:any):any{\n"
    "if(source instanceof $SequenceIterator)return source.asSequence();\n"
    "return source instanceof $Sequence?source:new "
    "$Sequence<any>(()=>source[Symbol.iterator]());}\n"
    "function* $transform(input:any,op:any,filter:boolean):Generator<any,any,any>{\n"
    "let i=0;while(input.hasNext()){const item=input.next();const out=op(i++,item);\n"
    "if(filter?out:out!==null)yield (filter?item:out);}}\n"
    "class $Sequence<T>{\n"
    "build:any;constructor(build:any){this.build=build;}\n"
    "iterator():any{const factory=this.build;const iter=factory();return iter "
    "instanceof "
    "$SequenceIterator?iter:new $SequenceIterator(iter);}\n"
    "*[Symbol.iterator]():Generator<any,any,any>{const iter=this.iterator();"
    "while(iter.hasNext())yield iter.next();}\n"
    "toList():T[]{const iter=this.iterator();const "
    "result:T[]=[];while(iter.hasNext())result.push(iter.next());return "
    "$kList(result);}\n"
    "map(op:any):any{const input=this;return new $Sequence<any>(function*(){let "
    "i=0;const iter=input.iterator();while(iter.hasNext())yield "
    "op(iter.next(),i++);});}\n"
    "\n"
    "distinct():any{const input=this;function* "
    "uniqueValues():Generator<any,any,any>{const seen=new Set<any>();const "
    "it=input.iterator();while(it.hasNext()){const "
    "v=it.next();if(!seen.has(v)){seen.add(v);yield v;}}}return new "
    "$Sequence<any>(uniqueValues);}\n"
    "join(separator:string):string{return this.toList().join(separator);}\n"
    "mapNotNull(op:any):any{return this.mapIndexedNotNull((i:number,x:any)=>op(x));}\n"
    "mapIndexedNotNull(op:any):any{const input=this;return new "
    "$Sequence<any>(()=>$transform(input.iterator(),op,false));}\n"
    "filter(op:any):any{return this.filterIndexed((i:number,x:any)=>op(x));}\n"
    "filterIndexed(op:any):any{const input=this;return new "
    "$Sequence<any>(()=>$transform(input.iterator(),op,true));}\n"
    "}\n";

#include "android_json.h"
#include "maps.h"
#include "number_format.h"
#include "equality.h"

/* Keep the result kind with the expression produced by this parser. Distinct
 * expressions can have identical text in separate lexical scopes. */
static Text collection_result(Parser *p, Name **list, Text value) {
  bind_name(p, list, value);
  return value;
}

static int collection_expression(Name *list, Text value) {
  for (; list; list = list->next) {
    if (list->name == value) {
      return 1;
    }
  }
  return 0;
}

/* Preserve list element types across state wrappers without treating a state
 * cell or a lambda as a list. Expression identities are local to this parse. */
static Text element_type(Parser *p, Text value) {
  for (Binding *b = p->element_types; b; b = b->next) {
    if (b->name == value) {
      return b->value;
    }
  }
  Name *slot = find_name(p->locals, value);
  return slot ? slot->element_type : NULL;
}

/* Whether a collection holds only Int literals, so its elements are Int. */
static int integer_items(Parser look) {
  need(&look, "(");
  int count = 0;
  while (!at(&look, ")")) {
    take(&look, "-");
    size_t length = strlen(look.token);
    if (!length || length > 9 || strspn(look.token, "0123456789") != length) {
      return 0;
    }
    next(&look);
    count++;
    if (!take(&look, ",")) {
      break;
    }
  }
  return count && at(&look, ")");
}

/* The number type a state holder's value has, by the holder's own text. */
static Numeric held_number(Parser *p, Text holder) {
  for (Binding *b = p->number_types; b; b = b->next) {
    if (b->name == holder) {
      return numeric_type(b->value);
    }
  }
  return NON_NUMERIC;
}

static Text number_name(Numeric kind) {
  static const Text names[] = {NULL, "Int", "Long", "Float", "Double"};
  return names[kind];
}

static Text hold_number(Parser *p, Text holder, Numeric kind) {
  if (kind) {
    associate(p, &p->number_types, holder, number_name(kind));
  }
  return holder;
}

/* The number type of a property read through a receiver of unknown type, when every
 * class of the package that declares the name agrees. */
static Numeric agreed_property(Parser *p, Text n) {
  Numeric kind = NON_NUMERIC;
  size_t length = strlen(n);
  for (Name *field = p->properties; field; field = field->next) {
    size_t end = strlen(field->name);
    if (end <= length || field->name[end - length - 1] != '.' ||
        strcmp(field->name + end - length, n)) {
      continue;
    }
    if (!field->numeric || (kind && kind != field->numeric)) {
      return NON_NUMERIC;
    }
    kind = field->numeric;
  }
  return kind;
}

/* Platform readers whose name fixes the result type. */
static Numeric reader_kind(Text n) {
  static const struct {
    Text name;
    Numeric kind;
  } readers[] = {{"getInt", INTEGER},       {"getLong", WIDE_INTEGER},
                 {"getFloat", SINGLE},      {"getDouble", FLOATING},
                 {"capacity", INTEGER},     {"toEpochDay", WIDE_INTEGER},
                 {"toSecondOfDay", INTEGER}};

  for (size_t i = 0; i < sizeof readers / sizeof *readers; i++) {
    if (!strcmp(n, readers[i].name)) {
      return readers[i].kind;
    }
  }
  return NON_NUMERIC;
}

/* Parts of a java.time date or time are Ints. Without a receiver type, a name
 * counts only while no class of the package declares it. Pair also has a
 * second, so that one needs the type. */
static Numeric date_part(Parser *p, Text owner, Text n) {
  static const Text parts[] = {"year", "hour", "minute", "nano", "second"};
  size_t known = sizeof parts / sizeof *parts, i = 0;
  while (i < known && strcmp(n, parts[i])) {
    i++;
  }
  if (i == known || (!p->calendar && !p->time_star)) {
    return NON_NUMERIC;
  }
  if (owner) {
    return !strcmp(owner, "LocalTime") || !strcmp(owner, "LocalDate") ||
                   !strcmp(owner, "LocalDateTime") || !strcmp(owner, "ZonedDateTime")
               ? INTEGER
               : NON_NUMERIC;
  }
  if (!strcmp(n, "second")) {
    return NON_NUMERIC;
  }
  size_t length = strlen(n);
  for (Name *field = p->properties; field; field = field->next) {
    size_t end = strlen(field->name);
    if (end > length && field->name[end - length - 1] == '.' &&
        !strcmp(field->name + end - length, n)) {
      return NON_NUMERIC;
    }
  }
  return INTEGER;
}

static Text carry_element(Parser *p, Text source, Text result) {
  hold_number(p, result, held_number(p, source));
  if (collection_expression(p->string_expressions, source)) {
    collection_result(p, &p->string_expressions, result);
  }
  if (collection_expression(p->set_expressions, source)) {
    collection_result(p, &p->set_expressions, result);
  }
  if (collection_expression(p->list_maps, source)) {
    collection_result(p, &p->list_maps, result);
  }
  Text item = element_type(p, source);
  if (item) {
    associate(p, &p->element_types, result, item);
  }
  return result;
}

/* An item of a map whose values are lists, as declared where the map is made. */
static int list_map_item(Parser *p, Text x) {
  size_t length = strcspn(x, "[.(");
  return length && x[length] &&
         has(p->list_maps, source_text(p->src->arena, x, length));
}

/* Every Android getString reads a nullable String. */
static int string_getter(Text x) {
  size_t end = strlen(x);
  if (!end || x[end - 1] != ')') {
    return 0;
  }
  int depth = 0;
  while (end--) {
    depth += x[end] == ')' ? 1 : x[end] == '(' ? -1 : 0;
    if (!depth) {
      return end >= 10 && !strncmp(x + end - 10, ".getString", 10);
    }
  }
  return 0;
}

/* If an inferred receiver loses its type across an extension getter, use a
 * member type only when every declaration agrees and it owns suspend calls. */
static Text suspend_property_owner(Parser *p, Text x) {
  Text member = strrchr(x, '.');
  if (!member || !letter(member[1])) {
    return NULL;
  }
  for (Text c = member + 1; *c; ++c) {
    if (!letter(*c) && !isdigit((unsigned char)*c)) {
      return NULL;
    }
  }
  Text owner = NULL;
  for (Name *item = p->properties; item; item = item->next) {
    Text suffix = strrchr(item->name, '.');
    if (!suffix || strcmp(suffix, member) || item->suspends) {
      continue;
    }
    if (!item->declared_type || (owner && strcmp(owner, item->declared_type))) {
      return NULL;
    }
    owner = item->declared_type;
  }
  if (owner) {
    size_t len = strlen(owner);
    for (Name *item = p->properties; item; item = item->next) {
      if (item->suspends && !strncmp(item->name, owner, len) &&
          item->name[len] == '.') {
        return owner;
      }
    }
  }
  return NULL;
}

static Text receiver_type(Parser *p, Text x) {
  Name *slot = find_name(p->locals, x);
  if (!slot && !strncmp(x, "this.", 5)) {
    slot = find_name(p->fields, x + 5);
  }
  for (Name *field = p->fields; !slot && field; field = field->next) {
    if (field->access && !strcmp(field->access, x)) {
      slot = field;
    }
  }
  return slot ? slot->declared_type : NULL;
}

/* Record a member function by its own name and below its class. Same-named members
 * of several classes keep a number kind only when all of them return it. */
static void class_method(Parser *p, Text n, Numeric result) {
  Name *known = find_name(p->class_methods, n);
  if (!known) {
    bind_name(p, &p->class_methods, n);
    p->class_methods->numeric = result;
  } else if (known->numeric != result) {
    known->numeric = NON_NUMERIC;
    known->nullable = 1;
  }
  if (known && known->nullable) {
    known->numeric = NON_NUMERIC;
  }
  if (p->class_label) {
    bind_name(p, &p->class_methods, fmt(p, "%s.%s", p->class_label, n));
    p->class_methods->numeric = result;
  }
}

static Numeric class_method_kind(Parser *p, Text owner, Text n) {
  if (owner && !lookup(p->source_types, owner)) {
    return NON_NUMERIC;
  }
  Name *found = owner ? find_name(p->class_methods, fmt(p, "%s.%s", owner, n)) : NULL;
  found = found ? found : find_name(p->class_methods, n);
  return found ? found->numeric : NON_NUMERIC;
}

static int whole_literal(Text x, char quote) {
  if (*x != quote) {
    return 0;
  }
  Text end = x + 1;
  while (*end && *end != quote) {
    end += *end == '\\' && end[1] ? 2 : 1;
  }
  return *end && !end[1];
}

static int string_receiver(Parser *p, Text x) {
  Text type = receiver_type(p, x);
  return whole_literal(x, '"') || collection_expression(p->string_expressions, x) ||
         (type && !strcmp(type, "String") && !lookup(p->source_types, type));
}

/* A Char runs as a one-unit string, so its arithmetic needs the code unit. */
static int char_expression(Parser *p, Text x) {
  Text type = receiver_type(p, x);
  return whole_literal(x, '\'') || collection_expression(p->char_expressions, x) ||
         (type && !strcmp(type, "Char") && !lookup(p->source_types, type));
}

/* Every class that declares the property, or the receiver's own class, says Char. */
static int char_property(Parser *p, Text owner, Text n) {
  size_t length = strlen(n);
  int found = 0;
  for (Name *field = p->properties; field; field = field->next) {
    size_t end = strlen(field->name);
    if (end <= length || field->name[end - length - 1] != '.' ||
        strcmp(field->name + end - length, n) ||
        (owner && (strlen(owner) != end - length - 1 ||
                   strncmp(field->name, owner, end - length - 1)))) {
      continue;
    }
    if (!field->declared_type || strcmp(field->declared_type, "Char")) {
      return 0;
    }
    found = 1;
  }
  return found;
}

/* The lambda of these calls receives one Char of a String or of a Char range. */
static int char_items(Parser *p, Text x, Text n) {
  static const Text calls[] = {"all",
                               "any",
                               "associateWith",
                               "count",
                               "dropWhile",
                               "filter",
                               "filterNot",
                               "find",
                               "first",
                               "firstOrNull",
                               "flatMap",
                               "forEach",
                               "forEachIndexed",
                               "groupBy",
                               "indexOfFirst",
                               "last",
                               "lastOrNull",
                               "map",
                               "mapIndexed",
                               "mapNotNull",
                               "none",
                               "partition",
                               "sumOf",
                               "takeWhile",
                               "trim"};
  Text item = element_type(p, x);
  size_t i = 0, known = sizeof calls / sizeof *calls;
  while (i < known && strcmp(n, calls[i])) {
    i++;
  }
  return i < known && !has(p->extensions, n) &&
         (string_receiver(p, x) || (item && !strcmp(item, "Char")));
}

static Text char_arithmetic(Parser *p, Text x, Text op, Text y, Numeric *kind,
                            Numeric right) {
  int assign = op[1] == '=';
  if ((*op != '+' && *op != '-') || (op[1] && !assign) || !char_expression(p, x)) {
    return NULL;
  }
  *kind = NON_NUMERIC;
  if (right == INTEGER) {
    Text code =
        fmt(p, "String.fromCharCode((%s.charCodeAt(0)%c(%s))&65535)", x, *op, y);
    return collection_result(p, &p->char_expressions,
                             assign ? fmt(p, "(%s = %s)", x, code) : code);
  }
  if (*op == '-' && !assign && char_expression(p, y)) {
    *kind = INTEGER;
    return fmt(p, "(%s.charCodeAt(0)-%s.charCodeAt(0))", x, y);
  }
  if (assign || string_receiver(p, y)) {
    return NULL;
  }
  /* The right side has no known type. Only an Int makes another Char. */
  return fmt(p,
             "(($c:string,$v:any):any=>typeof $v==='number'?"
             "String.fromCharCode(($c.charCodeAt(0)%c$v)&65535):%s)(%s,%s)",
             *op, *op == '+' ? "$c+$v" : "$c.charCodeAt(0)-$v.charCodeAt(0)", x, y);
}

static int set_receiver(Parser *p, Text x) {
  Text type = receiver_type(p, x);
  return collection_expression(p->set_expressions, x) ||
         (type && (!strcmp(type, "Set") || !strcmp(type, "MutableSet")) &&
          !lookup(p->source_types, type));
}

static Text set_result(Parser *p, Text values) {
  p->equality_used = 1;
  return collection_result(p, &p->set_expressions, fmt(p, "$kSet(%s)", values));
}

static int map_receiver(Parser *p, Text x) {
  if (collection_expression(p->map_expressions, x)) {
    return 1;
  }
  Name *target =
      !strncmp(x, "this.", 5) ? find_name(p->fields, x + 5) : find_name(p->locals, x);
  Text t = target ? target->declared_type : NULL;
  return t &&
         (!strcmp(t, "Map") || !strcmp(t, "MutableMap") ||
          !strcmp(t, "LinkedHashMap")) &&
         !lookup(p->source_types, t) && !lookup(p->type_imports, t);
}

#include "lambdas.h"
#include "call_arguments.h"
#include "data_calls.h"
static Text primary(Parser *, Numeric *);
#include "compose.h"
#include "material_theme.h"
#include "rounded_icons.h"
#include "properties.h"

/* Parameters and block bindings shadow members. Package declarations do not. */
static Name *lexical_local(Parser *p, Text n) {
  Name *slot = find_name(p->locals, n);
  if (slot && p->class_outer_locals && has(p->fields, n) &&
      find_name(p->class_outer_locals, n) == slot) {
    return NULL;
  }
  return slot;
}

static Text reference(Parser *p, Text n) {
  Name *slot = lexical_local(p, n);
  if (!slot && has(p->fields, n)) {
    Name *field = find_name(p->fields, n);
    return field->access ? field->access : fmt(p, "this.%s", n);
  }
  /* Retain the delegate itself. Reading its value here would rebuild the
   * cache even when only the draw pass observes the changing property. */
  if (slot && p->cache_outer && find_name(p->cache_outer, n) == slot &&
      !has(p->cache_inputs, n)) {
    bind_name(p, &p->cache_inputs, n);
    Text access = slot->access ? slot->access : n;
    if (!strncmp(access, "$local", 6) && strstr(access, ".value")) {
      access = fmt(p, "%.*s.d", (int)(strstr(access, ".value") - access), access);
    }
    p->cache_inputs->access = access;
  }
  if (slot && slot->access) {
    return slot->access;
  }
  Text local = lookup(p->private_names, n);
  if (local && !has(p->locals, n) && !has(p->fields, n)) {
    n = local;
  }
  if (p->file_id && !has(p->references, n)) {
    bind_name(p, &p->references, n);
  }
  Text imported = lookup(p->imports, n);
  if (imported && !has(p->locals, n)) {
    n = imported;
  }
  if (p->backing && !strcmp(n, "field")) {
    return p->backing;
  }
  if (has(p->getters, n) && !has(p->locals, n)) {
    return fmt(p, "%s()", n);
  }
  if (has(p->fields, n) && !has(p->locals, n)) {
    Name *field = find_name(p->fields, n);
    return field->access ? field->access : fmt(p, "this.%s", n);
  }
  return n;
}

static Text literal(Parser *p, Text t) {
  int raw = !strncmp(t, "\"\"\"", 3);
  if (raw) {
    t = source_text(p->src->arena, t + 2, strlen(t) - 4);
  }
  if (!raw && (*t != '"' || !strchr(t, '$'))) {
    return t;
  }
  Text out = "`";
  size_t start = 1, i = 1;
  for (; t[i + 1]; i++) {
    if (raw && t[i] == '\\') {
      out = fmt(p, "%s%.*s\\\\", out, (int)(i - start), t + start);
      start = i + 1;
      continue;
    }
    if (t[i] == '\\') {
      i++;
      continue;
    }
    if (t[i] == '`') {
      out = fmt(p, "%s%.*s\\`", out, (int)(i - start), t + start);
      start = i + 1;
      continue;
    }
    if (t[i] != '$') {
      continue;
    }
    out = fmt(p, "%s%.*s", out, (int)(i - start), t + start);
    Parser q = *p;
    Source sub = {p->src->path, t + i + 1, strlen(t + i + 1), p->src->arena};
    q.src = &sub;
    q.pos = 0;
    next(&q);
    Text value;
    if (at(&q, "{")) {
      next(&q);
      value = expr(&q, 0);
      if (!at(&q, "}")) {
        source_error(p->src, p->start, "unfinished template");
      }
    } else if (letter(*q.token)) {
      value = reference(&q, q.token);
    } else {
      source_error(p->src, p->start, "invalid template");
    }
    p->ranges = q.ranges;
    p->sum = q.sum;
    p->division = q.division;
    p->coerce = q.coerce;
    p->substring = q.substring;
    p->narrow = q.narrow;
    p->list_init = q.list_init;
    p->decimal = q.decimal;
    p->number_format |= q.number_format;
    p->char_predicate = q.char_predicate;
    p->count_matching = q.count_matching;
    p->pair = q.pair;
    p->map_used |= q.map_used;
    p->monitor_used |= q.monitor_used;
    p->calendar |= q.calendar;
    p->zoned_time |= q.zoned_time;
    p->uri = q.uri;
    p->android_uri = q.android_uri;
    p->exception_types |= q.exception_types;
    p->serializable_used |= q.serializable_used;
    p->datastore_used |= q.datastore_used;
    p->uuid_used |= q.uuid_used;
    p->health_used |= q.health_used;
    p->camera_used |= q.camera_used;
    p->android_view_used |= q.android_view_used;
    p->barcode_used |= q.barcode_used;
    p->digest_used |= q.digest_used;
    p->json_used |= q.json_used;
    p->sequence_used |= q.sequence_used;
    p->builder_used |= q.builder_used;
    p->utf8_used |= q.utf8_used;
    p->location_used |= q.location_used;
    p->ble_used |= q.ble_used;
    p->gatt_used |= q.gatt_used;
    p->bytes_used |= q.bytes_used;
    p->zip_used |= q.zip_used;
    p->pcm_used |= q.pcm_used;
    p->files_used |= q.files_used;
    p->https_used |= q.https_used;
    p->jobs_used |= q.jobs_used;
    p->blocking_used |= q.blocking_used;
    p->intent_used |= q.intent_used;
    p->broadcast_used |= q.broadcast_used;
    p->alarm_used |= q.alarm_used;
    p->background_used |= q.background_used;
    p->notification_used |= q.notification_used;
    p->shortcut_used |= q.shortcut_used;
    p->power_used |= q.power_used;
    p->media_used |= q.media_used;
    p->sensors_used |= q.sensors_used;
    p->android_context |= q.android_context;
    p->mutex_used |= q.mutex_used;
    p->state_flow_used |= q.state_flow_used;
    p->equality_used |= q.equality_used;
    p->random_used = q.random_used;
    p->result = q.result;
    p->references = q.references;
    out = fmt(p, "%s${%s}", out, value);
    i += q.pos;
    start = i + 1;
  }
  return fmt(p, "%s%.*s`", out, (int)(i - start), t + start);
}

/* Nullable tests and safe casts may inspect the operand more than once.
 * Bind it before checking for null or returning the successful cast. */
static Text type_predicate(Parser *p, Text t, Text x) {
  size_t len = strlen(t);
  int nullable = len >= 5 && !strcmp(t + len - 5, "|null");
  if (nullable) {
    t = source_text(p->src->arena, t, len - 5);
    len -= 5;
    if (len >= 2 && t[0] == '(' && t[len - 1] == ')') {
      t = source_text(p->src->arena, t + 1, len - 2);
    }
  }
  Text test;
  if (p->reified && !strcmp(t, p->reified)) {
    test = fmt(p, "$check(%s)", x);
  } else if (len >= 2 && !strcmp(t + len - 2, "[]")) {
    test = fmt(p, "(Array.isArray(%s) && %s.$kotlinSet!==true)", x, x);
  } else if (!strcmp(t, "$KSerializable")) {
    test = fmt(p,
               "(%s!==null&&(typeof %s==='number'||typeof %s==='string'||"
               "typeof %s==='boolean'||Array.isArray(%s)||%s.$serializable===true))",
               x, x, x, x, x, x);
  } else if (!strcmp(t, "any")) {
    test = fmt(p, "(%s!==null)", x);
  } else if (!strcmp(t, "number") || !strcmp(t, "boolean") || !strcmp(t, "string")) {
    test = fmt(p, "(typeof %s === \"%s\")", x, t);
  } else {
    if ((!strcmp(t, "IllegalArgumentException") ||
         !strcmp(t, "IllegalStateException")) &&
        !lookup(p->source_types, t)) {
      test = fmt(p, "((e:any)=>e!=null&&e.$exception==='%s')(%s)", t, x);
    } else {
      test = fmt(p, "(%s instanceof %s)", x, t);
    }
  }
  return nullable ? fmt(p, "(%s===null||%s)", x, test) : test;
}

static Text checked_value(Parser *p, Text value, int cast) {
  Text original = p->token;
  Text t = type(p);
  Text test;
  if (!strcmp(original, "Set") && !lookup(p->source_types, original)) {
    test = "(Array.isArray($value) && $value.$kotlinSet===true)";
    if (strstr(t, "]|null")) {
      test = fmt(p, "($value===null || %s)", test);
    }
  } else {
    test = type_predicate(p, t, "$value");
  }
  return fmt(p, "(($value:any)=>%s%s)(%s)", test, cast ? "?$value:null" : "", value);
}

static Text infix_test(Parser *p, Text value) {
  int negate = *p->token == '!';
  Text test;
  if (take(p, "is") || take(p, "!is")) {
    test = checked_value(p, value, 0);
  } else if (take(p, "in") || take(p, "!in")) {
    Parser look = *p;
    int range = 0;
    unsigned level = 0;
    while (*look.token && !look.newline) {
      if (!level && (at(&look, "..") || at(&look, "..<") || at(&look, "until"))) {
        range = 1;
        break;
      }
      if (!level &&
          (at(&look, ")") || at(&look, "}") || at(&look, "]") || at(&look, ",") ||
           at(&look, "&&") || at(&look, "||") || at(&look, "->") || at(&look, ";"))) {
        break;
      }
      if (at(&look, "(") || at(&look, "[") || at(&look, "{")) {
        level++;
      } else if (at(&look, ")") || at(&look, "]") || at(&look, "}")) {
        level--;
      }
      next(&look);
    }
    if (range) {
      Text lower = expr(p, 10);
      int exclusive = take(p, "..<") || take(p, "until");
      if (!exclusive) {
        need(p, "..");
      }
      Text upper = expr(p, 10);
      test = fmt(p,
                 "(($lo:any,$hi:any,$value:any)=>$value!==null&&$value>=$lo&&$value%s$"
                 "hi)(%s,%s,%s)",
                 exclusive ? "<" : "<=", lower, upper, value);
    } else {
      p->equality_used = 1;
      test = fmt(p, "$kContains(%s,%s)", expr(p, 7), value);
    }
  } else {
    return NULL;
  }
  return negate ? fmt(p, "(!%s)", test) : test;
}

/* Expression-valued blocks share their caller's suspension context. */
static Text block_call(Parser *p, Text body) {
  if (p->in_suspend && strstr(body, "yield")) {
    return fmt(p, "(yield* (function*(%s):Generator<any,any,any>{%s})%s)",
               p->class_label ? "this:any" : "", body,
               p->class_label ? ".call(this)" : "()");
  }
  return fmt(p, "(()=>{%s})()", body);
}

static Text branch_value(Parser *p, Numeric *kind) {
  if (take(p, "{")) {
    *kind = NON_NUMERIC;
    return block_call(p, value_statements(p));
  }
  return typed_expr(p, 0, kind);
}

/* Bind the subject once, even when it is a call with side effects. */
static Text choice(Parser *p, int statement_context, Text destination) {
  int subject = take(p, "(");
  Text arg = "null", temp = fmt(p, "$subject%u", p->serial++);
  Name *outer = p->locals, *covered = NULL;
  if (subject) {
    Text local = NULL;
    if (take(p, "val")) {
      local = name(p);
      if (take(p, ":")) {
        type(p);
      }
      need(p, "=");
    }
    Numeric numeric;
    arg = typed_expr(p, 0, &numeric);
    if (local) {
      bind_name(p, &p->locals, local);
      p->locals->access = temp;
      p->locals->numeric = numeric;
    }
    need(p, ")");
  }
  need(p, "{");
  Text result = "";
  Numeric kind;
  while (!at(p, "else") && !at(p, "}")) {
    Text cond = "";
    do {
      Text test = subject ? infix_test(p, temp) : NULL;
      if (!test) {
        Text value = expr(p, 0);
        if (subject) {
          bind_name(p, &covered, value);
        }
        test = subject ? fmt(p, "%s===%s", temp, value) : value;
      }
      cond = fmt(p, "%s%s%s", cond, *cond ? "||" : "", test);
    } while (take(p, ","));
    need(p, "->");
    size_t previous_unit = p->unit_if;
    if (statement_context) {
      p->unit_if = p->start + 1;
    }
    if (statement_context == 2) {
      Name *locals = p->locals;
      Text branch = statement(p);
      p->locals = locals;
      p->unit_if = previous_unit;
      result = fmt(p, "%s%sif(%s){%s}", result, *result ? "else " : "", cond, branch);
      take(p, ";");
      continue;
    }
    if (destination) {
      Text branch =
          at(p, "break") || at(p, "continue") || at(p, "return") || at(p, "throw")
              ? statement(p)
              : fmt(p, "%s=%s;", destination, branch_value(p, &kind));
      p->unit_if = previous_unit;
      result = fmt(p, "%s%sif(%s){%s}", result, *result ? "else " : "", cond, branch);
      take(p, ";");
      continue;
    }
    Text v = branch_value(p, &kind);
    p->unit_if = previous_unit;
    result = fmt(p, "%s(%s)?(%s):", result, cond, v);
    take(p, ";");
  }
  Text other = "undefined";
  if (at(p, "}") && subject) {
    Name *slot = find_name(outer, arg);
    Text owner = !strcmp(arg, "this") ? p->enum_owner
                 : slot               ? slot->declared_type
                                      : NULL;
    /* File-private enum declarations and their constants use a package-local
     * name. Parameters retain the Kotlin spelling for member resolution. */
    Text private_owner = owner ? lookup(p->private_names, owner) : NULL;
    if (private_owner) {
      owner = private_owner;
    }
    int matched = (!owner || !strcmp(owner, "Boolean")) && has(covered, "true") &&
                  has(covered, "false") &&
                  (has(covered, "null") ||
                   (owner && !strcmp(owner, "Boolean") && slot && !slot->nullable));
    for (Name *entry = p->enum_entries; owner && entry; entry = entry->next) {
      if (strcmp(owner, entry->declared_type)) {
        continue;
      }
      if (!has(covered, entry->name)) {
        source_error(p->src, p->start,
                     "non-exhaustive when: missing when branch for %s", entry->name);
      }
      matched = 1;
    }
    if (matched && slot && slot->nullable && !has(covered, "null")) {
      source_error(p->src, p->start,
                   "non-exhaustive when: missing when branch for null");
    }
    if (!matched && !statement_context) {
      source_error(p->src, p->start, "expected 'else' in when expression");
    }
    if (matched) {
      other = "(()=>{throw {$exception:'NoWhenBranchMatchedException'};})()";
      if (destination) {
        result = fmt(p, "%selse{throw {$exception:'NoWhenBranchMatchedException'};}",
                     result);
      }
    }
  } else if (!at(p, "}")) {
    need(p, "else");
    need(p, "->");
    if (statement_context == 2) {
      Text branch = statement(p);
      result = fmt(p, "%s%s{%s}", result, *result ? "else " : "", branch);
    } else if (destination) {
      Text branch =
          at(p, "break") || at(p, "continue") || at(p, "return") || at(p, "throw")
              ? statement(p)
              : fmt(p, "%s=%s;", destination, branch_value(p, &kind));
      result = fmt(p, "%s%s{%s}", result, *result ? "else " : "", branch);
    } else {
      other = branch_value(p, &kind);
    }
  }
  take(p, ";");
  need(p, "}");
  p->locals = outer;
  if (statement_context == 2 || destination) {
    return fmt(p, "{const %s:any=%s;%s}", temp, arg, result);
  }
  if (p->in_suspend && (strstr(result, "yield") || strstr(other, "yield"))) {
    return block_call(p,
                      fmt(p, "const %s:any=%s;return %s%s;", temp, arg, result, other));
  }
  return fmt(p, "((%s:any)=>(%s%s))(%s)", temp, result, other, arg);
}

static Text object_fields(Parser *p) {
  need(p, "{");
  Text fields = "";
  while (!take(p, "}")) {
    if (!take(p, "val")) {
      need(p, "var");
    }
    Text field = name(p);
    if (take(p, ":")) {
      type(p);
    }
    need(p, "=");
    fields = fmt(p, "%s%s:%s,", fields, field, expr(p, 0));
    take(p, ";");
  }
  return fields;
}

#include "indexed.h"
#include "uri.h"
#include "android_uri.h"
#include "coroutines.h"
#include "state_flow.h"
#include "datastore.h"

#include "class_literals.h"

/* A terminal error call must remain a throw in statement position so that
 * the normalized control flow cannot fall through a non-Unit function. */
static Text kotlin_error(Parser *p) {
  if (!at(p, "error") || has(p->locals, "error") || has(p->fields, "error") ||
      has(p->results, "error") || lookup(p->type_imports, "error")) {
    return NULL;
  }
  Parser look = *p;
  next(&look);
  if (!take(&look, "(")) {
    return NULL;
  }
  *p = look;
  Text message = expr(p, 0);
  take(p, ",");
  need(p, ")");
  return fmt(p, "{$exception:'IllegalStateException',message:String(%s)}", message);
}

static Text member(Parser *, Text, Text, Numeric *);

#include "images.h"

static Text primary(Parser *p, Numeric *kind) {
  Text failure = kotlin_error(p);
  if (failure) {
    return fmt(p, "(()=>{throw %s;})()", failure);
  }
  if (take(p, "throw")) {
    return fmt(p, "(()=>{throw %s;})()", expr(p, 0));
  }
  if (take(p, "try")) {
    return try_value(p);
  }
  if (at(p, "runCatching")) {
    Parser look = *p;
    next(&look);
    if (at(&look, "{")) {
      *p = look;
      return result_value(p);
    }
  }
  if (at(p, "android") && !has(p->locals, "android") && !has(p->fields, "android")) {
    Parser look = *p;
    if (take(&look, "android") && take(&look, ".") && take(&look, "content") &&
        take(&look, ".") && take(&look, "Intent") && at(&look, "(")) {
      *p = look;
      p->intent_used = 1;
      return collection_result(p, &p->intent_expressions,
                               fmt(p, "new $KIntent(%s)", arguments(p)));
    }
  }
  Text uri = uri_constructor(p);
  if (uri) {
    return uri;
  }
  if (take(p, "object")) {
    if (take(p, ":")) {
      if (!at(p, "Continuation")) {
        Text parent = type(p);
        while (take(p, ".")) {
          parent = fmt(p, "%s.%s", parent, name(p));
        }
        if (!strcmp(parent, "java.io.FilterInputStream") ||
            (!strcmp(parent, "FilterInputStream") && !lookup(p->source_types, parent) &&
             ((lookup(p->type_imports, parent) &&
               !strcmp(lookup(p->type_imports, parent), "java.io.FilterInputStream")) ||
              has(p->wildcards, "java.io.")))) {
          p->bytes_used = 1;
          parent = "$KFilterInputStream";
        }
        int subclass = at(p, "(");
        Text params = subclass ? arguments(p) : "";
        need(p, "{");
        Text methods = "";
        Text outer_class_label = p->class_label;
        p->class_label = NULL;
        Name *outer = p->fields;
        /* The object's methods have their own receiver. Members of the class
         * around it stay reachable through a captured reference. */
        Text enclosing = fmt(p, "$enclosing%u", p->serial++);
        p->fields = NULL;
        for (Name **end = &p->fields, *field = outer; field; field = field->next) {
          Text access = field->access ? field->access : fmt(p, "this.%s", field->name);
          bind_name(p, end, field->name);
          Name *copy = *end;
          Name *next_name = copy->next;
          *copy = *field;
          copy->next = next_name;
          copy->access = strncmp(access, "this.", 5)
                             ? access
                             : fmt(p, "%s.%s", enclosing, access + 5);
          end = &copy->next;
        }
        while (!take(p, "}")) {
          need(p, "override");
          need(p, "fun");
          int filter = p->filter_input;
          p->filter_input = !strcmp(parent, "$KFilterInputStream");
          Text method = function(p, METHOD);
          p->filter_input = filter;
          methods = fmt(p, "%s%s", methods, method);
          take(p, ";");
        }
        p->fields = outer;
        p->class_label = outer_class_label;
        Text cls = fmt(p, "$Anonymous%u", p->serial++);
        Text ctor = subclass ? fmt(p, "constructor(){super(%s);}", params) : "";
        return fmt(
            p, "(()=>{%sclass %s %s %s{%s%s}return new %s();})()",
            strstr(methods, enclosing) ? fmt(p, "const %s=this;", enclosing) : "", cls,
            subclass ? "extends" : "implements", parent, ctor, methods, cls);
      }
      need(p, "Continuation");
      need(p, "<");
      type(p);
      need(p, ">");
      need(p, "{");
      Text members = "";
      while (!take(p, "}")) {
        need(p, "override");
        if (take(p, "val")) {
          need(p, "context");
          need(p, "=");
          need(p, "EmptyCoroutineContext");
          members = fmt(p, "%scontext:$emptyContext,", members);
        } else {
          need(p, "fun");
          Name *outer = p->fields;
          members = fmt(p, "%s%s,", members, function(p, METHOD));
          p->fields = outer;
        }
      }
      p->coroutine_used = 1;
      return fmt(p, "({%s})", members);
    }
    return fmt(p, "({%s})", object_fields(p));
  }
  if (take(p, "[")) {
    Text items = "";
    while (!take(p, "]")) {
      Text v = expr(p, 0);
      items = fmt(p, "%s%s%s", items, *items ? "," : "", v);
      if (!take(p, ",")) {
        need(p, "]");
        break;
      }
    }
    return fmt(p, "[%s]", items);
  }
  if (take(p, ":")) {
    need(p, ":");
    Text member = name(p);
    if (has(p->fields, member) && !has(p->locals, member)) {
      return fmt(p, "this.%s.bind(this)", member);
    }
    return reference(p, member);
  }
  if (take(p, "fun")) {
    return function(p, ANONYMOUS_FUNCTION);
  }
  int allow_unit = p->unit_if == p->start + 1;
  if (take(p, "when")) {
    return choice(p, allow_unit, NULL);
  }
  if (at(p, "{")) {
    return lambda(p);
  }
  if (at(p, "this")) {
    Parser look = *p;
    next(&look);
    if (take(&look, "@")) {
      *p = look;
      if (p->extension_label && take(p, p->extension_label)) {
        *kind = p->receiver_kind;
        return "$receiver";
      }
      if (p->class_label && take(p, p->class_label)) {
        return "this";
      }
      source_error(p->src, p->start, "unknown Kotlin receiver label %s", p->token);
    }
  }
  Name *builder = find_name(p->locals, "$implicitReceiver");
  if (builder && take(p, "this")) {
    return builder->access;
  }
  if (p->layout_receiver && take(p, "this")) {
    return "$layout";
  }
  if (p->receiver && take(p, "this")) {
    *kind = p->receiver_kind;
    return "$receiver";
  }
  if (take(p, "(")) {
    Text x = typed_expr(p, 0, kind);
    need(p, ")");
    Text group = fmt(p, "(%s)", x), item = element_type(p, x);
    if (char_expression(p, x)) {
      collection_result(p, &p->char_expressions, group);
    }
    if (item && !strcmp(item, "Char")) {
      associate(p, &p->element_types, group, item);
    }
    return group;
  }
  if (take(p, "if")) {
    need(p, "(");
    Text cond = expr(p, 0);
    need(p, ")");
    Numeric left, right;
    Text a = branch_value(p, &left);
    if (allow_unit && !at(p, "else")) {
      return fmt(p, "(%s?%s:undefined)", cond, a);
    }
    need(p, "else");
    size_t previous_unit = p->unit_if;
    if (allow_unit) {
      p->unit_if = p->start + 1;
    }
    Text b = branch_value(p, &right);
    p->unit_if = previous_unit;
    *kind = left == right || !right ? left : !left ? right : NON_NUMERIC;
    return fmt(p, "(%s?%s:%s)", cond, a, b);
  }
  if (at(p, "!") || at(p, "-") || at(p, "+") || at(p, "++") || at(p, "--")) {
    Text op = next(p);
    return fmt(p, "(%s%s)", op, typed_expr(p, 12, kind));
  }
  if (digit(*p->token) || (*p->token == '.' && digit(p->token[1]))) {
    Text n = next(p);
    size_t len = strlen(n);
    int hex = !strncmp(n, "0x", 2) || !strncmp(n, "0X", 2);
    *kind = n[len - 1] == 'L'             ? WIDE_INTEGER
            : !hex && strpbrk(n, ".eEfF") ? FLOATING
                                          : integer_literal_kind(n);
    if (n[len - 1] == 'L' ||
        (strchr("Ff", n[len - 1]) && strncmp(n, "0x", 2) && strncmp(n, "0X", 2))) {
      len--;
    }
    if (!hex && n[len] && strchr("fF", n[len])) {
      *kind = SINGLE;
      return fmt(p, "Math.fround(%s%.*s)", *n == '.' ? "0" : "", (int)len, n);
    }
    if (*n == '.') {
      return fmt(p, "0%.*s", (int)len, n);
    }
    return source_text(p->src->arena, n, len);
  }
  if (*p->token == '"' || *p->token == '\'') {
    return literal(p, next(p));
  }
  size_t position = p->start;
  if (p->receiver && (at(p, "sumOf") || at(p, "map")) && !has(p->locals, p->token) &&
      !has(p->results, p->token) && !has(p->extensions, p->token)) {
    Name *owner = find_name(p->locals, "$extensionOwner");
    if (owner && owner->declared_type && !strcmp(owner->declared_type, "List")) {
      Parser look = *p;
      next(&look);
      if (at(&look, "{")) {
        return member(p, "$receiver", ".", kind);
      }
    }
  }
  Text n = name(p);
  /* An explicit import can share its short name with a private class in a sibling file.
   */
  Text imported_camera = lookup(p->type_imports, n);
  if (imported_camera && !strcmp(imported_camera, "androidx.camera.core.Preview") &&
      !has(p->locals, n)) {
    Text camera = camera_expression(p, n, imported_camera);
    if (camera) {
      return camera;
    }
  }
  if (at(p, ":") || at(p, ".")) {
    Text descriptor = class_literal(p, n, position);
    if (descriptor) {
      if (!lookup(p->source_types, n)) {
        if (strcmp(p->literals->type, "android.content.pm.ShortcutManager")) {
          android_context_type(p, n);
        }
        if (!strcmp(p->literals->type, "android.location.LocationManager")) {
          use_location(p);
        }
      }
      return descriptor;
    }
  }
  if (!has(p->locals, n) && !has(p->fields, n) && !lookup(p->source_types, n)) {
    Text owner = lookup(p->type_imports, n);
    if (!strcmp(n, "java") && !owner) {
      Parser path = *p;
      if (take(&path, ".") && take(&path, "io") && take(&path, ".") &&
          (at(&path, "ByteArrayOutputStream") || at(&path, "ByteArrayInputStream") ||
           at(&path, "RandomAccessFile") || at(&path, "File") ||
           at(&path, "IOException"))) {
        n = next(&path);
        *p = path;
        owner = fmt(p, "java.io.%s", n);
      }
    }
    if (owner && (!strcmp(owner, "java.io.File") ||
                  !strcmp(owner, "java.io.RandomAccessFile"))) {
      p->files_used = p->android_context = p->map_used = p->sequence_used = 1;
      Text klass = !strcmp(owner, "java.io.File") ? "$KFile" : "$KRandomAccessFile";
      if (at(p, "(")) {
        return fmt(p, "new %s(%s)", klass, arguments(p));
      }
      if (at(p, ".")) {
        return klass;
      }
    }
    if (owner && !strcmp(owner, "java.io.IOException") && at(p, "(")) {
      p->exception_types |= 4;
      Text message = arguments(p);
      return fmt(p, "({$exception:'IOException',message:%s})",
                 *message ? message : "null");
    }
    if (at(p, ".") && ((owner && !strcmp(owner, "java.security.MessageDigest")) ||
                       (!owner && !strcmp(n, "MessageDigest") &&
                        has(p->wildcards, "java.security.")))) {
      p->digest_used = 1;
      return "$KMessageDigest";
    }
    if (at(p, ".") &&
        (!strcmp(n, "java") || (owner && !strcmp(owner, "java.util.UUID")) ||
         (!owner && !strcmp(n, "UUID") && has(p->wildcards, "java.util.")))) {
      Parser look = *p;
      int qualified = !owner && !strcmp(n, "java");
      if (!qualified || (take(&look, ".") && take(&look, "util") && take(&look, ".") &&
                         take(&look, "UUID"))) {
        Parser target = look;
        if (take(&look, ".") && take(&look, "randomUUID") && take(&look, "(") &&
            take(&look, ")")) {
          *p = look;
          p->uuid_used |= 2;
          return "new $KUUID($kRandomUUID())";
        }
        if (qualified && at(&target, ".")) {
          *p = target;
          p->uuid_used |= 1;
          return "$KUUID";
        }
      }
    }
    if (!strcmp(n, "Unit") && (!owner || !strcmp(owner, "kotlin.Unit")) &&
        !has(p->results, n)) {
      return "undefined";
    }
    if (at(p, "(") && !has(p->results, n)) {
      Text platform = android_context_type(p, n);
      if (platform &&
          (!strcmp(platform, "$KJSONObject") || !strcmp(platform, "$KJSONArray") ||
           !strcmp(platform, "$KFile") || !strcmp(platform, "$KRandomAccessFile"))) {
        return fmt(p, "new %s(%s)", platform, arguments(p));
      }
      if (platform && !strcmp(platform, "$KParcelUuid")) {
        return fmt(p, "new $KParcelUuid(%s)", arguments(p));
      }
      if (platform && (android_background_constructor(platform) ||
                       !strcmp(platform, "$KNotificationChannel") ||
                       !strcmp(platform, "$KNotificationBuilder") ||
                       !strcmp(platform, "$KNotificationActionBuilder") ||
                       !strcmp(platform, "$KTimePickerDialog") ||
                       !strcmp(platform, "$KDatePickerDialog"))) {
        return fmt(p, "new %s(%s)", platform, arguments(p));
      }
      if (platform && !strncmp(platform, "$KZ", 3)) {
        return fmt(p, "new %s(%s)", platform, arguments(p));
      }
      if (platform && !strcmp(platform, "$KMediaPlayer")) {
        return collection_result(p, &p->media_players,
                                 fmt(p, "new $KMediaPlayer(%s)", arguments(p)));
      }
      if (platform && !strcmp(platform, "$KAudioRecord")) {
        return fmt(p, "new $KAudioRecord(%s)", arguments(p));
      }
      if (platform && !strcmp(platform, "$KIntent")) {
        return collection_result(p, &p->intent_expressions,
                                 fmt(p, "new $KIntent(%s)", arguments(p)));
      }
    }
    if (owner && !strcmp(owner, "java.io.DataInputStream") && at(p, "(")) {
      p->bytes_used = 1;
      return fmt(p, "new $KDataInputStream(%s)", arguments(p));
    }
    if (!owner && !strcmp(n, "String") && !has(p->results, n) && take(p, "(")) {
      Text args = "";
      int count = 0;
      while (!take(p, ")")) {
        Text charset = lookup(p->type_imports, "Charsets");
        if (count == 3 && !has(p->locals, "Charsets") && !has(p->fields, "Charsets") &&
            !lookup(p->source_types, "Charsets") &&
            (!charset || !strcmp(charset, "kotlin.text.Charsets"))) {
          Parser look = *p;
          if (take(&look, "Charsets") && take(&look, ".") && take(&look, "US_ASCII")) {
            take(&look, ",");
            need(&look, ")");
            *p = look;
            p->bytes_used = 1;
            return fmt(p, "$kAscii(%s)", args);
          }
        }
        Text value = expr(p, 0);
        args = fmt(p, "%s%s%s", args, count++ ? "," : "", value);
        if (!take(p, ",")) {
          need(p, ")");
          break;
        }
      }
      return fmt(p, "String(%s)", args);
    }
    if (owner && !strcmp(owner, "java.io.ByteArrayInputStream") && at(p, "(")) {
      p->bytes_used = 1;
      return fmt(p, "new $KByteArrayInputStream(%s)", arguments(p));
    }
    if (owner && !strcmp(owner, "java.io.ByteArrayOutputStream") && at(p, "(")) {
      p->bytes_used = 1;
      return fmt(p, "new $KByteArrayOutputStream(%s)", arguments(p));
    }
    if (owner &&
        (!strcmp(owner, "java.nio.ByteBuffer") ||
         !strcmp(owner, "java.nio.ByteOrder")) &&
        at(p, ".")) {
      p->bytes_used = 1;
      return !strcmp(owner, "java.nio.ByteBuffer") ? "$KByteBuffer" : "$KByteOrder";
    }
    if (owner && (!strcmp(owner, "java.nio.ByteOrder.LITTLE_ENDIAN") ||
                  !strcmp(owner, "java.nio.ByteOrder.BIG_ENDIAN"))) {
      p->bytes_used = 1;
      return fmt(p, "$KByteOrder.%s", strrchr(owner, '.') + 1);
    }
    if (owner && !strcmp(owner, "android.os.Handler") && at(p, "(")) {
      Parser handler = *p;
      next(&handler);
      Text looper = lookup(p->type_imports, handler.token);
      if (looper && !strcmp(looper, "android.os.Looper")) {
        next(&handler);
        if (take(&handler, ".") && take(&handler, "getMainLooper") &&
            take(&handler, "(") && take(&handler, ")") && take(&handler, ")")) {
          *p = handler;
          p->android_context = p->pcm_used = p->map_used = 1;
          return "$kMainHandler";
        }
      }
    }
    if (owner && !strcmp(owner, "java.util.concurrent.atomic.AtomicBoolean") &&
        at(p, "(")) {
      Text value = arguments(p);
      return fmt(p,
                 "(($value:boolean)=>({get:()=>$value,set:(v:boolean)=>{$value=v;},"
                 "compareAndSet:(a:boolean,b:boolean)=>{if($value!==a)return "
                 "false;$value=b;return true;}}))(%s)",
                 *value ? value : "false");
    }
    if (p->in_suspend && coroutine_symbol(p, n, owner, "currentCoroutineContext") &&
        at(p, "(") && !has(p->results, n)) {
      need(p, "(");
      need(p, ")");
      p->jobs_used = 1;
      return "(yield (($c:any)=>$c.resume($c.context)))";
    }
    if ((owner &&
         !strcmp(owner,
                 "androidx.health.connect.client.permission.HealthPermission")) ||
        (!owner && !strcmp(n, "HealthPermission") &&
         has(p->wildcards, "androidx.health.connect.client.permission."))) {
      Parser look = *p;
      if (take(&look, ".") &&
          (at(&look, "getReadPermission") || at(&look, "getWritePermission"))) {
        Text mode = take(&look, "getReadPermission") ? "READ" : "WRITE";
        if (!strcmp(mode, "WRITE")) {
          next(&look);
        }
        if (take(&look, "(") && letter(*look.token)) {
          size_t position = look.start;
          Text first = name(&look);
          Text descriptor = class_literal(&look, first, position);
          if (descriptor && strcmp(descriptor, look.literals->key) &&
              take(&look, ")")) {
            look.literals->health_permission = mode;
            *p = look;
            return p->literals->key;
          }
        }
      }
    }
    Text edge = android_edge_to_edge(p, n, owner);
    if (edge) {
      return edge;
    }
    Text constant = android_constant(p, n, owner);
    if (constant) {
      return constant;
    }
    Text camera = camera_expression(p, n, owner);
    if (camera) {
      return camera;
    }
    Text location = location_compat(p, n, owner);
    if (location) {
      return location;
    }
    Text external = calendar_expression(p, n, owner);
    if (external || (external = tls_expression(p, n, owner))) {
      return external;
    }
    Text health = health_expression(p, n, owner);
    if (health) {
      return health;
    }
    if ((owner && !strcmp(owner, "android.provider.DocumentsContract")) ||
        (!owner && !strcmp(n, "DocumentsContract") &&
         has(p->wildcards, "android.provider."))) {
      p->content_access_used = p->android_context = p->map_used = p->sequence_used =
          p->android_uri = 1;
      return "$KDocumentsContract";
    }
    if ((owner && !strcmp(owner, "android.media.RingtoneManager")) ||
        (!owner && !strcmp(n, "RingtoneManager") &&
         has(p->wildcards, "android.media.") && !lookup(p->source_types, n))) {
      p->activity_result_used = p->android_context = p->intent_used = p->map_used = 1;
      return "$KRingtoneManager";
    }
    if (owner && !strcmp(owner, "android.os.SystemClock.elapsedRealtime") &&
        at(p, "(")) {
      p->android_context = p->gatt_used = p->map_used = 1;
      return "$KSystemClock.elapsedRealtime";
    }
    if (at(p, ".")) {
      Parser look = *p;
      Text os = owner;
      if (!os && has(p->wildcards, "android.os.") &&
          (!strcmp(n, "Build") || !strcmp(n, "SystemClock"))) {
        os = fmt(p, "android.os.%s", n);
      }
      if (!strcmp(n, "android") && take(&look, ".") && take(&look, "os") &&
          take(&look, ".") && letter(*look.token)) {
        os = fmt(p, "android.os.%s", next(&look));
      }
      if (os &&
          (!strcmp(os, "android.os.Build") || !strcmp(os, "android.os.SystemClock"))) {
        Parser check = look;
        int build = !strcmp(os, "android.os.Build");
        if (take(&check, ".") && (build ? (take(&check, "VERSION") &&
                                           take(&check, ".") && take(&check, "SDK_INT"))
                                        : at(&check, "elapsedRealtime"))) {
          *p = look;
          p->android_context = p->gatt_used = p->map_used = 1;
          return build ? "$KBuild" : "$KSystemClock";
        }
      }
      if (kotlin_uuid(p, n, owner)) {
        return "$KUUID";
      }
      Text android_type = android_context_type(p, n);
      if (android_type && (!strcmp(android_type, "$KScanFilter") ||
                           !strcmp(android_type, "$KScanSettings"))) {
        Parser builder = *p;
        if (take(&builder, ".") && take(&builder, "Builder") && take(&builder, "(") &&
            take(&builder, ")")) {
          *p = builder;
          return fmt(p, "new %sBuilder()", android_type);
        }
      }
      if (android_type && !strcmp(android_type, "$KNotification")) {
        Parser look = *p;
        need(&look, ".");
        int action = take(&look, "Action") && take(&look, ".");
        if (take(&look, "Builder") && at(&look, "(")) {
          *p = look;
          Text result =
              fmt(p, "new %s(%s)",
                  action ? "$KNotificationActionBuilder" : "$KNotificationBuilder",
                  arguments(p));
          return action ? result
                        : collection_result(p, &p->notification_builders, result);
        }
      }
      if (android_type) {
        return android_type;
      }
    }
    if (at(p, "(") && !has(p->results, n)) {
      int supervisor = coroutine_symbol(p, n, owner, "SupervisorJob");
      if (supervisor || coroutine_symbol(p, n, owner, "Job")) {
        Text parent = arguments(p);
        p->jobs_used = 1;
        return fmt(p, "new $KJob(%s,%s)", *parent ? parent : "null",
                   supervisor ? "true" : "false");
      }
      if (coroutine_symbol(p, n, owner, "CoroutineScope")) {
        p->jobs_used = 1;
        return fmt(p, "new $KScope(%s)", arguments(p));
      }
    }
    if (coroutine_symbol(p, n, owner, "CompletableDeferred") && !has(p->results, n) &&
        (at(p, "<") || at(p, "("))) {
      if (take(p, "<")) {
        type(p);
        need(p, ">");
      }
      p->jobs_used = 1;
      Parser look = *p;
      if (take(&look, "(") && (at(&look, "value") || at(&look, "parent"))) {
        int initial = at(&look, "value");
        next(&look);
        if (take(&look, "=")) {
          *p = look;
          Text arg = expr(p, 0);
          take(p, ",");
          need(p, ")");
          return fmt(p, "new $KDeferred(%s,%s)", arg, initial ? "true" : "false");
        }
      }
      return fmt(p, "new $KDeferred(%s)", arguments(p));
    }
    if (p->in_suspend && coroutine_symbol(p, n, owner, "withTimeoutOrNull") &&
        !has(p->results, n) && at(p, "(")) {
      Text ms = arguments(p);
      p->jobs_used = 1;
      return fmt(p, "(yield* $kScoped(%s,%s))", ms, named_lambda(p, SUSPEND_LAMBDA, n));
    }
    if (p->in_suspend && coroutine_symbol(p, n, owner, "delay") &&
        !has(p->results, n) && at(p, "(")) {
      p->jobs_used = 1;
      return fmt(p, "(yield* $kDelay(%s))", arguments(p));
    }
    Name *scope = find_name(p->locals, "$coroutineReceiver");
    if (scope && !strcmp(n, "coroutineContext") && at(p, "[")) {
      Parser look = *p;
      next(&look);
      if (coroutine_symbol(p, look.token, lookup(p->type_imports, look.token), "Job") &&
          !has(p->locals, look.token) && !has(p->fields, look.token)) {
        next(&look);
        if (take(&look, "]")) {
          *p = look;
          return fmt(p, "%s.job", scope->access);
        }
      }
    }
    if (coroutine_symbol(p, n, owner, "runBlocking") && !has(p->results, n) &&
        at(p, "{")) {
      p->blocking_used = p->jobs_used = 1;
      return fmt(p, "$kRunBlocking(%s)", named_lambda(p, SUSPEND_LAMBDA, n));
    }
    if (p->in_suspend && coroutine_symbol(p, n, owner, "coroutineScope") &&
        !has(p->results, n) && at(p, "{")) {
      p->jobs_used = 1;
      return fmt(p, "(yield* $kScoped(null,%s,true))",
                 named_lambda(p, SUSPEND_LAMBDA, n));
    }
    if (scope && coroutine_symbol(p, n, owner, "async") && !has(p->results, n) &&
        (at(p, "{") || at(p, "("))) {
      Text args = at(p, "(") ? arguments(p) : "";
      Text work = named_lambda(p, SUSPEND_LAMBDA, n);
      p->jobs_used = 1;
      return collection_result(
          p, &p->async_expressions,
          fmt(p, "%s.$async(%s%s%s)", scope->access, args, *args ? "," : "", work));
    }
    if (coroutine_symbol(p, n, owner, "Dispatchers")) {
      Parser look = *p;
      if (take(&look, ".") && take(&look, "Main")) {
        Parser immediate = look;
        int now = take(&immediate, ".") && take(&immediate, "immediate");
        *p = now ? immediate : look;
        p->jobs_used = 1;
        return now ? "$kImmediate" : "$kMain";
      }
      look = *p;
      if (take(&look, ".") && (at(&look, "IO") || at(&look, "Default"))) {
        Text dispatcher = at(&look, "IO") ? "$kIO" : "$kDefault";
        next(&look);
        *p = look;
        p->jobs_used = 1;
        if (take(&look, ".") && take(&look, "limitedParallelism")) {
          *p = look;
          need(p, "(");
          Text limit = expr(p, 0);
          take(p, ",");
          need(p, ")");
          return fmt(p, "$kLimited(%s,%s)", dispatcher, limit);
        }
        return dispatcher;
      }
      look = *p;
      if (take(&look, ".") && take(&look, "Unconfined")) {
        *p = look;
        p->jobs_used = 1;
        return "$kUnconfined";
      }
    }
    Text flow = state_flow_primary(p, n, owner);
    if (flow) {
      return flow;
    }
    if (at(p, "(") && !has(p->results, n) &&
        (owner
             ? !strcmp(owner, "kotlinx.coroutines.sync.Mutex")
             : !strcmp(n, "Mutex") && has(p->wildcards, "kotlinx.coroutines.sync."))) {
      p->mutex_used = 1;
      need(p, "(");
      Parser look = *p;
      if (take(&look, "locked") && take(&look, "=")) {
        *p = look;
      }
      Text locked = at(p, ")") ? "" : expr(p, 0);
      take(p, ",");
      need(p, ")");
      return fmt(p, "new $KMutex(%s)", locked);
    }
    Text zip = kotlin_zip_constructor(p, n, owner);
    if (zip) {
      return fmt(p, "new %s(%s)", zip, arguments(p));
    }
    Text time_value = kotlin_time_primary(p, n, owner, kind);
    if (time_value) {
      return time_value;
    }
    if (!has(p->results, n) &&
        (owner ? !strcmp(owner, "kotlinx.coroutines.withContext")
               : p->coroutine_star && !strcmp(n, "withContext")) &&
        at(p, "(")) {
      Parser context = *p;
      next(&context);
      Text token = context.token;
      if (!has(p->locals, token) && !has(p->fields, token) &&
          coroutine_symbol(p, token, lookup(p->type_imports, token),
                           "NonCancellable")) {
        next(&context);
        if (take(&context, ")") && at(&context, "{")) {
          *p = context;
          p->jobs_used = 1;
          return fmt(p, "(yield* $kScoped(null,%s))",
                     named_lambda(p, SUSPEND_LAMBDA, n));
        }
      }
      Text args = arguments(p);
      if (!at(p, "{")) {
        return fmt(p, "(yield* withContext(%s))", args);
      }
      Text work = named_lambda(p, SUSPEND_LAMBDA, n);
      if (job_dispatcher(args)) {
        p->jobs_used = 1;
        return fmt(p, "(yield* $kScoped(null,%s,true,%s))", work, args);
      }
      return fmt(p, "(yield* withContext(%s,%s))", args, work);
    }
    if (!has(p->results, n) &&
        (owner ? !strcmp(owner, "kotlinx.coroutines.launch")
               : p->coroutine_star && !strcmp(n, "launch")) &&
        at(p, "{")) {
      p->jobs_used = 1;
      return fmt(p, "$jobScope.launch(%s)", named_lambda(p, SUSPEND_LAMBDA, n));
    }
    if (!strcmp(n, "sequence") && !owner && !has(p->results, n) && at(p, "{")) {
      p->sequence_used = 1;
      p->in_sequence++;
      Text build = named_lambda(p, SUSPEND_LAMBDA, n);
      p->in_sequence--;
      return fmt(p, "new $Sequence<any>(%s)", build);
    }
    if (p->in_sequence && !strcmp(n, "yield") && !has(p->results, n) && at(p, "(")) {
      need(p, "(");
      Text value = expr(p, 0);
      take(p, ",");
      need(p, ")");
      return fmt(p, "(yield %s)", value);
    }
    if ((owner ? !strcmp(owner, "kotlin.text.buildString")
               : !strcmp(n, "buildString")) &&
        !has(p->results, n) && (at(p, "{") || at(p, "("))) {
      Text capacity = "16";
      if (take(p, "(") && !take(p, ")")) {
        Parser arg = *p;
        if (take(&arg, "capacity") && take(&arg, "=")) {
          *p = arg;
        }
        capacity = expr(p, 0);
        take(p, ",");
        need(p, ")");
      }
      p->builder_used = 1;
      Text block = named_lambda(p, STRING_BUILDER_LAMBDA, n);
      return fmt(
          p,
          "(($capacity:number)=>{const $buffer=new "
          "$StringBuilder($capacity);(%s)($buffer);return $buffer.toString();})(%s)",
          block, capacity);
    }
    if (!strcmp(n, "StringBuilder") &&
        (!owner || !strcmp(owner, "java.lang.StringBuilder") ||
         !strcmp(owner, "kotlin.text.StringBuilder")) &&
        at(p, "(")) {
      p->builder_used = 1;
      return fmt(p, "new $StringBuilder(%s)", arguments(p));
    }
    if (!strcmp(n, "Thread") && (!owner || !strcmp(owner, "java.lang.Thread"))) {
      Parser look = *p;
      if (take(&look, ".") && take(&look, "holdsLock") && at(&look, "(")) {
        *p = look;
        p->monitor_used = 1;
        return fmt(p, "$holdsLock(%s)", arguments(p));
      }
    }
    if (!strcmp(n, "run") && !owner && !has(p->results, n) && at(p, "{")) {
      p->in_use++;
      Text callback = named_lambda(p, 0, n);
      p->in_use--;
      return fmt(p, "(%s)()", callback);
    }
    if (!strcmp(n, "synchronized") &&
        (!owner || !strcmp(owner, "kotlin.synchronized")) && !has(p->results, n) &&
        at(p, "(")) {
      need(p, "(");
      Text lock = expr(p, 0);
      need(p, ")");
      p->monitor_used = 1;
      Text callback = named_lambda(p, 0, n);
      return fmt(
          p, "(($lock:any)=>{$enter($lock);try{return (%s)();}finally{$exit();}})(%s)",
          callback, lock);
    }
    if ((owner && !strcmp(owner, "java.time.LocalDate")) ||
        (!owner && p->time_star && !strcmp(n, "LocalDate"))) {
      Parser look = *p;
      if (take(&look, ":") && take(&look, ":") && take(&look, "parse")) {
        *p = look;
        p->calendar = 1;
        return "(($s:string)=>$calendar('LocalDate','parse',$s))";
      }
      Parser today = look;
      if (take(&today, ".") && take(&today, "now") && take(&today, "(") &&
          take(&today, ")")) {
        *p = today;
        p->calendar = 1;
        return "$calendar('LocalDate','now')";
      }
      if (take(&look, ".") && (at(&look, "parse") || at(&look, "of") ||
                               at(&look, "ofEpochDay") || at(&look, "ofYearDay"))) {
        Text method = next(&look);
        *p = look;
        p->calendar = 1;
        return fmt(p, "$calendar('LocalDate','%s',%s)", method, arguments(p));
      }
    }
    if (!owner && !strcmp(n, "android")) {
      Parser path = *p;
      if (take(&path, ".") && take(&path, "net") && take(&path, ".") &&
          take(&path, "Uri") && take(&path, ".") && take(&path, "parse")) {
        *p = path;
        p->android_uri = 1;
        return "$AndroidUri.parse";
      }
    }
    if (owner && !strcmp(owner, "android.net.Uri")) {
      Parser look = *p;
      if ((take(&look, ".") || (take(&look, ":") && take(&look, ":"))) &&
          take(&look, "parse")) {
        *p = look;
        p->android_uri = 1;
        return "$AndroidUri.parse";
      }
    }
    if (!strcmp(n, "String") && !owner && take(p, ":")) {
      need(p, ":");
      need(p, "toInt");
      p->decimal = 1;
      return "(($s:string)=>{const v=$decimal($s,false);if(v===null)throw "
             "{$exception:'NumberFormatException',message:'For input string: "
             "'+JSON.stringify($s)};return v;})";
    }
  }
  if (!strcmp(n, "Char") && at(p, ":")) {
    Parser look = *p;
    next(&look);
    if (at(&look, ":")) {
      next(p);
      next(p);
      if (take(p, "isDigit")) {
        p->char_predicate |= 2;
        return "$isDigit";
      }
      if (take(p, "digitToInt")) {
        p->char_predicate |= 6;
        return "$digitToInt";
      }
      if (take(p, "digitToIntOrNull")) {
        p->char_predicate |= 6;
        return "$digitOrNull";
      }
      need(p, "isLetterOrDigit");
      p->char_predicate |= 1;
      return "$isLetterOrDigit";
    }
  }
  Name *binding = lexical_local(p, n);
  if (binding && binding->access && p->android_context &&
      !strcmp(n, "contentResolver") && strstr(binding->access, ".contentResolver")) {
    p->content_access_used = p->android_uri = p->sequence_used = 1;
  }
  if (binding && binding->access && p->android_context && !strcmp(n, "startActivity") &&
      strstr(binding->access, ".startActivity")) {
    p->activity_result_used = p->intent_used = p->map_used = 1;
  }
  if (!binding) {
    binding = find_name(p->fields, n);
  }
  if (binding && binding->access && !strcmp(binding->access, "$onDrawBehind")) {
    return named_lambda(p, DRAW_LAMBDA, n);
  }
  if (binding && binding->access && !strcmp(binding->access, "$onDispose")) {
    if (take(p, "(")) {
      if (!take(p, ")")) {
        Text cleanup = at(p, "{") ? named_lambda(p, CLEANUP_LAMBDA, n) : expr(p, 0);
        take(p, ",");
        need(p, ")");
        return fmt(p, "({$cleanup:%s})", cleanup);
      }
    }
    return fmt(p, "({$cleanup:%s})", named_lambda(p, CLEANUP_LAMBDA, n));
  }
  if (binding) {
    if (binding->pending_init == 2 && !at(p, "=")) {
      source_error(p->src, position, "variable read before initialization: %s", n);
    }
    if (binding->pending_init && p->init_depth && !at(p, "=")) {
      source_error(p->src, position, "property read before initialization: %s", n);
    }
    *kind = binding->numeric;
  } else {
    /* A private declaration is stored under the name of its file. */
    Text hidden = lookup(p->private_names, n);
    Name *slot = hidden ? find_name(p->locals, hidden) : NULL;
    if (slot) {
      *kind = slot->numeric;
    }
  }
  if (!binding && !has(p->results, n)) {
    Text store = datastore_call(p, n);
    if (store) {
      return store;
    }
  }
  if (!binding && !strcmp(n, "kotlinx") && p->in_suspend) {
    Parser look = *p;
    if (take(&look, ".") && take(&look, "coroutines") && take(&look, ".") &&
        take(&look, "delay") && at(&look, "(")) {
      *p = look;
      p->jobs_used = 1;
      return fmt(p, "(yield* $kDelay(%s))", arguments(p));
    }
  }
  if (!binding && !strcmp(n, "android")) {
    Parser look = *p;
    if (take(&look, ".") && take(&look, "widget") && take(&look, ".") &&
        take(&look, "Toast") && take(&look, ".") && at(&look, "makeText")) {
      need(p, ".");
      need(p, "widget");
      need(p, ".");
      need(p, "Toast");
      return android_context_type(p, "android.widget.Toast");
    }
  }
  if (!binding && !strcmp(n, "kotlin")) {
    Parser look = *p;
    if (take(&look, ".") && take(&look, "math") && take(&look, ".") &&
        (at(&look, "abs") || at(&look, "sqrt"))) {
      *p = look;
      if (take(p, "abs")) {
        return "Math.abs";
      }
      take(p, "sqrt");
      return "Math.sqrt";
    }
  }
  if (!binding && !strcmp(n, "kotlin")) {
    Parser look = *p;
    if (take(&look, ".") && take(&look, "random") && take(&look, ".") &&
        take(&look, "Random")) {
      *p = look;
      p->random_used = 1;
      if (at(p, "(")) {
        return fmt(p, "new $KRandom(%s)", arguments(p));
      }
      look = *p;
      return take(&look, ".") && at(&look, "Default") ? "$KRandom" : "$KRandom.Default";
    }
  }
  if (!binding && p->random_import && !strcmp(n, p->random_import)) {
    p->random_used = 1;
    if (at(p, "(")) {
      return fmt(p, "new $KRandom(%s)", arguments(p));
    }
    return "$KRandom";
  }
  if (!binding && room_symbol(p, n, "Room") && at(p, ".")) {
    Parser look = *p;
    next(&look);
    if (take(&look, "databaseBuilder")) {
      *p = look;
      need(p, "(");
      Text context = expr(p, 0);
      need(p, ",");
      Text cls = name(p);
      need(p, ":");
      need(p, ":");
      need(p, "class");
      need(p, ".");
      need(p, "java");
      need(p, ",");
      Text filename = expr(p, 0);
      take(p, ",");
      need(p, ")");
      need(p, ".");
      need(p, "build");
      need(p, "(");
      need(p, ")");
      return fmt(p, "%s.$open(%s,%s)", cls, context, filename);
    }
  }
  /* Preserve fully qualified graphics references without changing imports. */
  if (!binding && !strcmp(n, "androidx")) {
    Parser q = *p;
    if (take(&q, ".") && take(&q, "compose") && take(&q, ".") && take(&q, "ui") &&
        take(&q, ".") && take(&q, "graphics") && take(&q, ".") &&
        (at(&q, "Shadow") || at(&q, "Color"))) {
      n = fmt(p, "androidx.compose.ui.graphics.%s", next(&q));
      *p = q;
    }
  }
  if (!binding && !strcmp(n, "androidx")) {
    Parser q = *p;
    if (take(&q, ".") && take(&q, "compose") && take(&q, ".")) {
      if (take(&q, "material3") && take(&q, ".") && letter(*q.token)) {
        Text qualified = fmt(p, "androidx.compose.material3.%s", next(&q));
        if (at(&q, "(") || at(&q, "{")) {
          Text built = compose_builtin(&q, qualified, position);
          if (built) {
            *p = q;
            return built;
          }
        }
      } else if (at(&q, "ui")) {
        next(&q);
        need(&q, ".");
        if (take(&q, "res") && take(&q, ".") && take(&q, "painterResource") &&
            at(&q, "(")) {
          Text painter =
              compose_builtin(&q, "androidx.compose.ui.res.painterResource", position);
          *p = q;
          return painter;
        }
        if (!(take(&q, "text") && take(&q, ".") && take(&q, "style") && take(&q, ".") &&
              (at(&q, "TextAlign") || at(&q, "TextOverflow")))) {
          q = *p;
        } else {
          n = fmt(p, "androidx.compose.ui.text.style.%s", next(&q));
          *p = q;
        }
      }
    }
  }
  /* Resolve fully qualified layouts without changing imports in the body. */
  if (!binding && !strcmp(n, "androidx")) {
    Parser look = *p;
    if (take(&look, ".") && take(&look, "compose") && take(&look, ".") &&
        take(&look, "foundation") && take(&look, ".") && take(&look, "layout") &&
        take(&look, ".") && letter(*look.token)) {
      Text layout = next(&look);
      if ((at(&look, "(") || at(&look, "{")) &&
          (!strcmp(layout, "Column") || !strcmp(layout, "Row") ||
           !strcmp(layout, "FlowRow") || !strcmp(layout, "Box"))) {
        *p = look;
        Text qualified = fmt(p, "androidx.compose.foundation.layout.%s", layout);
        return foundation_layout(p, qualified, position);
      }
    }
  }
  if (!binding) {
    Text theme = material_theme_value(p, n);
    if (theme) {
      return theme;
    }
  }
  if (!binding && !lookup(p->source_types, n) && at(p, ".")) {
    Parser look = *p;
    next(&look);
    Parser activity = look;
    if ((drawing_symbol(p, n, "androidx.activity.compose.", "LocalActivity") ||
         (!strcmp(n, "androidx") && take(&activity, "activity") &&
          take(&activity, ".") && take(&activity, "compose") && take(&activity, ".") &&
          take(&activity, "LocalActivity") && take(&activity, "."))) &&
        take(&activity, "current")) {
      if (!p->rendering && !p->collecting) {
        source_error(p->src, position, "LocalActivity.current outside composition");
      }
      *p = activity;
      p->compose_used = 1;
      return "(($compositionContext($scope) as any).$localActivity??null)";
    }
    if (drawing_symbol(p, n, "androidx.lifecycle.compose.", "LocalLifecycleOwner") &&
        take(&look, "current")) {
      if (!p->rendering && !p->collecting) {
        source_error(p->src, position,
                     "LocalLifecycleOwner.current outside composition");
      }
      *p = look;
      p->state_flow_used = p->lifecycle_used = 1;
      return "$getLifeOwner()";
    }
    if (drawing_symbol(p, n, "androidx.lifecycle.", "Lifecycle") &&
        take(&look, "State")) {
      *p = look;
      p->state_flow_used = p->lifecycle_used = 1;
      return "$KLife";
    }
  }
  if (!binding && !lookup(p->source_types, n) &&
      drawing_symbol(p, n, "androidx.compose.ui.platform.", "LocalContext") &&
      at(p, ".")) {
    Parser look = *p;
    next(&look);
    if (take(&look, "current")) {
      if (!p->rendering && !p->collecting) {
        source_error(p->src, position, "LocalContext.current outside composition");
      }
      *p = look;
      p->compose_used = p->android_context = p->map_used = 1;
      return "($compositionContext($scope) as $KContext)";
    }
  }
  if (!binding && at(p, ".") &&
      (material_symbol(p, n, "SnackbarDuration") ||
       material_symbol(p, n, "SnackbarResult"))) {
    next(p);
    Text value = name(p);
    int valid = material_symbol(p, n, "SnackbarDuration")
                    ? !strcmp(value, "Short") || !strcmp(value, "Long") ||
                          !strcmp(value, "Indefinite")
                    : !strcmp(value, "Dismissed") || !strcmp(value, "ActionPerformed");
    if (!valid) {
      source_error(p->src, position, "unknown %s member: %s", n, value);
    }
    return fmt(p, "'%s'", value);
  }
  if (!binding && material_symbol(p, n, "MaterialTheme") && at(p, ".")) {
    Parser look = *p;
    next(&look);
    if (at(&look, "colorScheme") || at(&look, "typography") || at(&look, "shapes")) {
      if (!p->rendering && !p->collecting) {
        source_error(p->src, position, "MaterialTheme value outside composition");
      }
      p->compose_used = p->material_used = 1;
      next(p);
      return fmt(p, "$materialValue($scope,'%s')", next(p));
    }
  }
  Text ui_type = binding ? NULL : strchr(n, '.') ? n : lookup(p->type_imports, n);
  if (!binding && !lookup(p->source_types, n) &&
      drawing_symbol(p, n, "androidx.compose.material.icons.", "Icons")) {
    Parser icon = *p;
    if (take(&icon, ".") && take(&icon, "Rounded") && take(&icon, ".") &&
        letter(*icon.token)) {
      Text key = next(&icon);
      Text path = lookup(icon.type_imports, key);
      const char prefix[] = "androidx.compose.material.icons.rounded.";
      if (path && !strncmp(path, prefix, sizeof prefix - 1)) {
        key = path + sizeof prefix - 1;
      } else if (!has(icon.wildcards, prefix)) {
        source_error(p->src, position, "missing rounded icon import: %s", key);
      }
      for (size_t i = 0; i < sizeof rounded_icons / sizeof *rounded_icons; i++) {
        if (!strcmp(key, rounded_icons[i].name)) {
          *p = icon;
          return rounded_icons[i].paths;
        }
      }
      source_error(p->src, position, "unsupported rounded icon: %s", key);
    }
  }
  if (!binding && drawing_symbol(p, n, "androidx.compose.ui.graphics.", "StrokeCap") &&
      take(p, ".")) {
    if (take(p, "Round")) {
      return "'round'";
    }
    if (take(p, "Butt")) {
      return "'butt'";
    }
    if (take(p, "Square")) {
      return "'square'";
    }
    source_error(p->src, position, "unknown StrokeCap");
  }
  if (ui_type && !strcmp(ui_type, "androidx.compose.ui.text.style.TextOverflow") &&
      take(p, ".")) {
    if (take(p, "Ellipsis")) {
      return "'ellipsis'";
    }
    if (take(p, "Clip")) {
      return "'clip'";
    }
    if (take(p, "Visible")) {
      return "'visible'";
    }
    source_error(p->src, p->start, "unsupported TextOverflow");
  }
  if (ui_type && !strcmp(ui_type, "androidx.compose.ui.text.style.TextAlign") &&
      take(p, ".")) {
    if (take(p, "Center")) {
      return "'center'";
    }
    if (take(p, "Left")) {
      return "'left'";
    }
    if (take(p, "Right")) {
      return "'right'";
    }
    if (take(p, "Start")) {
      return "'start'";
    }
    if (take(p, "End")) {
      return "'end'";
    }
    if (take(p, "Justify")) {
      return "'justify'";
    }
    source_error(p->src, p->start, "unsupported TextAlign");
  }
  if (ui_type && !strcmp(ui_type, "androidx.compose.foundation.text.KeyboardOptions") &&
      take(p, "(")) {
    need(p, "keyboardType");
    need(p, "=");
    Text keyboard = expr(p, 0);
    take(p, ",");
    need(p, ")");
    return keyboard;
  }
  if (ui_type && !strcmp(ui_type, "androidx.compose.ui.text.input.KeyboardType") &&
      take(p, ".")) {
    const char *names[] = {"Text", "Ascii", "Number", "Password", "NumberPassword",
                           "Uri",  "Email", "Phone",  "Decimal"};
    const char *values[] = {"'text'",     "'ascii'",           "'number'",
                            "'password'", "'number-password'", "'uri'",
                            "'email'",    "'phone'",           "'decimal'"};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
      if (take(p, names[i])) {
        return values[i];
      }
    }
    source_error(p->src, p->start, "unsupported keyboard type");
  }
  if (ui_type &&
      !strcmp(ui_type, "androidx.compose.ui.text.input.PasswordVisualTransformation") &&
      take(p, "(")) {
    need(p, ")");
    return "'password'";
  }
  if (ui_type &&
      !strcmp(ui_type, "androidx.compose.ui.text.input.VisualTransformation") &&
      take(p, ".")) {
    need(p, "None");
    return "'none'";
  }
  if (!binding && !lookup(p->source_types, n) &&
      (ui_type ? !strcmp(ui_type, "androidx.compose.ui.graphics.Color")
               : !strcmp(n, "Color") &&
                     has(p->wildcards, "androidx.compose.ui.graphics."))) {
    Parser arg = *p;
    if (take(&arg, ".")) {
      static const struct {
        Text name, color;
      } colors[] = {{"Black", "0xff000000"},   {"DarkGray", "0xff444444"},
                    {"Gray", "0xff888888"},    {"LightGray", "0xffcccccc"},
                    {"White", "0xffffffff"},   {"Red", "0xffff0000"},
                    {"Green", "0xff00ff00"},   {"Blue", "0xff0000ff"},
                    {"Yellow", "0xffffff00"},  {"Cyan", "0xff00ffff"},
                    {"Magenta", "0xffff00ff"}, {"Transparent", "0x00000000"}};

      for (size_t i = 0; i < sizeof colors / sizeof *colors; i++) {
        if (take(&arg, colors[i].name)) {
          *p = arg;
          return collection_result(p, &p->color_expressions, colors[i].color);
        }
      }
    } else if (take(&arg, "(") && !at(&arg, ")")) {
      Parser named = arg;
      if (take(&named, "color") && take(&named, "=")) {
        arg = named;
      }
      Numeric color_kind;
      Text argb = typed_expr(&arg, 0, &color_kind);
      take(&arg, ",");
      if (take(&arg, ")")) {
        if (color_kind == SINGLE || color_kind == FLOATING) {
          source_error(p->src, position, "packed Color requires an integer");
        }
        *p = arg;
        return collection_result(p, &p->color_expressions,
                                 fmt(p, "(($argb:number)=>$argb>>>0)(%s)", argb));
      }
    }
  }
  if (!binding && !strcmp(n, "zxImage") && at(p, "(") && !has(p->results, n)) {
    need(p, "(");
    Text path = next(p);
    if (*path != '"') {
      source_error(p->src, position, "zxImage requires a file path");
    }
    need(p, ")");
    Text image = fmt(p, "$image%u_%zu", p->file_id, position);
    associate(p, &p->images, image, declared_image(p, position, path));
    return image;
  }
  if (!binding && (at(p, "(") || at(p, "{") || at(p, "<"))) {
    Text built = compose_builtin(p, n, position);
    if (built) {
      return built;
    }
  }
  if (binding && binding->access && !strncmp(binding->access, "this.$extension_", 16) &&
      at(p, "(")) {
    Name *receiver = find_name(p->locals, "$coroutineReceiver");
    if (receiver) {
      Text args = arguments(p);
      Text call = fmt(p, "%s(%s%s%s)", binding->access, receiver->access,
                      *args ? "," : "", args);
      return binding->suspends ? fmt(p, "(yield* %s)", call) : call;
    }
  }
  /* An unqualified extension uses the enclosing receiver, even inside a
   * suspending lambda. Locals and actual members retain priority. */
  Name *implicit_owner =
      p->receiver && !binding ? find_name(p->locals, "$extensionOwner") : NULL;
  Text implicit_receiver = "$receiver";
  if (!implicit_owner && !binding) {
    implicit_owner = find_name(p->fields, "$androidService");
    implicit_receiver = "this";
  }
  Text implicit_type = implicit_owner ? implicit_owner->declared_type
                       : !binding && p->activity_receiver ? "$KContext"
                                                          : NULL;
  if (implicit_type) {
    Text hidden = lookup(p->private_names, n);
    Text key = hidden ? hidden : n;
    int call = at(p, "(");
    Name *items = call ? p->extensions : p->extension_getters;
    for (Name *candidate = items; candidate; candidate = candidate->next) {
      if (strcmp(candidate->name, key) || !candidate->declared_type ||
          (strcmp(candidate->declared_type, implicit_type) &&
           (strcmp(candidate->declared_type, "$KContext") ||
            strcmp(implicit_type, "$KService")))) {
        continue;
      }
      if (!call) {
        *kind = candidate->numeric;
        return fmt(p, "$get_%s(%s)", key, implicit_receiver);
      }
      unsigned count = 0;
      Text args = counted_arguments(p, NULL, &count);
      /* An implicit extension can share its name with a package function.
       * Count parsed arguments, including nested calls as one argument. */
      if (candidate->signature_known &&
          (count < candidate->required_args ||
           (!candidate->variadic && count > candidate->fixed_args))) {
        return fmt(p, "%s(%s)", reference(p, n), args);
      }
      Text invoke = fmt(p, "$extension_%s(%s%s%s)", key, implicit_receiver,
                        *args ? "," : "", args);
      if (candidate->suspends && p->in_suspend) {
        invoke = fmt(p, "(yield* %s)", invoke);
      }
      *kind = candidate->numeric;
      Name *result = find_name(p->results, key);
      if (result && result->declared_type &&
          !strcmp(result->declared_type, "$KNotificationBuilder")) {
        return collection_result(p, &p->notification_builders, invoke);
      }
      return invoke;
    }
  }
  n = reference(p, n);
  if (at(p, "(") || at(p, "{")) {
    Name *callee =
        binding ? (binding->content ? binding : NULL) : find_name(p->composables, n);
    if (callee) {
      *kind = callee->numeric;
      return compose_call(p, n, position, callee);
    }
  }
  Text exception_type = lookup(p->type_imports, n);
  if (!binding && !lookup(p->source_types, n) && at(p, "(")) {
    if (exception_type && !strcmp(exception_type, "java.io.IOException")) {
      n = "IOException";
    }
    if (exception_type && !strcmp(exception_type, "java.lang.SecurityException")) {
      n = "SecurityException";
    }
  }
  if ((!binding && !lookup(p->source_types, n) && at(p, "(") &&
       ((exception_type && !strcmp(exception_type, "java.io.IOException")) ||
        (!strcmp(n, "SecurityException") &&
         (!exception_type ||
          !strcmp(exception_type, "java.lang.SecurityException"))))) ||
      !strcmp(n, "IllegalStateException") || !strcmp(n, "IllegalArgumentException") ||
      !strcmp(n, "Exception")) {
    Text message = arguments(p);
    return fmt(p, "({$exception:\"%s\",message:%s})", n, *message ? message : "null");
  }
  if (!binding && !has(p->results, n) && (at(p, "(") || at(p, "<")) &&
      (!strcmp(n, "mapOf") || !strcmp(n, "mutableMapOf") || !strcmp(n, "linkedMapOf") ||
       !strcmp(n, "emptyMap") || !strcmp(n, "sortedMapOf"))) {
    Text types = "any,any";
    if (take(p, "<")) {
      Text key = type(p);
      need(p, ",");
      Text value = type(p);
      need(p, ">");
      types = fmt(p, "%s,%s", key, value);
    }
    p->map_used = 1;
    return collection_result(p, &p->map_expressions,
                             fmt(p, "new $KMap<%s>([%s],%s)", types, arguments(p),
                                 !strcmp(n, "sortedMapOf") ? "true" : "false"));
  }
  if (!strcmp(n, "Pair") && at(p, "(")) {
    p->pair = 1;
    return fmt(p, "new $Pair(%s)", arguments(p));
  }
  if (p->receiver && !strcmp(n, "sorted") && take(p, "(")) {
    need(p, ")");
    return "$receiver.slice().sort(($a:any,$b:any)=>$a<$b?-1:$a>$b?1:0)";
  }
  if (!binding && !strcmp(n, "suspendCoroutine") && lookup(p->type_imports, n) &&
      !strcmp(lookup(p->type_imports, n), "kotlin.coroutines.suspendCoroutine")) {
    p->coroutine_used = 1;
    if (!p->in_suspend) {
      source_error(p->src, position, "suspendCoroutine outside suspend function");
    }
    if (take(p, "<")) {
      type(p);
      need(p, ">");
    }
    return fmt(p, "(yield %s)", lambda(p));
  }
  if (!binding && (!strcmp(n, "requireNotNull") || !strcmp(n, "checkNotNull")) &&
      at(p, "(") && !has(p->results, n) && !lookup(p->type_imports, n)) {
    need(p, "(");
    Text value = expr(p, 0), lazy = NULL;
    if (take(p, ",") && !at(p, ")")) {
      lazy = expr(p, 0);
      take(p, ",");
    }
    need(p, ")");
    if (at(p, "{") && !p->newline) {
      if (lazy) {
        source_error(p->src, p->start, "duplicate lazyMessage");
      }
      lazy = lambda(p);
    }
    return fmt(p,
               "(($v:any,$lazy:any)=>{if($v===null)throw "
               "{$exception:'%s',message:%s};return $v;})(%s,%s)",
               !strcmp(n, "requireNotNull") ? "IllegalArgumentException"
                                            : "IllegalStateException",
               lazy ? "String($lazy())" : "'Required value was null.'", value,
               lazy ? lazy : "null");
  }
  if (!strcmp(n, "println")) {
    return "$kPrintln";
  }
  if (((!strcmp(n, "List") || !strcmp(n, "MutableList")) &&
       (at(p, "(") || at(p, "<"))) ||
      ((!strcmp(n, "ByteArray") || !strcmp(n, "DoubleArray") ||
        !strcmp(n, "ShortArray")) &&
       at(p, "("))) {
    return indexed_collection(p, n);
  }
  if (!binding &&
      (!strcmp(n, "Int") || !strcmp(n, "Long") || !strcmp(n, "Float") ||
       !strcmp(n, "Double")) &&
      at(p, ".") && !lookup(p->source_types, n)) {
    Parser look = *p;
    next(&look);
    if (!strcmp(n, "Float") || !strcmp(n, "Double")) {
      int single = !strcmp(n, "Float");
      Text value = at(&look, "NaN")                 ? "NaN"
                   : at(&look, "POSITIVE_INFINITY") ? "Infinity"
                   : at(&look, "NEGATIVE_INFINITY") ? "(-Infinity)"
                   : at(&look, "MAX_VALUE")
                       ? (single ? "3.4028234663852886e38" : "1.7976931348623157e308")
                   : at(&look, "MIN_VALUE")
                       ? (single ? "1.401298464324817e-45" : "5e-324")
                       : NULL;
      if (value) {
        next(&look);
        *p = look;
        *kind = single ? SINGLE : FLOATING;
        return value;
      }
    }
    int low = at(&look, "MIN_VALUE");
    if (low || at(&look, "MAX_VALUE")) {
      next(&look);
      *p = look;
      if (!strcmp(n, "Long")) {
        *kind = WIDE_INTEGER;
        return low ? "(-9223372036854775808)" : "9223372036854775807";
      }
      *kind = INTEGER;
      return low ? "(-2147483648)" : "2147483647";
    }
  }
  if (!strcmp(n, "Short") && take(p, ".")) {
    *kind = INTEGER;
    if (take(p, "MIN_VALUE")) {
      return "(-32768)";
    }
    need(p, "MAX_VALUE");
    return "32767";
  }
  if (!binding && !has(p->results, n) && !strcmp(n, "repeat") && at(p, "(")) {
    Text args = arguments(p);
    if (!p->newline && at(p, "{")) {
      if (p->in_suspend) {
        Text fn = named_lambda(p, SUSPEND_LAMBDA, n);
        return fmt(
            p,
            "(yield* (function*($n:number,$f:any):Generator<any,any,any>{for(let "
            "$i=0;$i<$n;++$i)yield* $f($i);})(%s,%s))",
            args, fn);
      }
      Text body = named_lambda(p, INLINE_ITERATION, n);
      args = fmt(p, "%s,%s", args, body);
    }
    return fmt(
        p,
        "(($times:number,$action:any)=>{for(let $i=0;$i<$times;++$i)$action($i);})(%s)",
        args);
  }
  if ((!strcmp(n, "require") || !strcmp(n, "check")) && at(p, "(") && !binding &&
      !has(p->results, n)) {
    int check = !strcmp(n, "check");
    Text test = arguments(p);
    Text message = at(p, "{") && !p->newline ? fmt(p, "String((%s)())", lambda(p))
                   : check                   ? "'Check failed.'"
                                             : "'Failed requirement.'";
    return fmt(p,
               "(($ok:boolean)=>{if(!$ok)throw "
               "{$exception:'%s',message:%s};})(%s)",
               check ? "IllegalStateException" : "IllegalArgumentException", message,
               test);
  }
  if (!strcmp(n, "Regex") && at(p, "(")) {
    return fmt(p, "new RegExp(%s)", arguments(p));
  }
  if (!binding && !has(p->results, n) && !lookup(p->source_types, n) &&
      !lookup(p->type_imports, n) && !strcmp(n, "Any") && take(p, "(")) {
    need(p, ")");
    return "({})";
  }
  if (!binding && !has(p->results, n) && !strcmp(n, "buildList") &&
      (at(p, "{") || at(p, "<") || at(p, "("))) {
    if (take(p, "<")) {
      type(p);
      need(p, ">");
    }
    Text capacity = "0";
    if (take(p, "(")) {
      if (!at(p, ")")) {
        Parser arg = *p;
        if (take(&arg, "capacity") && take(&arg, "=")) {
          *p = arg;
        }
        capacity = expr(p, 0);
        take(p, ",");
      }
      need(p, ")");
    }
    Name *saved = p->locals;
    Text xs = fmt(p, "$items%u", p->serial++);
    bind_name(p, &p->locals, "add");
    p->locals->access = fmt(p, "%sAdd", xs);
    bind_name(p, &p->locals, "addAll");
    p->locals->access = fmt(p, "%sAll", xs);
    bind_name(p, &p->locals, "size");
    p->locals->access = fmt(p, "%s.length", xs);
    Text build = named_lambda(p, 0, "buildList");
    p->locals = saved;
    p->equality_used = 1;
    Text out =
        fmt(p,
            "(($capacity:number)=>{if($capacity<0)throw "
            "{$exception:'IllegalArgumentException',message:'Negative capacity'};"
            "const %s:any[]=[];const "
            "%sAdd=(...args:any[])=>{if(args.length===1){%s.push(args[0]);return true;}"
            "if(args[0]<0||args[0]>%s.length)throw "
            "{$exception:'IndexOutOfBoundsException',message:'index'};"
            "%s.splice(args[0],0,args[1]);};const %sAll=(values:any)=>{const "
            "start=%s.length;for(const item of values)%s.push(item);return "
            "start!==%s.length;};"
            "(%s)();return $kList(%s);})(%s)",
            xs, xs, xs, xs, xs, xs, xs, xs, xs, build, xs, capacity);
    return collection_result(p, &p->list_expressions, out);
  }
  if (!binding && !has(p->results, n) &&
      (!strcmp(n, "compareBy") || !strcmp(n, "compareByDescending")) &&
      (at(p, "<") || at(p, "(") || at(p, "{"))) {
    if (take(p, "<")) {
      p->selector_kind = numeric_type(p->token);
      type(p);
      need(p, ">");
    }
    Text selectors = at(p, "{") ? named_lambda(p, 0, n) : arguments(p);
    p->equality_used = 1;
    p->selector_kind = NON_NUMERIC;
    return fmt(p, "$kCompare(null,[%s],%s)", selectors,
               !strcmp(n, "compareBy") ? "1" : "-1");
  }
  /* Kotlin read-only sets share collection operations with lists. Materialize
   * the unique elements once, in first-encounter order. */
  int set = !strcmp(n, "setOf") || !strcmp(n, "emptySet") ||
            (!strcmp(n, "mutableSetOf") && !binding && !has(p->results, n));
  if (set || !strcmp(n, "sequenceOf") || !strcmp(n, "listOf") ||
      !strcmp(n, "mutableListOf") || !strcmp(n, "emptyList") ||
      !strcmp(n, "emptyArray") || !strcmp(n, "arrayListOf") || !strcmp(n, "arrayOf") ||
      !strcmp(n, "intArrayOf") || !strcmp(n, "longArrayOf") ||
      !strcmp(n, "byteArrayOf") || !strcmp(n, "doubleArrayOf") ||
      !strcmp(n, "booleanArrayOf")) {
    Text element = NULL;
    if (take(p, "<")) {
      element = type(p);
      need(p, ">");
    }
    if (!element && integer_items(*p)) {
      element = "Int";
    }
    PairKinds outer = p->pairs;
    p->pairs = (PairKinds){0};
    Text items = arguments(p);
    if (!element && p->pairs.count && !p->pairs.mixed &&
        !strncmp(items, "new $Pair(", 10)) {
      element = fmt(p, "$Pair:%d%d", p->pairs.part[0], p->pairs.part[1]);
    }
    p->pairs = outer;
    if (!strcmp(n, "sequenceOf")) {
      p->sequence_used = 1;
      return fmt(p,
                 "(($items:any[])=>new "
                 "$Sequence<any>(function*():Generator<any,any,any>{for(const $item of "
                 "$items)yield $item;}))([%s])",
                 items);
    }
    if (set) {
      return set_result(p, fmt(p, "[%s]", items));
    }
    Text result = !*items && element && !strcmp(n, "mutableListOf")
                      ? fmt(p, "([] as Array<%s>)", element)
                      : fmt(p, "[%s]", items);
    if (!strcmp(n, "listOf") || !strcmp(n, "mutableListOf") ||
        !strcmp(n, "emptyList") || !strcmp(n, "arrayListOf")) {
      p->equality_used = 1;
      result = collection_result(p, &p->list_expressions, fmt(p, "$kList(%s)", result));
      if (element) {
        associate(p, &p->element_types, result, element);
      }
    }
    return result;
  }
  if (!strcmp(n, "maxOf")) {
    return "Math.max";
  }
  if (!strcmp(n, "minOf")) {
    return "Math.min";
  }
  static Text const maths[] = {"abs",  "sqrt",  "sin",   "cos",  "tan",   "floor",
                               "ceil", "exp",   "min",   "max",  "log10", "log2",
                               "sign", "round", "asin",  "acos", "atan",  "atan2",
                               "PI",   "E",     "hypot", NULL};
  for (int i = 0; maths[i]; i++) {
    if (!binding && !has(p->results, n) && !strcmp(n, maths[i])) {
      if (!strcmp(n, "PI") || !strcmp(n, "E")) {
        *kind = FLOATING;
      }
      return fmt(p, "Math.%s", n);
    }
  }
  if (at(p, "{") && !p->newline) {
    return fmt(p, "%s(%s)", n, named_lambda(p, 0, n));
  }
  if (at(p, "(") && lookup(p->constructors, n)) {
    Parser look = *p;
    next(&look);
    if (at(&look, ")")) {
      next(p);
      next(p);
      return fmt(p, "%s.$create()", n);
    }
  }
  if (!strcmp(n, "this.copy")) {
    Text call = data_call(p, p->class_label, "this", ".");
    if (call) {
      return call;
    }
  }
  if (!binding && isupper((unsigned char)*n) && at(p, "(")) {
    Text call = data_call(p, n, NULL, NULL);
    if (call) {
      return call;
    }
    return fmt(p, "new %s(%s)", n, named_arguments(p, n));
  }
  return n;
}

/* Kotlin resolves a call separately from a property read. Keep the property
 * name for serialization and rename only a colliding callable in its scope. */
static int callable_collision(Parser *p, Text key) {
  return has(p->property_keys, key) && has(p->function_keys, key);
}

static Text member(Parser *p, Text x, Text dot, Numeric *kind) {
  Numeric receiver = *kind;
  Text n = name(p);
  *kind = NON_NUMERIC;
  p->char_items = at(p, "{") && char_items(p, x, n);
  if (!strcmp(n, "keys") && !strcmp(dot, ".") && !at(p, "(") && map_receiver(p, x)) {
    return collection_result(p, &p->set_expressions, fmt(p, "%s.keys", x));
  }
  if (!strcmp(x, "$pointerSize") && (!strcmp(n, "width") || !strcmp(n, "height"))) {
    *kind = INTEGER;
    return fmt(p, "%s.%s", x, n);
  }
  if ((!strcmp(x, "$tapPoint") || !strcmp(x, "$pointerChange.position")) &&
      (!strcmp(n, "x") || !strcmp(n, "y"))) {
    *kind = SINGLE;
    return fmt(p, "%s.%s", x, n);
  }
  if (!strcmp(dot, ".") && at(p, "(") && !has(p->extensions, n)) {
    int lifecycle = drawing_symbol(p, n, "androidx.lifecycle.compose.",
                                   "collectAsStateWithLifecycle");
    if (lifecycle || runtime_symbol(p, n, "collectAsState")) {
      size_t site = p->start;
      if (!p->rendering && !p->collecting) {
        source_error(p->src, site, "flow collection outside composition");
      }
      p->compose_used = p->flow_collect_used = 1;
      if (lifecycle) {
        p->lifecycle_used = p->state_flow_used = 1;
      }
      Text initial = NULL, minimum = NULL, owner = NULL;
      need(p, "(");
      while (!take(p, ")")) {
        Parser look = *p;
        Text key = NULL;
        if (letter(*look.token)) {
          Text name = next(&look);
          if (take(&look, "=")) {
            key = name;
            *p = look;
          }
        }
        Text *slot = NULL;
        if (!key || !strcmp(key, lifecycle ? "initialValue" : "initial")) {
          slot = &initial;
        } else if (lifecycle && !strcmp(key, "minActiveState")) {
          slot = &minimum;
        } else if (lifecycle && !strcmp(key, "lifecycleOwner")) {
          slot = &owner;
        }
        if (!slot || *slot) {
          source_error(p->src, p->start, "invalid flow collection argument");
        }
        *slot = expr(p, 0);
        if (!take(p, ",")) {
          need(p, ")");
          break;
        }
      }
      if (!initial) {
        Text declared = receiver_type(p, x);
        if (declared && (!strcmp(declared, "$KFlow") ||
                         state_flow_symbol(
                             p, declared, lookup(p->type_imports, declared), "Flow"))) {
          source_error(p->src, site, "Flow requires an initial value");
        }
      }
      Text state = fmt(p, "%s($scope,'%u:%zu',%s%s%s,%s,%s,%s)",
                       initial ? "$collectState" : "$collectCurrent", p->file_id, site,
                       x, initial ? "," : "", initial ? initial : "",
                       owner       ? owner
                       : lifecycle ? "$getLifeOwner()"
                                   : "null",
                       minimum     ? minimum
                       : lifecycle ? "$KLife.STARTED"
                                   : "null",
                       lifecycle ? "$whileActive" : "null");
      Name *property = find_name(p->properties, x);
      Text flow_type = property ? property->declared_type : receiver_type(p, x);
      if ((flow_type && !strcmp(flow_type, "$KMapFlow")) ||
          collection_expression(p->map_flows, x) ||
          (initial && map_receiver(p, initial))) {
        collection_result(p, &p->map_states, state);
      }
      if (property && property->element_type &&
          !strcmp(property->element_type, "$text")) {
        collection_result(p, &p->string_expressions, state);
      }
      return hold_number(p, state,
                         property ? property->callback_result : held_number(p, x));
    }
  }
  if (!strcmp(x, "$KMessageDigest") && !strcmp(n, "getInstance") && at(p, "(")) {
    return collection_result(p, &p->digests, fmt(p, "%s.%s(%s)", x, n, arguments(p)));
  }
  if (collection_expression(p->digests, x) && !strcmp(n, "digest") && at(p, "(")) {
    return collection_result(p, &p->byte_arrays,
                             fmt(p, "%s.%s(%s)", x, n, arguments(p)));
  }
  if (!strcmp(n, "bluetoothLeScanner") && p->gatt_used) {
    p->ble_used = 1;
    p->uuid_used |= 1;
  }
  if (!strcmp(n, "contentResolver") && p->android_context && !has(p->extensions, n)) {
    p->content_access_used = p->android_uri = p->sequence_used = 1;
  }
  if (!strcmp(n, "noBackupFilesDir") && p->android_context) {
    p->files_used = p->sequence_used = 1;
  }
  if (!strcmp(n, "toList") && !has(p->extensions, n) && at(p, "(")) {
    Parser look = *p;
    next(&look);
    Text owner = receiver_type(p, x);
    if (take(&look, ")") && !(owner && lookup(p->source_types, owner))) {
      *p = look;
      p->equality_used = 1;
      return collection_result(
          p, &p->list_expressions,
          fmt(p,
              "(($xs:any)=>%s$kList(typeof $xs==='string'?$xs.split(''):[...$xs]))(%s)",
              strcmp(dot, ".") ? "$xs===null?null:" : "", x));
    }
  }
  if (p->files_used && !has(p->extensions, n) &&
      (!strcmp(n, "listFiles") || !strcmp(n, "list")) && at(p, "(")) {
    Parser look = *p;
    next(&look);
    if (take(&look, ")")) {
      *p = look;
      return collection_result(p, &p->list_expressions, fmt(p, "%s%s%s()", x, dot, n));
    }
  }
  if (p->files_used && !strcmp(n, "useLines") && at(p, "{") && !has(p->extensions, n)) {
    Text callback = named_lambda(p, 0, n),
         result = fmt(p, "%s%s%s(%s)", x, dot, n, callback);
    return collection_expression(p->list_expressions, callback)
               ? collection_result(p, &p->list_expressions, result)
               : result;
  }
  if (!strcmp(n, "startActivity") && at(p, "(") && !has(p->extensions, n)) {
    Text owner = receiver_type(p, x);
    Text platform = owner ? android_context_type(p, owner) : NULL;
    if ((platform &&
         (!strcmp(platform, "$KContext") || !strcmp(platform, "$KApplication"))) ||
        (!owner && p->android_context)) {
      p->activity_result_used = p->intent_used = p->android_context = p->map_used = 1;
    }
  }
  if (!strcmp(n, "sendBroadcast") && at(p, "(") && !has(p->extensions, n)) {
    Text owner = receiver_type(p, x);
    Text platform = owner ? android_context_type(p, owner) : NULL;
    if ((platform &&
         (!strcmp(platform, "$KContext") || !strcmp(platform, "$KApplication"))) ||
        (!owner && p->android_context)) {
      p->broadcast_used = p->intent_used = 1;
    }
  }
  if ((!strcmp(n, "getStringExtra") || !strcmp(n, "getLongExtra") ||
       !strcmp(n, "getIntExtra") || !strcmp(n, "getIntegerArrayListExtra")) &&
      at(p, "(") && !has(p->extensions, n)) {
    Text owner = receiver_type(p, x);
    Text platform = owner ? android_context_type(p, owner) : NULL;
    if ((platform && !strcmp(platform, "$KIntent")) ||
        collection_expression(p->intent_expressions, x)) {
      Text call = fmt(p, "%s%s%s(%s)", x, dot, n, arguments(p));
      if (!strcmp(n, "getIntegerArrayListExtra")) {
        return collection_result(p, &p->list_expressions, call);
      }
      if (!strcmp(n, "getStringExtra")) {
        return collection_result(p, &p->string_expressions, call);
      }
      *kind = !strcmp(n, "getLongExtra") ? WIDE_INTEGER : INTEGER;
      return call;
    }
  }
  /* Android overloads putExtra by the declared primitive type. Preserve
   * Long even for values that also fit in a signed 32-bit integer. */
  if ((!strcmp(n, "putExtra") || !strcmp(n, "setPackage") || !strcmp(n, "setAction") ||
       !strcmp(n, "setData")) &&
      at(p, "(") && !has(p->extensions, n)) {
    Text owner = receiver_type(p, x);
    Text platform = owner ? android_context_type(p, owner) : NULL;
    if ((platform && !strcmp(platform, "$KIntent")) ||
        collection_expression(p->intent_expressions, x)) {
      if (strcmp(n, "putExtra")) {
        return collection_result(p, &p->intent_expressions,
                                 fmt(p, "%s%s%s(%s)", x, dot, n, arguments(p)));
      }
      need(p, "(");
      Text key = expr(p, 0);
      need(p, ",");
      Numeric value_kind;
      Text value = typed_expr(p, 0, &value_kind);
      take(p, ",");
      need(p, ")");
      return collection_result(p, &p->intent_expressions,
                               fmt(p, "%s%sputExtra(%s,%s,%s)", x, dot, key, value,
                                   value_kind == WIDE_INTEGER ? "true"
                                   : value_kind == INTEGER    ? "false"
                                                              : "null"));
    }
  }
  if (!strcmp(n, "inputStream") && !has(p->extensions, n) && at(p, "(") &&
      !strcmp(dot, ".")) {
    p->bytes_used = 1;
    Text args = arguments(p);
    return fmt(p, "$kInputStream(%s%s%s)", x, *args ? "," : "", args);
  }
  if (!strcmp(n, "byteInputStream") && !has(p->extensions, n) && at(p, "(")) {
    Parser look = *p;
    next(&look);
    if (take(&look, ")")) {
      *p = look;
      p->bytes_used = 1;
      return fmt(p, "new $KByteArrayInputStream($kUtf8(%s))", x);
    }
  }
  if (!strcmp(n, "lineSequence") && at(p, "(") && !has(p->extensions, n)) {
    Parser look = *p;
    next(&look);
    if (take(&look, ")")) {
      *p = look;
      p->sequence_used = 1;
      return fmt(p,
                 "(($v:any)=>{if(typeof $v!=='string')return $v.lineSequence();"
                 "return new $Sequence<string>(function*(){let start=0;for(let "
                 "i=0;i<$v.length;i++){"
                 "const c=$v.charCodeAt(i);if(c===10||c===13){yield $v.slice(start,i);"
                 "if(c===13&&$v.charCodeAt(i+1)===10)i++;start=i+1;}}yield "
                 "$v.slice(start);});})(%s)",
                 x);
    }
  }
  if (!strcmp(n, "lines") && at(p, "(") && !has(p->extensions, n)) {
    Parser look = *p;
    next(&look);
    if (take(&look, ")")) {
      *p = look;
      p->equality_used = 1;
      return collection_result(p, &p->list_expressions,
                               fmt(p,
                                   "$kList(%s.replaceAll('\\r\\n','\\n').replaceAll('"
                                   "\\r','\\n').split('\\n'))",
                                   x));
    }
  }
  if (!strcmp(n, "toByteArray") && !has(p->extensions, n) && at(p, "(")) {
    Parser look = *p;
    next(&look);
    Text receiver_name = receiver_type(p, x);
    int plain = at(&look, ")") && (!receiver_name || !strcmp(receiver_name, "String") ||
                                   !strcmp(receiver_name, "string"));
    if (take(&look, "charset") && !take(&look, "=")) {
      look = *p;
    }
    int utf8 = take(&look, "Charsets") && !has(p->locals, "Charsets") &&
               !lookup(p->source_types, "Charsets") &&
               (!lookup(p->type_imports, "Charsets") ||
                !strcmp(lookup(p->type_imports, "Charsets"), "kotlin.text.Charsets")) &&
               take(&look, ".") && take(&look, "UTF_8");
    if ((plain || utf8) && take(&look, ")")) {
      *p = look;
      p->utf8_used = 1;
      return fmt(p, "$kUtf8(%s)", x);
    }
  }
  if (!strcmp(n, "openConnection") && !has(p->extensions, n) && at(p, "(") && p->uri) {
    Parser look = *p;
    next(&look);
    Text proxy = lookup(p->type_imports, "Proxy");
    int direct =
        take(&look, "Proxy") && take(&look, ".") && take(&look, "NO_PROXY") &&
        (proxy ? !strcmp(proxy, "java.net.Proxy") : has(p->wildcards, "java.net."));
    if (take(&look, ")") && take(&look, "as")) {
      Text path = lookup(p->type_imports, look.token);
      if ((path && !strcmp(path, "javax.net.ssl.HttpsURLConnection")) ||
          (!path && at(&look, "HttpsURLConnection") &&
           has(p->wildcards, "javax.net.ssl."))) {
        next(&look);
        *p = look;
        p->https_used |= 1;
        return fmt(p, "new $KHttpsConnection(%s%s)", x, direct ? ",true" : "");
      }
    }
  }
  Text flow = state_flow_member(p, x, dot, n);
  if (flow) {
    return flow;
  }
  if (has(p->locals, "$drawScope")) {
    if (!strcmp(n, "toPx") && receiver == SINGLE && take(p, "(")) {
      need(p, ")");
      *kind = SINGLE;
      return x;
    }
    if (!strcmp(x, "$draw.size") || !strcmp(x, "$draw.center")) {
      *kind = SINGLE;
      return fmt(p, "%s.%s", x, n);
    }
  }
  if (!strcmp(n, "copy") && !strcmp(dot, ".")) {
    Text type = receiver_type(p, x);
    int color = collection_expression(p->color_expressions, x) ||
                (type && !strcmp(type, "$KColor"));
    if (color || has(p->locals, "$drawScope") || has(p->locals, "$colorArgument")) {
      Parser q = *p;
      if (take(&q, "(") && take(&q, "alpha") && take(&q, "=")) {
        Text alpha = expr(&q, 0);
        take(&q, ",");
        if (take(&q, ")")) {
          *p = q;
          Text packed =
              "($c&16777215)+Math.round(Math.min(1,Math.max(0,$a))*255)*16777216";
          if (color) {
            Text result =
                fmt(p, "(($c:number,$a:number)=>%s)(%s,%s)", packed, x, alpha);
            return collection_result(p, &p->color_expressions, result);
          }
          return fmt(p,
                     "(($c:any,$a:any)=>typeof $c==='number'?%s:"
                     "$c.$copyNamed({alpha:$a}))(%s,%s)",
                     packed, x, alpha);
        }
      }
    }
    Name *target = find_name(p->locals, x);
    Text owner = !strcmp(x, "this") ? p->class_label
                 : target           ? target->declared_type
                                    : NULL;
    /* The receiver of a lambda or an inferred DAO result may only be
     * known at runtime. Let its data class supply the constructor order. */
    if (!owner && p->data_fields && at(p, "(")) {
      Parser preview = *p;
      next(&preview);
      if (letter(*preview.token)) {
        next(&preview);
        if (at(&preview, "=")) {
          next(p);
          Text values = "";
          Name *keys = NULL;
          while (!take(p, ")")) {
            Text key = name(p);
            need(p, "=");
            if (has(keys, key)) {
              source_error(p->src, p->start, "duplicate copy parameter %s", key);
            }
            bind_name(p, &keys, key);
            Text value = expr(p, 0);
            values = fmt(p, "%s%s%s:%s", values, *values ? "," : "", key, value);
            if (!take(p, ",")) {
              need(p, ")");
              break;
            }
          }
          return fmt(p, "%s.$copyNamed({%s})", x, values);
        }
      }
    }
    Text call = data_call(p, owner, x, dot);
    if (call) {
      return call;
    }
  }
  Text time_member = kotlin_time_member(p, x, dot, n, kind);
  if (time_member) {
    return time_member;
  }
  Text style = material_style_copy(p, x, dot, n);
  if (style) {
    return style;
  }
  /* Compose Dp and Sp store a Float in logical units. Conversion to device
   * pixels is a Density operation at the point of measurement or drawing. */
  Text unit = lookup(p->type_imports, n);
  if (receiver != NON_NUMERIC && !has(p->extensions, n) &&
      (unit ? (!strcmp(unit, "androidx.compose.ui.unit.dp") ||
               !strcmp(unit, "androidx.compose.ui.unit.sp"))
            : ((!strcmp(n, "dp") || !strcmp(n, "sp")) &&
               has(p->wildcards, "androidx.compose.ui.unit.")))) {
    *kind = SINGLE;
    return fmt(p, "Math.fround(%s)", x);
  }
  /* A coroutine launch takes a suspending block. Preserve calls such as
   * ActivityResultLauncher.launch(value) that have no trailing block. */
  if (!strcmp(n, "chunked") && at(p, "(") && !has(p->extensions, n) &&
      !strcmp(dot, ".")) {
    p->list_init = 1;
    return fmt(p,
               "(($xs:any[],$n:number)=>{if($n<=0)throw "
               "{$exception:'IllegalArgumentException'};const $out:any[]=[];for(let "
               "$i=0;$i<$xs.length;$i+=$n)$out.push($kList($xs.slice($i,$i+$n)));"
               "return $kList($out);})(%s,%s)",
               x, arguments(p));
  }
  Text health = health_member(p, x, n);
  if (health) {
    return health;
  }
  Text imported = lookup(p->type_imports, n);
  if (p->in_suspend && coroutine_symbol(p, n, imported, "awaitAll") &&
      !has(p->extensions, n) && at(p, "(")) {
    need(p, "(");
    need(p, ")");
    p->jobs_used = 1;
    return fmt(p, "(yield* $kAwaitAll(%s))", x);
  }
  if (!strcmp(x, "$KTasks") && !strcmp(n, "await") && at(p, "(")) {
    p->jobs_used = 1;
    return fmt(p, "(yield* $kTaskAwait(%s))", arguments(p));
  }
  if (!strcmp(n, "await") && p->in_suspend && at(p, "(") && !has(p->extensions, n)) {
    Text owner = receiver_type(p, x);
    Text path = owner ? lookup(p->type_imports, owner) : NULL;
    if (collection_expression(p->async_expressions, x) ||
        (owner && (!strcmp(owner, "$KDeferred") ||
                   coroutine_symbol(p, owner, path, "Deferred") ||
                   coroutine_symbol(p, owner, path, "CompletableDeferred")))) {
      need(p, "(");
      need(p, ")");
      return fmt(p, "(yield* %s%sawait())", x, dot);
    }
  }
  if ((!strcmp(n, "join") ||
       coroutine_symbol(p, n, lookup(p->type_imports, n), "cancelAndJoin")) &&
      p->in_suspend && at(p, "(") && !has(p->extensions, n)) {
    Text owner = receiver_type(p, x);
    if ((owner &&
         (!strcmp(owner, "$KJob") ||
          coroutine_symbol(p, owner, lookup(p->type_imports, owner), "Job"))) ||
        (p->jobs_used && (!owner || !strcmp(x, "$receiver")))) {
      Parser look = *p;
      next(&look);
      if (take(&look, ")")) {
        *p = look;
        return fmt(p, "(yield* %s.%s())", x,
                   !strcmp(n, "join") ? "join" : "cancelAndJoin");
      }
    }
  }
  if (p->in_suspend && p->snackbar_used && !strcmp(n, "showSnackbar") && at(p, "(")) {
    const char *names[] = {"message", "actionLabel", "withDismissAction", "duration"};
    Text args = slot_args(p, names, 4, 0, 0, 0, 1);
    return fmt(p, "(yield* %s.showSnackbar({%s}))", x, args);
  }
  if (!strcmp(n, "lock") && at(p, "(")) {
    Text owner = receiver_type(p, x);
    Text path = owner ? lookup(p->type_imports, owner) : NULL;
    if (owner && (path ? !strcmp(path, "kotlinx.coroutines.sync.Mutex")
                       : !strcmp(owner, "$KMutex") ||
                             (!strcmp(owner, "Mutex") &&
                              has(p->wildcards, "kotlinx.coroutines.sync.")))) {
      return fmt(p, "(yield* %s.lock(%s))", x, arguments(p));
    }
  }
  if ((imported
           ? !strcmp(imported, "kotlinx.coroutines.sync.withLock")
           : has(p->wildcards, "kotlinx.coroutines.sync.") && !strcmp(n, "withLock")) &&
      at(p, "{")) {
    return fmt(p, "(yield* %s%swithLock(%s))", x, dot,
               named_lambda(p, SUSPEND_LAMBDA, n));
  }
  if ((imported ? !strcmp(imported, "kotlinx.coroutines.launch")
                : p->coroutine_star && !strcmp(n, "launch")) &&
      !has(p->extensions, n) && (at(p, "{") || at(p, "("))) {
    Text args = at(p, "(") ? arguments(p) : "";
    if (!p->newline && at(p, "{")) {
      Text work = named_lambda(p, SUSPEND_LAMBDA, n);
      return fmt(p, "%s%slaunch(%s%s%s)", x, dot, args, *args ? "," : "", work);
    }
    return fmt(p, "%s%s%s(%s)", x, dot, n, args);
  }
  if (!strcmp(n, "associateWith") && !has(p->extensions, n) &&
      (at(p, "{") || at(p, "("))) {
    Text build = at(p, "{") ? named_lambda(p, 0, n) : named_arguments(p, n);
    p->map_used = 1;
    return collection_result(
        p, &p->map_expressions,
        fmt(p,
            "(($xs:any,$build:any)=>{const $map=new $KMap<any,any>([],false);"
            "for(const $key of $xs)$map.put($key,$build($key));return $map;})(%s,%s)",
            x, build));
  }
  if ((!strcmp(n, "matchEntire") || !strcmp(n, "findAll")) && at(p, "(") &&
      !has(p->extensions, n) && !lookup(p->source_types, "Regex")) {
    Text type = receiver_type(p, x);
    if (!type || (type && !strcmp(type, "Regex")) || !strncmp(x, "new RegExp(", 11)) {
      Text args = arguments(p);
      if (!strcmp(n, "matchEntire")) {
        return fmt(p,
                   "(($re:RegExp,$text:string)=>{const $m=new "
                   "RegExp('^(?:'+$re.source+')$(?![\\\\s\\\\S])').exec($text);"
                   "return "
                   "$m===null?null:{value:$m[0],groupValues:$m.map(($s:any)=>$s==="
                   "undefined?'':$s)};})(%s,%s)",
                   x, args);
      }
      p->sequence_used = 1;
      return fmt(p,
                 "(($re:RegExp,$text:string,$start:number=0)=>{if($start<0||$start>$"
                 "text.length)throw {$exception:'IndexOutOfBoundsException'};"
                 "function* $matches():Generator<any,any,any>{const $rx=new "
                 "RegExp($re.source,'gu');$rx.lastIndex=$start;"
                 "for(const $m of $text.matchAll($rx))yield "
                 "{value:$m[0],groupValues:$m.map(($s:any)=>$s===undefined?'':$s)};}"
                 "return new $Sequence<any>($matches);})(%s,%s)",
                 x, args);
    }
  }
  if (!strcmp(n, "matches") && at(p, "(")) {
    Text receiver_type_name = receiver_type(p, x);
    Parser look = *p;
    next(&look);
    int regex_first = (receiver_type_name && !strcmp(receiver_type_name, "Regex")) ||
                      !strncmp(x, "new RegExp(", 11);
    if (regex_first || (at(&look, "Regex") && !lookup(p->source_types, "Regex"))) {
      return fmt(p,
                 "((%s)=>new "
                 "RegExp('^(?:'+$re.source+')$(?![\\\\s\\\\S])').test($text))(%s,%s)",
                 regex_first ? "$re:any,$text:string" : "$text:string,$re:any", x,
                 arguments(p));
    }
  }
  if (!strcmp(n, "getOrPut") && at(p, "(") && !has(p->extensions, n)) {
    Text args = arguments(p);
    if (!p->newline && at(p, "{")) {
      args = fmt(p, "%s,%s", args, named_lambda(p, 0, n));
    }
    Text call = fmt(p, "%s%sgetOrPut(%s)", x, dot, args);
    if (strstr(args, "return new $KMap<")) {
      collection_result(p, &p->map_expressions, call);
    }
    return call;
  }
  if (!strcmp(n, "use") && at(p, "{") && !has(p->extensions, n)) {
    p->use_used = 1;
    p->in_use++;
    Text fn = named_lambda(p, 0, n);
    p->in_use--;
    return fmt(p, "$use(%s,%s)", x, fn);
  }
  if (!strcmp(n, "equals") && at(p, "(")) {
    return string_equals(p, x);
  }
  if ((!strcmp(n, "ifBlank") || !strcmp(n, "isBlank") || !strcmp(n, "isNotBlank") ||
       !strcmp(n, "isNullOrBlank") || !strcmp(n, "isWhitespace")) &&
      !has(p->extensions, n) && (!strcmp(n, "ifBlank") ? at(p, "{") : take(p, "("))) {
    int supply = !strcmp(n, "ifBlank");
    if (!supply) {
      need(p, ")");
    }
    /* Kotlin combines Java whitespace and space characters. In particular,
     * U+001C..U+001F count, and the BOM does not. */
    Text blank =
        fmt(p,
            "%s(($s:any)=>{%sfor(let i=0;i<$s.length;i++){const c=$s.charCodeAt(i);"
            "if(!((c>=9&&c<=13)||(c>=28&&c<=32)||c===160||c===5760||(c>=8192&&c<="
            "8202)||c===8232||c===8233||c===8239||c===8287||c===12288))return "
            "false;}return true;})(%s)",
            !strcmp(n, "isNotBlank") ? "!" : "",
            !strcmp(n, "isNullOrBlank") ? "if($s===null)return true;" : "",
            supply ? "$text" : x);
    if (supply) {
      return fmt(p, "(($text:string,$default:any)=>%s?$default():$text)(%s,%s)", blank,
                 x, named_lambda(p, 0, n));
    }
    return blank;
  }
  if (!strcmp(n, "isISOControl") && !has(p->extensions, n) && take(p, "(")) {
    need(p, ")");
    return fmt(p, "(($c:number)=>$c<=31||($c>=127&&$c<=159))(%s.charCodeAt(0))", x);
  }
  Name *local = find_name(p->locals, x);
  if (!strcmp(n, "code") && (*x == '\'' || (local && local->declared_type &&
                                            !strcmp(local->declared_type, "Char")))) {
    *kind = INTEGER;
    return fmt(p, "%s%scharCodeAt(0)", x, dot);
  }
  if (receiver == INTEGER && !strcmp(n, "toChar") && take(p, "(")) {
    need(p, ")");
    return fmt(p, "String.fromCharCode(%s&65535)", x);
  }
  if (local && local->declared_type && !strcmp(local->declared_type, "Any") &&
      !has(p->extensions, n) && !has(p->extension_getters, n) &&
      strcmp(n, "toString") && strcmp(n, "hashCode") && strcmp(n, "equals") &&
      strcmp(n, "let") && strcmp(n, "run") && strcmp(n, "apply") && strcmp(n, "also") &&
      strcmp(n, "takeIf") && strcmp(n, "takeUnless") && strcmp(n, "javaClass")) {
    if (!p->collecting) {
      source_error(p->src, p->start, "unknown member of Any: %s", n);
    }
    p->check_any_members = 1;
  }
  if (!local && at(p, "(") && !strcmp(dot, ".")) {
    Text owner = suspend_property_owner(p, x);
    Name *method = owner ? find_name(p->properties, fmt(p, "%s.%s", owner, n)) : NULL;
    if (method && method->suspends) {
      if (!p->in_suspend && !p->collecting) {
        source_error(p->src, p->start, "suspend call outside suspend function: %s", n);
      }
      return fmt(p, "(yield* %s.%s(%s))", x, n, named_arguments(p, n));
    }
  }
  if (local && local->declared_type) {
    Name *field = find_name(p->properties, fmt(p, "%s.%s", local->declared_type, n));
    if (field) {
      if (field->suspends && at(p, "(")) {
        if (!p->in_suspend && !p->collecting) {
          source_error(p->src, p->start, "suspend call outside suspend function: %s",
                       n);
        }
        return fmt(p, "(yield* %s.%s(%s))", x, n, named_arguments(p, n));
      }
      if (field->declared_type && !strncmp(field->declared_type, "$KMap<", 6) &&
          at(p, "(")) {
        Text call = fmt(p, "%s%s%s(%s)", x, dot, n,
                        named_arguments(p, fmt(p, "%s.%s", local->declared_type, n)));
        if (!strcmp(field->declared_type, "$KMap<any,any[]>")) {
          collection_result(p, &p->maps_of_lists, call);
        }
        return collection_result(p, &p->map_expressions, call);
      }
      *kind = field->numeric;
    }
  }
  if (!strcmp(x, "$KRandom") && (!strcmp(n, "nextInt") || !strcmp(n, "nextFloat")) &&
      at(p, "(")) {
    *kind = !strcmp(n, "nextInt") ? INTEGER : SINGLE;
    return fmt(p, "$KRandom.Default.%s(%s)", n, arguments(p));
  }
  if ((!strcmp(n, "random") || !strcmp(n, "shuffled")) && at(p, "(") &&
      !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    p->random_used = 1;
    Text args = arguments(p);
    int shuffled = !strcmp(n, "shuffled");
    Text result = fmt(p, "%s(%s%s%s)", shuffled ? "$kShuffled" : "$kRandomElement", x,
                      *args ? "," : "", args);
    if (!shuffled) {
      return result;
    }
    p->equality_used = 1;
    return collection_result(p, &p->list_expressions, fmt(p, "$kList(%s)", result));
  }
  if (!strcmp(n, "forEachLine") && !has(p->extensions, n) && at(p, "{")) {
    Text fn = named_lambda(p, 0, n);
    return fmt(p,
               "(($reader:any,$fn:any)=>{try{while(true){const "
               "line=$reader.readLine();if(line===null)break;$fn(line);}}finally{$"
               "reader.close();}})(%s,%s)",
               x, fn);
  }
  if (!strcmp(n, "isNullOrEmpty") && !has(p->extensions, n) && take(p, "(")) {
    need(p, ")");
    return fmt(p, "(($xs:any)=>$xs==null||($xs.length??$xs.size)===0)(%s)", x);
  }
  if (!strcmp(n, "countOneBits") && !has(p->extensions, n) && take(p, "(")) {
    need(p, ")");
    *kind = INTEGER;
    return fmt(p,
               "(($n:number)=>{let $c=0;for(let $v=$n|0;$v!==0;$v=$v&($v-1))$c++;"
               "return $c;})(%s)",
               x);
  }
  if (!strcmp(n, "asSequence") && !strcmp(dot, ".") && !has(p->extensions, n) &&
      take(p, "(")) {
    need(p, ")");
    p->sequence_used = 1;
    return fmt(p, "$asSequence(%s)", x);
  }
  if (!strcmp(n, "orEmpty") && !has(p->extensions, n) && at(p, "(")) {
    if (set_receiver(p, x)) {
      need(p, "(");
      need(p, ")");
      return collection_result(p, &p->set_expressions,
                               fmt(p, "(%s ?? %s)", x, set_result(p, "[]")));
    }
    if (collection_expression(p->list_expressions, x) || list_map_item(p, x)) {
      need(p, "(");
      need(p, ")");
      return collection_result(p, &p->list_expressions, fmt(p, "(%s ?? [])", x));
    }
    Text open = strchr(x, '(');
    Name *function =
        open ? find_name(p->results, source_text(p->src->arena, x, open - x)) : NULL;
    Text declared = local      ? local->declared_type
                    : function ? function->declared_type
                               : NULL;
    if (collection_expression(p->string_expressions, x) || string_getter(x) ||
        (declared && (!strcmp(declared, "String") || !strcmp(declared, "string|null") ||
                      !strcmp(declared, "string")))) {
      need(p, "(");
      need(p, ")");
      return fmt(p, "(%s ?? '')", x);
    }
    if (!p->collecting) {
      source_error(p->src, p->start,
                   "orEmpty requires a known String or collection type");
    }
  }
  Text private_getter = lookup(p->private_names, n);
  Name *extension =
      find_name(p->extension_getters, private_getter ? private_getter : n);
  Text platform = extension && local && local->declared_type
                      ? android_context_type(p, local->declared_type)
                      : NULL;
  if (extension && !at(p, "(") &&
      (!local || !local->declared_type ||
       !strcmp(platform ? platform : local->declared_type, extension->declared_type)) &&
      !has(p->properties, fmt(p, "%s.%s", extension->declared_type, n))) {
    *kind = extension->numeric;
    return fmt(p, "$get_%s(%s)", extension->name, x);
  }
  if (!strcmp(n, "indices")) {
    p->ranges = 1;
    Text indices = fmt(p, "$kotlinRange(0,%s.length,2)", x);
    associate(p, &p->element_types, indices, "Int");
    return indices;
  }
  if (!strcmp(n, "lastIndex") && !at(p, "(") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    *kind = INTEGER;
    return fmt(p, "(%s.length-1)", x);
  }
  if (!strcmp(n, "size") && !at(p, "(")) {
    n = "length";
  }
  if ((!strcmp(n, "indexOf") || !strcmp(n, "lastIndexOf")) && at(p, "(") &&
      !has(p->extensions, n)) {
    Text owner = receiver_type(p, x);
    if (!owner || !lookup(p->source_types, owner)) {
      *kind = INTEGER;
    }
  }
  if (!strcmp(n, "length")) {
    *kind = INTEGER;
  }
  if (!strcmp(n, "uppercase")) {
    n = "toUpperCase";
  }
  if (!strcmp(n, "lowercase")) {
    n = "toLowerCase";
  }
  if (!strcmp(n, "contains") && take(p, "(")) {
    Text needle = expr(p, 0);
    if (!take(p, ",") || at(p, ")")) {
      need(p, ")");
      return fmt(p, "%s.includes(%s)", x, needle);
    }
    Parser look = *p;
    if (take(&look, "ignoreCase") && take(&look, "=")) {
      *p = look;
    }
    Text ignore = expr(p, 0);
    take(p, ",");
    need(p, ")");
    return fmt(p,
               "(($s:string,$q:string,$ignore:boolean)=>$ignore?"
               "$s.toLowerCase().includes($q.toLowerCase()):$s.includes($q))(%s,%s,%s)",
               x, needle, ignore);
  }
  if (!strcmp(n, "add") && !(local && local->declared_type &&
                             lookup(p->source_types, local->declared_type))) {
    if (at(p, "(") && !has(p->extensions, n)) {
      Parser call = *p;
      need(&call, "(");
      Text item = expr(&call, 0);
      take(&call, ",");
      if (take(&call, ")")) {
        *p = call;
        p->equality_used = 1;
        return fmt(p,
                   "(($out:any,$item:any)=>{if($out.$kotlinSet===true&&"
                   "$kContains($out,$item))return false;$out.push($item);return "
                   "true;})(%s,%s)",
                   x, item);
      }
    }
    /* Multi-argument calls can target an application-defined add method. */
    if (collection_expression(p->list_expressions, x)) {
      n = "push";
    }
  }
  if (!strcmp(n, "sumOf") && (at(p, "{") || at(p, "(")) && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text selector = at(p, "{") ? named_lambda(p, 0, n) : named_arguments(p, n);
    *kind = p->lambda_kind;
    return fmt(p,
               "(($xs:any,$fn:any)=>{let $total=0;for(const $item of "
               "$xs)$total+=$fn($item);return $total;})(%s,%s)",
               x, selector);
  }
  if (!strcmp(n, "any") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    if (at(p, "{") || at(p, "(")) {
      Text predicate = at(p, "{") ? named_lambda(p, 0, n) : named_arguments(p, n);
      if (!*predicate) {
        return fmt(p, "(%s.length!==0)", x);
      }
      return fmt(p,
                 "(($xs:any,$f:any)=>{for(let i=0;i<$xs.length;i++)if($f($xs[i]))"
                 "return true;return false;})(%s,%s)",
                 x, predicate);
    }
  }
  if (!strcmp(n, "all") && !at(p, "(") && !at(p, "{") && p->android_context) {
    return collection_result(p, &p->map_expressions, fmt(p, "%s%sall", x, dot));
  }
  if (!strcmp(n, "all") && (at(p, "(") || at(p, "{")) && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    if (at(p, "{")) {
      Text predicate = named_lambda(p, 0, n);
      return fmt(
          p,
          "(($xs:any,$f:any)=>{for(let i=0;i<$xs.length;i++)if(!$f($xs[i]))return "
          "false;return true;})(%s,%s)",
          x, predicate);
    }
    n = "every";
  }
  if ((!strcmp(n, "firstOrNull") || !strcmp(n, "first") || !strcmp(n, "minBy") ||
       !strcmp(n, "minByOrNull") || !strcmp(n, "maxBy") || !strcmp(n, "maxByOrNull")) &&
      !has(p->extensions, n) && (at(p, "{") || at(p, "(")) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text predicate = at(p, "{") ? named_lambda(p, 0, n) : arguments(p);
    Text missing = strstr(n, "OrNull") ? "return null;"
                                       : "throw {$exception:'NoSuchElementException'};";
    if ((!strncmp(n, "minBy", 5) || !strncmp(n, "maxBy", 5)) && *predicate) {
      return fmt(p,
                 "(($xs:any,$test:any)=>{let $best:any=null,$key:any=null,$count=0;"
                 "for(const $item of $xs){if($count===0)$best=$item;else{"
                 "if($count===1)$key=$test($best);const $next=$test($item);"
                 "if($next%s$key){$key=$next;$best=$item;}}$count++;}"
                 "if($count)return $best;%s})(%s,%s)",
                 n[1] == 'a' ? ">" : "<", missing, x, predicate);
    }
    if (!*predicate) {
      return fmt(p, "(($xs:any)=>{for(const $item of $xs)return $item;%s})(%s)",
                 missing, x);
    }
    return fmt(p,
               "(($xs:any,$test:any)=>{for(const $item of $xs)if($test($item))return "
               "$item;%s})(%s,%s)",
               missing, x, predicate);
  }
  if (!strcmp(n, "joinToString") && !has(p->extensions, n) &&
      (at(p, "(") || at(p, "{"))) {
    Text args = at(p, "(") ? arguments(p) : "";
    Text separator = *args ? args : "\", \"";
    if (!p->newline && at(p, "{")) {
      int previous = p->byte_transform;
      p->byte_transform = collection_expression(p->byte_arrays, x);
      Text fn = named_lambda(p, 0, n);
      p->byte_transform = previous;
      return fmt(p,
                 "(($xs:any,$sep:string,$f:any)=>{const $out:string[]=[];"
                 "for(const $v of $xs)$out.push(String($f($v)));"
                 "return $out.join($sep);})(%s,%s,%s)",
                 x, separator, fn);
    }
    return fmt(p, "%s%sjoin(%s)", x, dot, separator);
  }
  if (!strcmp(n, "count") && !has(p->extensions, n) && (at(p, "{") || at(p, "("))) {
    Text predicate = at(p, "{") ? lambda(p) : arguments(p);
    *kind = INTEGER;
    if (!*predicate) {
      return fmt(p, "%s.length", x);
    }
    p->count_matching = 1;
    return fmt(p, "$countMatching(%s,%s)", x, predicate);
  }
  if (!strcmp(n, "groupingBy") && at(p, "{") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text key = named_lambda(p, 0, n);
    p->map_used = 1;
    return fmt(p, "new $KGrouping(%s,%s)", x, key);
  }
  if (!strncmp(x, "new $KGrouping(", 15) && !strcmp(n, "eachCount") && at(p, "(")) {
    need(p, "(");
    need(p, ")");
    return collection_result(p, &p->map_expressions,
                             fmt(p, "(%s).fold(0,($count:number)=>$count+1)", x));
  }
  if (!strncmp(x, "new $KGrouping(", 15) && !strcmp(n, "fold") && at(p, "(")) {
    Text initial = arguments(p);
    Text operation = named_lambda(p, 0, n);
    return collection_result(p, &p->map_expressions,
                             fmt(p, "(%s).fold(%s,%s)", x, initial, operation));
  }
  if ((!strcmp(n, "runningFold") || !strcmp(n, "fold")) && at(p, "(") &&
      !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text seed = arguments(p);
    Text operation = named_lambda(p, 0, n);
    if (!strcmp(n, "fold")) {
      return fmt(p,
                 "(($xs:any,$acc:any,$op:any)=>{for(const $item of $xs){"
                 "$acc=$op($acc,$item);}return $acc;})(%s,%s,%s)",
                 x, seed, operation);
    }
    p->equality_used = 1;
    return collection_result(
        p, &p->list_expressions,
        fmt(p,
            "(($xs:any,$acc:any,$op:any)=>{const $out:any[]=[$acc];"
            "for(const $item of $xs){$acc=$op($acc,$item);$out.push($acc);}return "
            "$kList($out);})(%s,%s,%s)",
            x, seed, operation));
  }
  if ((!strcmp(n, "max") || !strcmp(n, "min") || !strcmp(n, "minOrNull") ||
       !strcmp(n, "maxOrNull")) &&
      at(p, "(") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Parser look = *p;
    next(&look);
    if (take(&look, ")")) {
      *p = look;
      Text missing = strstr(n, "OrNull")
                         ? "return null;"
                         : "throw {$exception:'NoSuchElementException'};";
      return fmt(p,
                 "(($xs:any)=>{let $found=false,$best:any=null;for(const $item of $xs){"
                 "if(!$found||$item%s$best||$item!==$item)$best=$item;$found=true;}"
                 "if($found)return $best;%s})(%s)",
                 n[1] == 'a' ? ">" : "<", missing, x);
    }
  }
  if (!strcmp(n, "indexOfFirst") && (at(p, "{") || at(p, "(")) &&
      !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text predicate = at(p, "{") ? named_lambda(p, 0, n) : named_arguments(p, n);
    *kind = INTEGER;
    return fmt(p,
               "(($xs:any,$test:any)=>{let $i=0;for(const $item of "
               "$xs){if($test($item))return $i;$i++;}return -1;})(%s,%s)",
               x, predicate);
  }
  if ((!strcmp(n, "minOf") || !strcmp(n, "maxOf") || !strcmp(n, "minOfOrNull") ||
       !strcmp(n, "maxOfOrNull")) &&
      (at(p, "{") || at(p, "(")) && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text key = at(p, "{") ? named_lambda(p, 0, n) : named_arguments(p, n);
    Text missing = strstr(n, "OrNull") ? "return null;"
                                       : "throw {$exception:'NoSuchElementException'};";
    return fmt(p,
               "(($xs:any,$fn:any)=>{let $have=false,$best:any=null;for(const $x of "
               "$xs){const $v=$fn($x);"
               "if(!$have||$v%s$best||$v!==$v)$best=$v;$have=true;}if($have)return "
               "$best;%s})(%s,%s)",
               n[1] == 'a' ? ">" : "<", missing, x, key);
  }
  if (!strcmp(n, "binarySearchBy") && at(p, "(") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text args = arguments(p);
    Text key = named_lambda(p, 0, n);
    *kind = INTEGER;
    return fmt(
        p,
        "(($xs:any,$args:any[],$key:any)=>{const $target=$args[0];"
        "let $lo=$args.length>1?$args[1]:0,$end=$args.length>2?$args[2]:$xs.length;"
        "if($lo>$end)throw {$exception:'IllegalArgumentException'};"
        "if($lo<0||$end>$xs.length)throw {$exception:'IndexOutOfBoundsException'};"
        "let $hi=$end-1;while($lo<=$hi){const $mid=($lo+$hi)>>>1,$v=$key($xs[$mid]);"
        "if($v===$target)return "
        "$mid;if($v===null||($target!==null&&$v<$target))$lo=$mid+1;else $hi=$mid-1;}"
        "return -1-$lo;})(%s,[%s],%s)",
        x, args, key);
  }
  if ((!strcmp(n, "thenBy") || !strcmp(n, "thenByDescending")) && at(p, "{") &&
      !has(p->extensions, n)) {
    p->equality_used = 1;
    return fmt(p, "$kCompare(%s,[%s],%s)", x, named_lambda(p, 0, n),
               !strcmp(n, "thenBy") ? "1" : "-1");
  }
  if (!strcmp(n, "sortedWith") && at(p, "(") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text comparator = arguments(p);
    p->equality_used = 1;
    return collection_result(
        p, &p->list_expressions,
        fmt(p,
            "(($values:any,$compare:any)=>$kList([...$values].sort($compare)))(%s,%s)",
            x, comparator));
  }
  if (!strcmp(n, "partition") && (at(p, "{") || at(p, "(")) && !has(p->extensions, n) &&
      !strcmp(dot, ".") &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text op = at(p, "{") ? named_lambda(p, 0, n) : named_arguments(p, n);
    p->pair = p->equality_used = 1;
    return fmt(p,
               "(($xs:any,$op:any)=>{const $yes:any[]=[], $no:any[]=[];"
               "const $text=typeof $xs==='string';"
               "for(const $v of ($text?$xs.split(''):$xs))($op($v)?$yes:$no).push($v);"
               "if($text)return new $Pair($yes.join(''),$no.join(''));"
               "return new $Pair($kList($yes),$kList($no));})(%s,%s)",
               x, op);
  }
  if ((!strcmp(n, "mapValues") || !strcmp(n, "filterValues")) && at(p, "{") &&
      !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    p->map_used = 1;
    return collection_result(p, &p->map_expressions,
                             fmt(p, "%s%s%s(%s)", x, dot, n, lambda(p)));
  }
  if (!strcmp(n, "associate") && at(p, "{") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    p->map_used = 1;
    return collection_result(
        p, &p->map_expressions,
        fmt(p,
            "(($xs:any,$op:any)=>{const result=new $KMap<any,any>([],false);for(const "
            "item of $xs){const "
            "pair=$op(item);result.put(pair.first,pair.second);}return "
            "result;})(%s,%s)",
            x, lambda(p)));
  }
  if (!strcmp(n, "groupBy") && at(p, "{") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    p->map_used = p->group_by = 1;
    return collection_result(p, &p->map_expressions,
                             fmt(p, "$groupBy(%s,%s)", x, lambda(p)));
  }
  if (!strcmp(n, "none") && !has(p->extensions, n) && (at(p, "(") || at(p, "{")) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text predicate = at(p, "{") ? named_lambda(p, 0, n) : named_arguments(p, n);
    if (!*predicate) {
      return fmt(p, "(%s.length===0)", x);
    }
    return fmt(p,
               "(($xs:any,$f:any)=>{for(const $x of $xs)if($f($x))return false;return "
               "true;})(%s,%s)",
               x, predicate);
  }
  if (at(p, "(") && !strcmp(n, "zipWithNext") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    Text fn = named_arguments(p, n);
    if (!*fn) {
      p->pair = 1;
      fn = "(($a:any,$b:any)=>new $Pair($a,$b))";
    }
    return fmt(p,
               "(($xs:any,$f:any)=>{const $out:any[]=[];for(let "
               "$i=1;$i<$xs.length;++$i)$out.push($f($xs[$i-1],$xs[$i]));return "
               "$out;})(%s,%s)",
               x, fn);
  }
  if (at(p, "{") && !strcmp(n, "zipWithNext") && !has(p->extensions, n)) {
    return fmt(p,
               "(($xs:any,$f:any)=>{const $out:any[]=[];for(let "
               "$i=1;$i<$xs.length;++$i)$out.push($f($xs[$i-1],$xs[$i]));return "
               "$out;})(%s,%s)",
               x, lambda(p));
  }
  if ((p->rendering || p->in_suspend || !strcmp(n, "forEachIndexed")) &&
      !strcmp(dot, ".") && at(p, "{") &&
      (!strcmp(n, "forEachIndexed") || !strcmp(n, "forEach")) &&
      !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    int indexed = !strcmp(n, "forEachIndexed");
    Text item_type = element_type(p, x);
    if (item_type) {
      p->selector_kind = numeric_type(item_type);
    }
    if (p->in_suspend) {
      Text callback = named_lambda(p, SUSPEND_LAMBDA, n);
      return fmt(p,
                 "(yield* (function*($xs:any,$f:any):Generator<any,any,any>{let "
                 "$i=0;for(const $item of $xs)yield* $f(%s$item);})(%s,%s))",
                 indexed ? "$i++," : "", x, callback);
    }
    Text callback = named_lambda(p, INLINE_ITERATION, n);
    return fmt(
        p, "(($xs:any,$f:any)=>{let $i=0;for(const $item of $xs)$f(%s$item);})(%s,%s)",
        indexed ? "$i++," : "", x, callback);
  }
  if (at(p, "{") && (!strcmp(n, "mapIndexed") || !strcmp(n, "sortedBy"))) {
    p->equality_used = 1;
    return fmt(p, "$mappedList(%s)", collection_lambda(p, x, n));
  }
  if (p->filter_input && !strcmp(x, "super") && !strcmp(n, "read") && at(p, "(")) {
    Text a = arguments(p);
    *kind = INTEGER;
    return fmt(p, *a ? "super.readBlock(%s)" : "super.read(%s)", a);
  }
  if (p->intent_used && !strcmp(x, "super") && !strcmp(n, "createIntent") &&
      at(p, "(")) {
    return collection_result(p, &p->intent_expressions,
                             fmt(p, "super.createIntent(%s)", arguments(p)));
  }
  if (!strcmp(dot, ".") && !has(p->extensions, n)) {
    if (!strcmp(n, "toCharArray") && at(p, "(")) {
      Parser q = *p;
      next(&q);
      Text owner = receiver_type(p, x);
      if ((!owner || !strcmp(owner, "String") || !strcmp(owner, "string")) &&
          take(&q, ")")) {
        *p = q;
        return collection_result(p, &p->char_arrays, fmt(p, "%s.split('')", x));
      }
    }
    if (collection_expression(p->char_arrays, x) ||
        (local && local->declared_type && !strcmp(local->declared_type, "$KChars"))) {
      if (!strcmp(n, "apply") && at(p, "{")) {
        Text work = named_lambda(p, CHAR_ARRAY_LAMBDA, n);
        return collection_result(
            p, &p->char_arrays,
            fmt(p, "(($a:string[])=>{(%s)($a);return $a;})(%s)", work, x));
      }
      if (!strcmp(n, "concatToString") && take(p, "(")) {
        need(p, ")");
        return fmt(p, "%s.join('')", x);
      }
    }
  }
  if (p->android_context && !strcmp(n, "apply") && at(p, "{") &&
      ((strlen(x) >= 7 && !strcmp(x + strlen(x) - 7, ".edit()")) ||
       (local && local->declared_type && !strcmp(local->declared_type, "$KEditor")))) {
    Text work = named_lambda(p, EDITOR_LAMBDA, n);
    return fmt(p, "(($editor:$KEditor)=>{(%s)($editor);return $editor;})(%s)", work, x);
  }
  if (p->intent_used && !has(p->extensions, n) && !strcmp(n, "apply") && at(p, "{") &&
      (collection_expression(p->intent_expressions, x) ||
       (local && local->declared_type && !strcmp(local->declared_type, "$KIntent")))) {
    Text work = named_lambda(p, INTENT_LAMBDA, n);
    return collection_result(
        p, &p->intent_expressions,
        fmt(p, "(($intent:$KIntent)=>{(%s)($intent);return $intent;})(%s)", work, x));
  }
  if (p->intent_used && !strcmp(n, "getParcelableExtra") && at(p, "<") &&
      !has(p->extensions, n)) {
    Parser look = *p;
    next(&look);
    Text target = type(&look);
    if (!strcmp(target, "$AndroidUri") && take(&look, ">") && at(&look, "(")) {
      *p = look;
      return fmt(p, "%s%sgetParcelableExtra(%s)", x, dot, arguments(p));
    }
  }
  if (p->camera_used && !strcmp(n, "apply") && at(p, "{")) {
    Text applied = camera_apply(p, x);
    if (applied) {
      return applied;
    }
  }
  if (p->media_used && !has(p->extensions, n) && !strcmp(n, "apply") && at(p, "{") &&
      collection_expression(p->media_players, x)) {
    Text work = named_lambda(p, MEDIA_LAMBDA, n);
    return fmt(p, "(($player:$KMediaPlayer)=>{(%s)($player);return $player;})(%s)",
               work, x);
  }
  if (p->power_used && !has(p->extensions, n)) {
    if (!strcmp(n, "newWakeLock") && at(p, "(")) {
      Text call = fmt(p, "%s%s%s(%s)", x, dot, n, arguments(p));
      return collection_result(p, &p->wake_locks, call);
    }
    if (!strcmp(n, "apply") && at(p, "{") && collection_expression(p->wake_locks, x)) {
      Text work = named_lambda(p, WAKE_LOCK_LAMBDA, n);
      return fmt(p, "(($lock:$KWakeLock)=>{(%s)($lock);return $lock;})(%s)", work, x);
    }
  }
  if (p->notification_used && !has(p->extensions, n) &&
      (collection_expression(p->notification_builders, x) ||
       (local && local->declared_type &&
        !strcmp(local->declared_type, "$KNotificationBuilder")))) {
    if (!strcmp(n, "apply") && at(p, "{")) {
      Text work = named_lambda(p, NOTIFICATION_LAMBDA, n);
      Text applied = fmt(
          p,
          "(($builder:$KNotificationBuilder)=>{(%s)($builder);return $builder;})(%s)",
          work, x);
      return collection_result(p, &p->notification_builders, applied);
    }
    if (at(p, "(") && notification_setter(n)) {
      Text result = fmt(p, "%s%s%s(%s)", x, dot, n, arguments(p));
      return collection_result(p, &p->notification_builders, result);
    }
  }
  if (!strcmp(n, "also") && at(p, "{") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        find_name(p->properties, fmt(p, "%s.also", local->declared_type)))) {
    Text work = named_lambda(p, p->in_suspend ? SUSPEND_LAMBDA : 0, n);
    *kind = receiver;
    return p->in_suspend
               ? fmt(p,
                     "(yield* (function*($v:any,$fn:any):Generator<any,any,any>{yield* "
                     "$fn($v);return $v;})(%s,%s))",
                     x, work)
               : fmt(p, "(($v:any,$fn:any)=>{$fn($v);return $v;})(%s,%s)", x, work);
  }
  if (!strcmp(n, "let") && !has(p->extensions, n) && (at(p, "(") || at(p, "{")) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    if (p->in_suspend && at(p, "{")) {
      Text work = named_lambda(p, SUSPEND_LAMBDA, n);
      return fmt(p, "(yield* (%s)(%s))", work, x);
    }
    Text callback = at(p, "{") ? named_lambda(p, 0, n) : arguments(p);
    return fmt(p, "(($value:any,$fn:any)=>$fn($value))(%s,%s)", x, callback);
  }
  if (!strcmp(n, "takeIf") && at(p, "{")) {
    *kind = receiver;
    return carry_element(
        p, x, fmt(p, "(($item:any)=>(%s)($item)?$item:null)(%s)", lambda(p), x));
  }
  if (at(p, "{")) {
    if (!strcmp(n, "map") && !has(p->extensions, n) &&
        !(local && local->declared_type &&
          lookup(p->source_types, local->declared_type))) {
      p->equality_used = 1;
      /* A list maps inline, so its lambda may call composables. A flow does not. */
      Text owner = receiver_type(p, x);
      int inlined = !owner || !strstr(owner, "Flow");
      Text mapped = fmt(p, "$mappedList($kMapReceiver(%s)%smap(%s))", x, dot,
                        named_lambda(p, inlined ? -1 : 0, n));
      if (inlined && p->lambda_kind) {
        associate(p, &p->element_types, mapped, number_name(p->lambda_kind));
      }
      if (collection_expression(p->list_expressions, x)) {
        collection_result(p, &p->list_expressions, mapped);
      }
      return mapped;
    }
    Text result = fmt(p, "%s%s%s(%s)", x, dot, n, named_lambda(p, 0, n));
    if ((!strcmp(n, "filter") || !strcmp(n, "flatMap")) && !has(p->extensions, n)) {
      p->equality_used = 1;
      result =
          collection_result(p, &p->list_expressions, fmt(p, "$mappedList(%s)", result));
      Text item = element_type(p, x);
      if (item) {
        associate(p, &p->element_types, result, item);
      }
    }
    return result;
  }
  if (!at(p, "(")) {
    if (!*kind && !strcmp(dot, ".")) {
      Text owner = receiver_type(p, x);
      *kind = !owner ? agreed_property(p, n)
              : !strcmp(owner, "SensorEvent") && !strcmp(n, "timestamp") ? WIDE_INTEGER
                                                                         : NON_NUMERIC;
      if (!*kind) {
        *kind = date_part(p, owner, n);
      }
    }
    if (!strcmp(dot, ".") && char_property(p, receiver_type(p, x), n)) {
      return collection_result(p, &p->char_expressions, fmt(p, "%s.%s", x, n));
    }
    return fmt(p, "%s%s%s", x, dot, n);
  }
  if (!strcmp(n, "filterTo") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    /* Append to the supplied collection in iteration order. The predicate can
     * inspect prior insertions, so filtering into a temporary is incorrect. */
    need(p, "(");
    Text out = expr(p, 0);
    int inside = take(p, ",") && !at(p, ")");
    if (!inside) {
      need(p, ")");
    }
    Text predicate = at(p, "{") ? named_lambda(p, 0, n) : expr(p, 0);
    if (inside) {
      take(p, ",");
      need(p, ")");
    }
    p->equality_used = 1;
    Text result =
        fmt(p,
            "(($xs:any,$out:any,$keep:any)=>{for(const $item of $xs)"
            "if($keep($item)&&($out.$kotlinSet!==true||!$kContains($out,$item)))"
            "$out.push($item);return $out;})(%s,%s,%s)",
            x, out, predicate);
    return collection_result(
        p, set_receiver(p, out) ? &p->set_expressions : &p->list_expressions, result);
  }
  Text method_key = fmt(p, "%s.%s", x, n);
  if (!lookup(p->method_params, method_key)) {
    Text owner = receiver_type(p, x);
    if (!owner && !strncmp(x, "new ", 4)) {
      Text end = strchr(x + 4, '(');
      if (end) {
        owner = source_text(p->src->arena, x + 4, end - x - 4);
      }
    }
    if (owner) {
      method_key = fmt(p, "%s.%s", owner, n);
    }
  }
  if ((!strcmp(n, "mod") || !strcmp(n, "div")) && !has(p->extensions, n) &&
      !lookup(p->method_params, method_key) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type)) &&
      at(p, "(")) {
    Parser look = *p;
    next(&look);
    if (!at(&look, ")")) {
      Numeric other;
      Text rhs = typed_expr(&look, 0, &other);
      if (take(&look, ")") && (receiver || other)) {
        *p = look;
        *kind = receiver > other ? receiver : other;
        int integral = *kind < SINGLE;
        Text calculation;
        if (!strcmp(n, "mod")) {
          calculation =
              fmt(p,
                  "(($a:number,$b:number)=>{%sconst r=$a%%$b;return "
                  "r!==0&&((r<0)!==($b<0))?r+$b:r;})(%s,%s)",
                  integral ? "if($b===0)throw {$exception:'ArithmeticException'};" : "",
                  x, rhs);
        } else if (integral) {
          p->division = 1;
          calculation =
              fmt(p, "$idiv(%s,%s,%s)", x, rhs, *kind == INTEGER ? "true" : "false");
        } else {
          calculation = fmt(p, "(%s/%s)", x, rhs);
        }
        return calculation;
      }
    }
  }
  Text a = named_arguments(p, lookup(p->method_params, method_key) ? method_key : n);
  if (callable_collision(p, method_key)) {
    return fmt(p, "%s%s$call_%s(%s)", x, dot, n, a);
  }
  if (!strcmp(n, "floorMod") && !strcmp(x, "Math") && !local && !has(p->fields, x) &&
      !lookup(p->source_types, x) &&
      (!lookup(p->type_imports, x) ||
       !strcmp(lookup(p->type_imports, x), "java.lang.Math"))) {
    *kind = INTEGER;
    return fmt(p,
               "(($x:number,$y:number)=>{if($y===0)throw "
               "{$exception:'ArithmeticException',message:'/ by zero'};"
               "const $r=$x%%$y;return $r===0?0:($r<0)===($y<0)?$r:$r+$y;})(%s)",
               a);
  }
  if (!strcmp(n, "hashCode") && !*a && !strcmp(dot, ".") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    *kind = INTEGER;
    return fmt(p,
               "(($s:any)=>{if(typeof $s!=='string')return $s.hashCode();"
               "let $h=0;for(let $i=0;$i<$s.length;$i++)"
               "$h=(31*$h+$s.charCodeAt($i))|0;return $h;})(%s)",
               x);
  }
  if (!strcmp(n, "digitToChar") && !strcmp(dot, ".") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    return fmt(p,
               "(($v:number,$r:number)=>{if($r<2||$r>36)throw "
               "{$exception:'IllegalArgumentException',message:'Invalid radix: '+$r};"
               "if($v<0||$v>=$r)throw {$exception:'IllegalArgumentException',"
               "message:'Digit '+$v+' does not represent a valid digit in radix '+$r};"
               "return String.fromCharCode($v+($v<10?48:55));})(%s,%s)",
               x, *a ? a : "10");
  }
  if (!strcmp(n, "distinct") && !*a && !strcmp(dot, ".") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    p->equality_used = 1;
    return fmt(
        p, "(($xs:any)=>Array.isArray($xs)?$kList([...$kSet($xs)]):$xs.distinct())(%s)",
        x);
  }
  if (p->android_context && !has(p->extensions, n) &&
      (!strcmp(n, "getString") || !strcmp(n, "getStringExtra") ||
       !strcmp(n, "getStringSet"))) {
    return collection_result(
        p, !strcmp(n, "getStringSet") ? &p->set_expressions : &p->string_expressions,
        fmt(p, "%s%s%s(%s)", x, dot, n, a));
  }
  if ((!strcmp(n, "filter") || !strcmp(n, "every")) &&
      (!strcmp(a, "$isDigit") || !strcmp(a, "$isLetterOrDigit")) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    /* Split strings into UTF-16 units, including unpaired surrogates. */
    if (!strcmp(n, "filter")) {
      return fmt(p,
                 "(($xs:any)=>typeof "
                 "$xs==='string'?$xs.split('').filter(%s).join(''):$xs.filter(%s))(%s)",
                 a, a, x);
    }
    return fmt(p,
               "(($xs:any)=>(typeof $xs==='string'?$xs.split(''):$xs).every(%s))(%s)",
               a, x);
  }
  if (!*a && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    if (!strcmp(n, "average")) {
      *kind = FLOATING;
      return fmt(p,
                 "(($xs:any)=>{let $sum=0,$n=0;for(const $x of "
                 "$xs){$sum+=$x;$n++;}return $sum/$n;})(%s)",
                 x);
    }
    if (!strcmp(n, "filterNotNull")) {
      p->equality_used = 1;
      return collection_result(
          p, &p->list_expressions,
          fmt(p,
              "(($xs:any)=>{const $out:any[]=[];for(const $x of "
              "$xs)if($x!==null)$out.push($x);return $kList($out);})(%s)",
              x));
    }
    if (!strcmp(n, "roundToLong")) {
      *kind = WIDE_INTEGER;
      return fmt(p,
                 "(($n:number)=>{if($n!==$n)throw "
                 "{$exception:'IllegalArgumentException',message:'Cannot round NaN "
                 "value.'};return "
                 "Math.min(9223372036854775807,Math.max(-9223372036854775808,Math."
                 "round($n)));})(%s)",
                 x);
    }
  }
  if (!strcmp(n, "roundToInt") && !*a && !has(p->extensions, n)) {
    p->narrow = 1;
    *kind = INTEGER;
    return fmt(p,
               "(($n:number)=>{if($n!==$n)throw "
               "{$exception:'IllegalArgumentException',message:'Cannot round NaN "
               "value.'};return $toInt(Math.round($n));})(%s)",
               x);
  }
  if (!(local && local->declared_type &&
        lookup(p->source_types, local->declared_type)) &&
      !has(p->extensions, n)) {
    if (*a && !strcmp(n, "pow") && (receiver == FLOATING || receiver == SINGLE)) {
      *kind = receiver;
      return fmt(
          p, receiver == SINGLE ? "Math.fround(Math.pow(%s,%s))" : "Math.pow(%s,%s)", x,
          a);
    }
    if (!*a && (!strcmp(n, "digitToInt") || !strcmp(n, "digitToIntOrNull"))) {
      p->char_predicate |= 6;
      if (!strcmp(n, "digitToInt")) {
        *kind = INTEGER;
      }
      return fmt(p, "%s(%s)", !strcmp(n, "digitToInt") ? "$digitToInt" : "$digitOrNull",
                 x);
    }
    if (!strcmp(n, "map") &&
        (!strcmp(a, "$digitToInt") || !strcmp(a, "$digitOrNull"))) {
      return fmt(p,
                 "(($xs:any)=>(typeof $xs==='string'?$xs.split(''):$xs).map(%s))(%s)",
                 a, x);
    }
  }
  if ((!strcmp(n, "removePrefix") || !strcmp(n, "removeSuffix")) && *a &&
      !has(p->extensions, n) && !lookup(p->method_params, method_key)) {
    int prefix = !strcmp(n, "removePrefix");
    return collection_result(
        p, &p->string_expressions,
        fmt(p, "(($s:string,$part:string)=>$s.%s($part)?$s.slice(%s):$s)(%s,%s)",
            prefix ? "startsWith" : "endsWith",
            prefix ? "$part.length" : "0,$s.length-$part.length", x, a));
  }
  if (!strcmp(n, "getOrNull") && *a) {
    Text item =
        fmt(p, "(($xs:any,$i:number)=>$i>=0&&$i<$xs.length?$xs[$i]:null)(%s,%s)", x, a);
    if (local && local->declared_type &&
        (!strcmp(local->declared_type, "string[]|null") ||
         !strcmp(local->declared_type, "string[]"))) {
      return collection_result(p, &p->string_expressions, item);
    }
    return item;
  }
  if ((!strcmp(n, "toIntOrNull") || !strcmp(n, "toLongOrNull")) && !*a) {
    p->decimal = 1;
    *kind = !strcmp(n, "toIntOrNull") ? INTEGER : WIDE_INTEGER;
    return fmt(p, "$decimal(%s,%s)", x, *kind == INTEGER ? "false" : "true");
  }
  if (!strcmp(n, "iterator") && !*a && !has(p->extensions, n) &&
      collection_expression(p->list_expressions, x)) {
    p->sequence_used = 1;
    return fmt(p, "$asSequence(%s).iterator()", x);
  }
  if (!strcmp(n, "sorted") && !*a && !has(p->extensions, n)) {
    p->equality_used = 1;
    return collection_result(
        p, &p->list_expressions,
        fmt(p, "$kList(%s.slice().sort(($a:any,$b:any)=>$a<$b?-1:$a>$b?1:0))", x));
  }
  if (!strcmp(n, "toMap") && !*a && !has(p->extensions, n) && !map_receiver(p, x)) {
    p->map_used = 1;
    return collection_result(p, &p->map_expressions,
                             fmt(p, "new $KMap<any,any>(%s,false)", x));
  }
  if (!strcmp(n, "toMap") && !*a && map_receiver(p, x)) {
    return collection_result(p, &p->map_expressions, fmt(p, "%s.toMap()", x));
  }
  if (!strcmp(n, "toSet") && !*a) {
    return set_result(p, x);
  }
  if (!strcmp(n, "single") && !*a && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    return fmt(p,
               "(($xs:any)=>{if(!$xs.length)throw "
               "{$exception:'NoSuchElementException',message:'Empty "
               "collection'};if($xs.length!==1)throw "
               "{$exception:'IllegalArgumentException',message:'More than one "
               "element'};return $xs[0];})(%s)",
               x);
  }
  if (!strcmp(n, "lastOrNull") && !*a && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    return fmt(p, "(($items:any)=>$items.length?$items[$items.length-1]:null)(%s)", x);
  }
  if (!strcmp(n, "singleOrNull") && !*a) {
    return fmt(p, "(($items:any)=>$items.length===1?$items[0]:null)(%s)", x);
  }
  Text local_extension = lookup(p->private_names, n);
  Text candidate =
      local_extension && has(p->extensions, local_extension) ? local_extension : n;
  Name *method = find_name(p->extensions, candidate);
  Text owner = receiver_type(p, x);
  if (method && !owner) {
    size_t length = strlen(x);
    if (length > 2 && !strcmp(x + length - 2, "()")) {
      Text base = fmt(p, "%.*s", (int)length - 2, x);
      if (has(p->getters, base) && lookup(p->source_types, base)) {
        owner = base;
      }
    }
  }
  if (method &&
      !(owner && method->declared_type && strcmp(owner, method->declared_type) &&
        (!strcmp(owner, "$KAudioTrack") || has(p->getters, owner)))) {
    n = candidate;
    if (!owner && !method->suspends && has(p->class_methods, n)) {
      /* A class of this package has its own member with this name. The receiver's type
       * is unknown here, and a member always wins over an extension in Kotlin. */
      return fmt(p,
                 "(($r:any,...$a:any[])=>typeof $r?.%s==='function'?$r.%s(...$a):"
                 "($extension_%s as any)($r,...$a))(%s%s%s)",
                 n, n, n, x, *a ? "," : "", a);
    }
    *kind = !strcmp(dot, ".") ? method->numeric : NON_NUMERIC;
    Text call = fmt(p, "$extension_%s(%s%s%s)", n, x, *a ? "," : "", a);
    return method->suspends && p->in_suspend ? fmt(p, "(yield* %s)", call) : call;
  }
  if ((!strcmp(n, "coerceAtLeast") || !strcmp(n, "coerceAtMost")) &&
      (receiver || !(local && local->declared_type &&
                     lookup(p->source_types, local->declared_type)))) {
    /* Compare once, preserving the receiver for equal bounds, signed zero
     * and unordered Float/Double values, as Kotlin's numeric overloads do. */
    *kind = receiver;
    return fmt(p, "(($x:any,$bound:any)=>$x%s$bound?$bound:$x)(%s,%s)",
               !strcmp(n, "coerceAtLeast") ? "<" : ">", x, a);
  }
  if (!strcmp(n, "coerceIn") &&
      (receiver || !(local && local->declared_type &&
                     lookup(p->source_types, local->declared_type))) &&
      !strcmp(dot, ".")) {
    *kind = receiver;
    p->coerce = 1;
    if (!strncmp(a, "$kotlinRange(", 13)) {
      return fmt(p,
                 "(($v:number,$r:number[])=>$coerceIn($v,$r.length?$r[0]:0,$r.length?$"
                 "r[$r.length-1]:-1))(%s,%s)",
                 x, a);
    }
    return fmt(p, "$coerceIn(%s,%s)", x, a);
  }
  if ((!strcmp(n, "substringBeforeLast") || !strcmp(n, "substringAfterLast")) &&
      !has(p->extensions, n)) {
    return collection_result(
        p, &p->string_expressions,
        fmt(p,
            "(($s:string,$delimiter:string,$missing:string=$s)=>{const "
            "$i=$s.lastIndexOf($delimiter);return $i<0?$missing:%s;})(%s,%s)",
            !strcmp(n, "substringBeforeLast") ? "$s.slice(0,$i)"
                                              : "$s.slice($i+$delimiter.length)",
            x, a));
  }
  if ((!strcmp(n, "substringBefore") || !strcmp(n, "substringAfter")) &&
      !strcmp(dot, ".")) {
    p->substring = 1;
    return collection_result(p, &p->string_expressions,
                             fmt(p, "$substring(%s,%s,%s)", x,
                                 !strcmp(n, "substringAfter") ? "true" : "false", a));
  }
  if (!strcmp(n, "join") && !*a) {
    a = "\", \"";
  }
  if (!strcmp(n, "isEmpty")) {
    return fmt(p, "(%s.length===0)", x);
  }
  if (!strcmp(n, "isNotEmpty")) {
    return fmt(p, "(%s.length!==0)", x);
  }
  if (!strcmp(n, "first")) {
    return fmt(p, "%s[0]", x);
  }
  if (!strcmp(n, "last")) {
    return fmt(
        p,
        "(($xs:any)=>{if(!$xs.length)throw {$exception:'NoSuchElementException'};"
        "return $xs[$xs.length-1];})(%s)",
        x);
  }
  if (!strcmp(n, "minDimension") && !strcmp(dot, ".") && !has(p->extensions, n)) {
    *kind = SINGLE;
    return fmt(p, "(($s:any)=>Math.min($s.width,$s.height))(%s)", x);
  }
  if (!strcmp(n, "takeLast") && !has(p->extensions, n)) {
    p->equality_used = 1;
    return fmt(p,
               "(($xs:any,$n:number)=>{%sif($n<0)throw "
               "{$exception:'IllegalArgumentException'};const "
               "result=$xs.slice(Math.max(0,$xs.length-$n));return typeof "
               "result==='string'?result:$kList(result);})(%s,%s)",
               strcmp(dot, "?.") ? "" : "if($xs==null)return null;", x, a);
  }
  if (!strcmp(n, "take") || !strcmp(n, "drop") || !strcmp(n, "dropLast")) {
    p->equality_used = 1;
    Text result =
        fmt(p,
            "(($xs:any,$n:number)=>{if($n<0)throw "
            "{$exception:'IllegalArgumentException'};const result=$xs.slice(%s);return "
            "typeof result==='string'?result:$kList(result);})(%s,%s)",
            !strcmp(n, "take")   ? "0,$n"
            : !strcmp(n, "drop") ? "$n"
                                 : "0,Math.max(0,$xs.length-$n)",
            x, a);
    if (collection_expression(p->list_expressions, x)) {
      collection_result(p, &p->list_expressions, result);
    }
    return result;
  }
  if (!strcmp(n, "get") && *a && local && local->declared_type &&
      !strcmp(local->declared_type, "$KJSONObject")) {
    return fmt(p, "%s%sget(%s)", x, dot, a);
  }
  if (!strcmp(n, "get") && *a && !map_receiver(p, x)) {
    return fmt(p, "%s[%s]", x, a);
  }
  if (!strcmp(n, "asReversed") && !*a && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    /* Keep the source list live and construct a fresh iterator on every traversal. */
    p->equality_used = 1;
    return fmt(p, "new $KReversed(%s)", x);
  }
  if (!strcmp(n, "toShortArray") && !*a && !has(p->extensions, n)) {
    return fmt(p, "[...%s]", x);
  }
  if (!strcmp(n, "copyOf") && !has(p->extensions, n)) {
    return fmt(
        p,
        "(($xs:any,$n:any)=>{if($n===undefined)return $xs.slice();if($n<0)throw "
        "{$exception:'NegativeArraySizeException'};const "
        "$out=$xs.slice(0,$n);while($out.length<$n)$out.push(0);return $out;})(%s,%s)",
        x, *a ? a : "undefined");
  }
  if (!strcmp(n, "flatten") && !*a && !has(p->extensions, n)) {
    p->equality_used = 1;
    return collection_result(
        p, &p->list_expressions,
        fmt(p,
            "(($rows:any)=>{const $out:any[]=[];for(const $row of $rows)for(const $v "
            "of $row)$out.push($v);return $kList($out);})(%s)",
            x));
  }
  if (!strcmp(n, "contentEquals") && *a && !has(p->extensions, n)) {
    p->equality_used = 1;
    return fmt(
        p,
        "(($a:any,$b:any)=>{if($a===$b)return "
        "true;if($a==null||$b==null||$a.length!==$b.length)return false;"
        "for(let $i=0;$i<$a.length;++$i){const $x=$a[$i],$y=$b[$i];if(typeof "
        "$x==='number'? "
        "($x===$y?($x===0&&1/$x!==1/$y):($x===$x||$y===$y)):!$kEquals($x,$y))return "
        "false;}return true;})(%s,%s)",
        x, a);
  }
  if (!strcmp(n, "reversed")) {
    p->equality_used = 1;
    return fmt(p,
               "(($xs:any)=>typeof "
               "$xs==='string'?Array.from($xs).reverse().join(''):$kList($xs.slice()."
               "reverse()))(%s)",
               x);
  }
  if (!strcmp(n, "toString") && local && local->declared_type &&
      !strcmp(local->declared_type, "$KByteArrayOutputStream")) {
    return fmt(p, "%s.toString(%s)", x, a);
  }
  if (!strcmp(n, "toString") && local && local->declared_type &&
      !strcmp(local->declared_type, "StringBuilder")) {
    return fmt(p, "%s.toString()", x);
  }
  if (p->byte_transform && !strcmp(n, "format") && !strcmp(x, "\"%02x\"") &&
      !has(p->extensions, n)) {
    return fmt(p, "((%s)&255).toString(16).padStart(2,'0')", a);
  }
  if (!strcmp(n, "format") && !has(p->extensions, n) && (*x == '"' || *x == '`') &&
      !strcmp(dot, ".")) {
    p->number_format = 1;
    return collection_result(p, &p->string_expressions,
                             fmt(p, "$kFormat(%s,[%s])", x, a));
  }
  if (!strcmp(n, "toString")) {
    if (*a) {
      return fmt(p,
                 "(($v:number,$r:number)=>{if($r<2||$r>36)throw "
                 "{$exception:'IllegalArgumentException'};"
                 "return $v.toString($r);})(%s,%s)",
                 x, a);
    }
    return fmt(p, "$kString(%s)", x);
  }
  if (!strcmp(n, "toByte") && !*a && !has(p->extensions, n)) {
    *kind = INTEGER;
    return fmt(p, "((%s<<24)>>24)", x);
  }
  if (!strcmp(n, "toShort") && !*a) {
    *kind = INTEGER;
    return fmt(p, "((%s<<16)>>16)", x);
  }
  if (!strcmp(n, "isFinite") && !*a && !has(p->extensions, n)) {
    *kind = NON_NUMERIC;
    return fmt(p, "Number.isFinite(%s)", x);
  }
  if (!receiver && !*a && (!strcmp(n, "toLong") || !strcmp(n, "toInt")) &&
      !has(p->extensions, n)) {
    p->decimal = 1;
    *kind = !strcmp(n, "toLong") ? WIDE_INTEGER : INTEGER;
    return fmt(p,
               "(($v:string|number)=>{if(typeof $v==='number')return Math.trunc($v);"
               "const $n=$decimal($v,%s);if($n===null)throw "
               "{$exception:'NumberFormatException'};"
               "return $n;})(%s)",
               *kind == WIDE_INTEGER ? "true" : "false", x);
  }
  if (!strcmp(n, "toInt") && !*a) {
    *kind = INTEGER;
    if (receiver == WIDE_INTEGER) {
      return fmt(p, "(%s|0)", x);
    }
    if (receiver >= SINGLE) {
      p->narrow = 1;
      return fmt(p, "$toInt(%s)", x);
    }
    return fmt(p, "Math.trunc(Number(%s))", x);
  }
  if (!strcmp(n, "toLong") && !*a && receiver) {
    *kind = WIDE_INTEGER;
    return receiver >= SINGLE ? fmt(p, "Math.trunc(%s)", x) : x;
  }
  if (!strcmp(n, "nextFloat") && !*a && p->random_import) {
    *kind = SINGLE;
  }
  if (!strcmp(n, "toFloat") && !*a) {
    *kind = SINGLE;
    return fmt(p, "Math.fround(%s)", x);
  }
  if (!strcmp(n, "toDoubleOrNull") && !*a && !has(p->extensions, n)) {
    *kind = FLOATING;
    return fmt(
        p,
        "(($s:string)=>{const s=$s.replace(/^[\\x00-\\x20]+|[\\x00-\\x20]+$/g,'');"
        "if(/^[+-]?(NaN|Infinity)$/.test(s))return s.endsWith('NaN')?NaN:Number(s);"
        "if(/^[+-]?([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][+-]?[0-9]+)?[dDfF]?$/"
        ".test(s))return Number(s.replace(/[dDfF]$/,''));"
        "const "
        "m=/"
        "^([+-]?)0[xX]([0-9a-fA-F]+(?:[.][0-9a-fA-F]*)?|[.][0-9a-fA-F]+)[pP]([+-]?[0-9]"
        "+)[dDfF]?$/.exec(s);"
        "if(!m)return null;const pieces=m[2].split('.');const "
        "digits=pieces.join('').replace(/^0+/,'');"
        "const sign=m[1]==='-'?-1:1;if(!digits)return sign*0;"
        "const head=digits.slice(0,15);const "
        "power=Number(m[3])+4*(digits.length-head.length-(pieces[1]||'').length);"
        "const value=parseInt(head,16);return sign*(power < "
        "-1022?(value*2**(power+1022))*2**(-1022):value*2**power);})(%s)",
        x);
  }
  if (!strcmp(n, "toDouble")) {
    *kind = FLOATING;
    return fmt(p, "Number(%s)", x);
  }
  if (!strcmp(n, "sum")) {
    p->sum = 1;
    Text items = element_type(p, x);
    *kind = items ? numeric_type(items) : NON_NUMERIC;
    return fmt(p, "$sum(%s)", x);
  }
  if (!strcmp(n, "filter") && !has(p->extensions, n)) {
    p->equality_used = 1;
    return collection_result(p, &p->list_expressions,
                             fmt(p, "$mappedList(%s%sfilter(%s))", x, dot, a));
  }
  if (!strcmp(n, "map") && !has(p->extensions, n) &&
      !(local && local->declared_type &&
        lookup(p->source_types, local->declared_type))) {
    p->equality_used = 1;
    return fmt(p, "$mappedList($kMapReceiver(%s)%smap(%s))", x, dot, a);
  }
  if (!strcmp(n, "startCoroutine") && lookup(p->type_imports, n) &&
      !strcmp(lookup(p->type_imports, n), "kotlin.coroutines.startCoroutine")) {
    p->coroutine_used = 1;
    return fmt(p, "$startCoroutine(%s,%s)", x, a);
  }
  if (!strcmp(dot, ".")) {
    Numeric result = class_method_kind(p, receiver_type(p, x), n);
    *kind = result                     ? result
            : has(p->class_methods, n) ? NON_NUMERIC
            : *kind                    ? *kind
                                       : reader_kind(n);
  }
  return fmt(p, "%s%s%s(%s)", x, dot, n, a);
}

/* Only commit to type arguments after finding the matching close and call.
 * Ordinary comparisons keep their expression precedence. */
static int generic_call_ahead(Parser *p) {
  Parser look = *p;
  int depth = 0;
  do {
    if (take(&look, "<")) {
      depth++;
    } else if (take(&look, ">")) {
      depth--;
    } else if (letter(*look.token) || at(&look, "?") || at(&look, ",") ||
               at(&look, "*")) {
      next(&look);
    } else {
      return 0;
    }
  } while (depth);
  return at(&look, "(");
}

static Text typed_expr(Parser *p, int min, Numeric *result) {
  enter(p);
  Numeric kind = NON_NUMERIC;
  Text x = primary(p, &kind);
  Text safe_local = NULL, safe_expression = NULL;
  if (at(p, "<") && generic_call_ahead(p)) {
    next(p);
    Text t = type(p);
    while (take(p, ",")) {
      Text arg = type(p);
      t = fmt(p, "%s,%s", t, arg);
    }
    need(p, ">");
    if (has(p->reified_functions, x)) {
      Text test = type_predicate(p, t, "v");
      Text args = call_arguments(p);
      x = fmt(p, "%s<%s>((v:any)=>%s%s%s)", x, t, test, *args ? "," : "", args);
    } else {
      if ((lookup(p->source_types, x) || isupper((unsigned char)*x)) &&
          !has(p->results, x) && !has(p->locals, x)) {
        Text args = named_arguments(p, x);
        x = fmt(p, "new %s<%s>(%s)", x, t, args);
      } else {
        x = fmt(p, "%s<%s>", x, t);
      }
    }
  }
  for (;;) {
    /* A newline separates when entries before infix words. */
    if (p->newline && (letter(*p->token) || at(p, "++") || at(p, "--") || at(p, "+") ||
                       at(p, "-") || at(p, "("))) {
      break;
    }
    if (take(p, "as")) {
      kind = numeric_type(p->token);
      x = take(p, "?") ? checked_value(p, x, 1) : fmt(p, "(%s as %s)", x, type(p));
      continue;
    }
    if (at(p, ":")) {
      Parser look = *p;
      next(&look);
      if (take(&look, ":")) {
        *p = look;
        x = fmt(p, "(($target:any)=>$target.%s.bind($target))(%s)", name(p), x);
        kind = NON_NUMERIC;
        continue;
      }
    }
    Text test = min <= 6 ? infix_test(p, x) : NULL;
    if (test) {
      kind = NON_NUMERIC;
      x = test;
      continue;
    }
    if (at(p, ".") || at(p, "?.")) {
      Text dot = next(p);
      /* Bind before lowering a safe call. A conversion or extension can
       * replace the member access entirely, losing its null guard. */
      if (!strcmp(dot, "?.")) {
        Text call = member(p, "$receiver", ".", &kind);
        if (p->in_suspend && !strncmp(call, "(yield* ", 8)) {
          x = fmt(p,
                  "(yield* "
                  "(function*(this:any,$receiver:any):Generator<any,any,any>{return "
                  "$receiver===null?null:%s;})%s%s))",
                  call, p->class_label ? ".call(this," : "(", x);
        } else {
          Text local = has(p->locals, x) ? x : NULL;
          x = fmt(p, "(($receiver:any)=>$receiver===null?null:%s)(%s)", call, x);
          if (local) {
            safe_local = local;
            safe_expression = x;
          }
          if (collection_expression(p->list_expressions, call)) {
            collection_result(p, &p->list_expressions, x);
          }
        }
      } else {
        x = member(p, x, dot, &kind);
      }
      continue;
    }
    if (at(p, "(")) {
      Name *function = find_name(p->results, x);
      kind = function ? function->numeric : NON_NUMERIC;
      if (!strcmp(x, "$receiver.read")) {
        Name *read = find_name(p->locals, "read");
        if (read && read->access && !strcmp(read->access, x)) {
          kind = read->numeric;
        }
      }
      if (!strcmp(x, "$KSystemClock.elapsedRealtime")) {
        kind = WIDE_INTEGER;
      }
      if (!strcmp(x, "Math.sqrt") || !strcmp(x, "Math.sin") || !strcmp(x, "Math.cos")) {
        kind = FLOATING;
      }
      Name *member_call = !strncmp(x, "this.", 5) ? find_name(p->fields, x + 5) : NULL;
      Name *local_call = find_name(p->locals, x);
      if (local_call && local_call->callback_result) {
        kind = local_call->callback_result;
      }
      if (member_call && kind == NON_NUMERIC) {
        kind = member_call->numeric;
      }
      int suspend_call = local_call    ? local_call->suspends
                         : member_call ? member_call->suspends
                                       : has(p->suspending, x) && !has(p->locals, x);
      if (suspend_call && !p->in_suspend && !p->collecting) {
        source_error(p->src, p->start, "suspend call outside suspend function: %s", x);
      }
      int file_listing = p->files_used && !strcmp(x, "$receiver.listFiles");
      Text callee = x;
      if (member_call && p->class_label &&
          callable_collision(p, fmt(p, "%s.%s", p->class_label, x + 5))) {
        callee = fmt(p, "this.$call_%s", x + 5);
      } else if (callable_collision(p, x)) {
        callee = fmt(p, "$call_%s", x);
      }
      x = fmt(p, suspend_call ? "(yield* %s(%s))" : "%s(%s)", callee,
              named_arguments(p, x));
      if (function && function->element_type) {
        associate(p, &p->element_types, x, function->element_type);
      }
      if (file_listing) {
        collection_result(p, &p->list_expressions, x);
      }
      if (function && function->declared_type &&
          !strncmp(function->declared_type, "$KMap<", 6)) {
        collection_result(p, &p->map_expressions, x);
      }
      continue;
    }
    if (take(p, "[")) {
      kind = NON_NUMERIC;
      Text index = expr(p, 0);
      if (at(p, ",")) {
        while (take(p, ",")) {
          if (at(p, "]")) {
            break;
          }
          index = fmt(p, "%s,%s", index, expr(p, 0));
        }
        need(p, "]");
        x = take(p, "=") ? fmt(p, "%s.set(%s,%s)", x, index, expr(p, 1))
                         : fmt(p, "%s.get(%s)", x, index);
        continue;
      }
      need(p, "]");
      if (map_receiver(p, x)) {
        if (take(p, "=")) {
          x = fmt(p, "%s.put(%s,%s)", x, index, expr(p, 1));
        } else {
          int list = collection_expression(p->maps_of_lists, x);
          x = fmt(p, "%s.get(%s)", x, index);
          if (list) {
            collection_result(p, &p->list_expressions, x);
          }
        }
      } else {
        Text item = element_type(p, x);
        int text = string_receiver(p, x);
        x = fmt(p, "%s[%s]", x, index);
        if (text) {
          collection_result(p, &p->char_expressions, x);
        }
        if (item && !strncmp(item, "$items:", 7)) {
          associate(p, &p->element_types, x, item + 7);
        }
      }
      continue;
    }
    if (take(p, "!!")) {
      x = fmt(p,
              "(($value:any)=>{if($value===null)throw "
              "{$exception:'NullPointerException',message:null};return $value;})(%s)",
              x);
      continue;
    }
    if (at(p, "++") || at(p, "--")) {
      x = fmt(p, "%s%s", x, next(p));
      continue;
    }

    static const struct {
      Text op, lower;
      int prec;
    } binary[] = {
        {"=", "=", 1},    {"+=", "+=", 1},  {"-=", "-=", 1},   {"*=", "*=", 1},
        {"/=", "/=", 1},  {"%=", "%=", 1},  {"||", "||", 2},   {"&&", "&&", 3},
        {"==", "===", 4}, {"!=", "!==", 4}, {"===", "===", 4}, {"!==", "!==", 4},
        {"<", "<", 5},    {">", ">", 5},    {"<=", "<=", 5},   {">=", ">=", 5},
        {"?:", "??", 7},  {"to", "to", 8},  {"and", "&", 8},   {"or", "|", 8},
        {"xor", "^", 8},  {"shl", "<<", 8}, {"shr", ">>", 8},  {"ushr", ">>>", 8},
        {"..", "1", 9},   {"..<", "2", 9},  {"until", "2", 9}, {"downTo", "-1", 9},
        {"+", "+", 10},   {"-", "-", 10},   {"*", "*", 11},    {"/", "/", 11},
        {"%", "%", 11},   {NULL, NULL, 0}};

    int i = 0;
    while (binary[i].op && !at(p, binary[i].op)) {
      i++;
    }
    int prec = binary[i].prec;
    if (!prec || prec < min) {
      break;
    }
    if (at(p, "?:")) {
      Parser look = *p;
      next(&look);
      if (at(&look, "return") || at(&look, "continue") || at(&look, "break")) {
        break;
      }
    }
    next(p);
    Numeric right;
    Text literal = p->token;
    Text y = typed_expr(p, prec + 1, &right), op = binary[i].lower;
    if (prec == 4 && strlen(binary[i].op) == 2 && !(kind && right) &&
        strcmp(x, "null") && strcmp(y, "null")) {
      p->equality_used = 1;
      /* A safe access equal to a non-null literal proves that its local
       * receiver is present. Preserve that fact for the checked branch. */
      if (safe_expression == x && !strcmp(op, "===") && !strcmp(literal, y) &&
          ((*y == '"' && !strchr(y, '$')) || !strcmp(y, "true") ||
           !strcmp(y, "false"))) {
        x = fmt(p, "(%s!==null && $kEquals(%s,%s))", safe_local, x, y);
      } else {
        x = fmt(p, "(%s$kEquals(%s,%s))", *op == '!' ? "!" : "", x, y);
      }
      kind = NON_NUMERIC;
      continue;
    }
    if (!strcmp(op, "+") && job_dispatcher(y)) {
      x = fmt(p, "%s(%s)", y, x);
      kind = NON_NUMERIC;
      continue;
    }
    Text changed = state_flow_binary(p, x, op, y);
    if (changed) {
      x = changed;
      kind = NON_NUMERIC;
      continue;
    }
    if ((!strcmp(op, "+") || !strcmp(op, "-")) && set_receiver(p, x)) {
      Text items = !strcmp(op, "+")
                       ? fmt(p, "%s.concat(%s)", x, y)
                       : fmt(p,
                             "(($set:any[],$remove:any[])=>$set.filter(($v:any)=>"
                             "!$kContains($remove,$v)))(%s,[].concat(%s))",
                             x, y);
      x = set_result(p, items);
      kind = NON_NUMERIC;
      continue;
    }
    Text code = char_arithmetic(p, x, op, y, &kind, right);
    if (code) {
      x = code;
      continue;
    }
    if (!strcmp(op, "-") && *y == '\'' && kind == NON_NUMERIC) {
      x = fmt(p, "(%s.charCodeAt(0)-%s.charCodeAt(0))", x, y);
      kind = INTEGER;
      continue;
    }
    if (!strcmp(op, "+=")) {
      Text target = receiver_type(p, x);
      if (target && !strcmp(target, "MutableSet") && !lookup(p->source_types, target)) {
        p->equality_used = 1;
        x = fmt(p,
                "(($set:any,$item:any)=>{if(!$kContains($set,$item))$set.push($item);})"
                "(%s,%s)",
                x, y);
        kind = NON_NUMERIC;
        continue;
      }
      if (target && !strcmp(target, "MutableList") &&
          !lookup(p->source_types, target)) {
        Text source = receiver_type(p, y);
        int many =
            collection_expression(p->list_expressions, y) ||
            (source && (!strcmp(source, "List") || !strcmp(source, "MutableList")));
        x = fmt(p, many ? "%s.push(...%s)" : "%s.push(%s)", x, y);
        kind = NON_NUMERIC;
        continue;
      }
    }
    Text lhs_type = !strcmp(op, "+") ? receiver_type(p, x) : NULL;
    if (!strcmp(op, "+") && (collection_expression(p->list_expressions, x) ||
                             (lhs_type && (!strcmp(lhs_type, "List") ||
                                           !strcmp(lhs_type, "MutableList"))))) {
      p->equality_used = 1;
      x = collection_result(p, &p->list_expressions,
                            fmt(p, "$kList(%s.concat(%s))", x, y));
      kind = NON_NUMERIC;
      continue;
    }
    /* A nullable numeric receiver and a matching default keep the same
     * arithmetic category after the Elvis operator. */
    if (!strcmp(op, "??") && (kind || right) && (!kind || !right || kind == right)) {
      kind = kind ? kind : right;
      x = fmt(p, "(%s ?? %s)", x, y);
      continue;
    }
    if (!strcmp(op, "to")) {
      PairKinds *pairs = &p->pairs;
      pairs->mixed |=
          pairs->count++ && (pairs->part[0] != kind || pairs->part[1] != right);
      pairs->part[0] = kind;
      pairs->part[1] = right;
      kind = NON_NUMERIC;
      p->pair = 1;
      x = fmt(p, "new $Pair(%s,%s)", x, y);
      continue;
    }
    if (prec == 9) {
      p->ranges = 1;
      if (*x == 39 && *y == 39) {
        x = fmt(p,
                "$kotlinRange(%s.charCodeAt(0),%s.charCodeAt(0),%s).map(($c:number)=>"
                "String.fromCharCode($c))",
                x, y, op);
        associate(p, &p->element_types, x, "Char");
      } else {
        x = fmt(p, "$kotlinRange(%s,%s,%s)", x, y, op);
      }
      if (kind && kind <= WIDE_INTEGER && right && right <= WIDE_INTEGER) {
        Text item = kind == INTEGER && right == INTEGER ? "Int" : "Long";
        associate(p, &p->element_types, x, item);
      }
      kind = NON_NUMERIC;
      continue;
    }
    /* DrawScope expressions may use inferred locals or a local function
     * returning Offset. Evaluate each operand once before dispatching.
     * Both inputs are dynamic here. Preserve their dynamic result type so
     * an inferred scalar does not acquire an Offset union in TypeScript. */
    if (!kind && has(p->locals, "$drawScope") && strlen(op) == 1 &&
        strchr("+-*/", op[0])) {
      int scalar = op[0] == '*' || op[0] == '/';
      x = fmt(p,
              "(($l:any,$r:any):any=>$l!=null&&$l.$offset===true?"
              "({$offset:true,x:Math.fround($l.x%s$r%s),y:Math.fround($l.y%s$r%s)})"
              ":($l%s$r))(%s,%s)",
              op, scalar ? "" : ".x", op, scalar ? "" : ".y", op, x, y);
      continue;
    }
    if ((prec >= 10 || (prec == 1 && op[1] == '=')) && kind && right &&
        (kind == SINGLE || right == SINGLE) && kind != FLOATING && right != FLOATING) {
      x = float_operation(p, x, op, y, kind, right);
      kind = SINGLE;
      continue;
    }
    int assign = !strcmp(op, "/=");
    if (!kind || !right || (prec < 10 && prec != 8 && !assign)) {
      kind = NON_NUMERIC;
    } else if (right > kind) {
      kind = right;
    }
    if (kind && kind < SINGLE && (assign || !strcmp(op, "/"))) {
      p->division = 1;
      Text quotient =
          fmt(p, "$idiv(%s,%s,%s)", x, y, kind == INTEGER ? "true" : "false");
      x = assign ? fmt(p, "(%s = %s)", x, quotient) : quotient;
    } else {
      x = fmt(p, "(%s %s %s)", x, op, y);
    }
  }
  *result = kind;
  p->depth--;
  return x;
}

static Text block(Parser *p) {
  need(p, "{");
  Name *saved = p->locals, *getters = p->getters;
  Name *results = p->results, *extensions = p->extensions;
  Name *reified_functions = p->reified_functions;
  Text body = "";
  while (!take(p, "}")) {
    Text s = statement(p);
    body = fmt(p, "%s%s\n", body, s);
  }
  p->locals = saved;
  p->getters = getters;
  p->results = results;
  p->extensions = extensions;
  p->reified_functions = reified_functions;
  return fmt(p, "{%s}", body);
}

static Text kotlin_for(Parser *p) {
  need(p, "(");
  Name *outer = p->locals;
  Text binds = "", n;
  if (take(p, "(")) {
    n = fmt(p, "$row%u", p->serial++);
    unsigned index = 0;
    do {
      Text part = name(p);
      if (strcmp(part, "_")) {
        bind_name(p, &p->locals, part);
        p->locals->component = index + 1;
        binds = fmt(
            p,
            "%sconst %s=Array.isArray(%s)?(%s as any)[%u]:(%s as any).component%u();",
            binds, part, n, n, index, n, index + 1);
      }
      index++;
    } while (take(p, ",") && !at(p, ")"));
    need(p, ")");
  } else {
    n = name(p);
    bind_name(p, &p->locals, n);
  }
  Name *body_locals = p->locals;
  p->locals = outer;
  need(p, "in");
  Text values = expr(p, 0);
  need(p, ")");
  Text element = element_type(p, values);
  if (element && !*binds) {
    body_locals->numeric = numeric_type(element);
  }
  if (element && !strncmp(element, "$Pair:", 6)) {
    for (Name *part = body_locals; part != outer; part = part->next) {
      if (part->component == 1 || part->component == 2) {
        part->numeric = (Numeric)(element[5 + part->component] - '0');
      }
    }
  }
  if (element && lookup(p->data_fields, element)) {
    for (Name *part = body_locals; part != outer; part = part->next) {
      if (!part->component) {
        part->declared_type = element;
        continue;
      }
      Name *field =
          find_name(p->properties, fmt(p, "%s.component%u", element, part->component));
      if (field) {
        part->numeric = field->numeric;
        part->declared_type = field->declared_type;
      }
    }
  }
  Text array = receiver_type(p, values);
  if (!*binds && array &&
      (!strcmp(array, "ByteArray") || !strcmp(array, "ShortArray") ||
       !strcmp(array, "IntArray"))) {
    body_locals->numeric = INTEGER;
  }
  if (!*binds &&
      (string_receiver(p, values) || (element && !strcmp(element, "Char")))) {
    body_locals->declared_type = "Char";
  }
  p->locals = body_locals;
  Text body = statement(p);
  p->locals = outer;
  return fmt(p, "for(const %s of %s){%s%s}", n, values, binds, body);
}

static Text return_label(Parser *p) {
  if (!take(p, "@")) {
    return NULL;
  }
  Name *target = find_name(p->return_targets, p->token);
  if (!target) {
    source_error(p->src, p->start, "unresolved lambda return label: %s", p->token);
  }
  next(p);
  if (!target->access) {
    target->access = fmt(p, "$return%u", p->serial++);
  }
  return target->access;
}

/* Bind receiver members before parameters so a parameter or a lambda local
 * shadows the corresponding property, including inside string templates. */
static void bind_extension_members(Parser *p, Text owner) {
  Text platform = android_context_type(p, owner);
  bind_name(p, &p->locals, "$extensionOwner");
  p->locals->declared_type = platform ? platform : owner;
  bind_android_receiver(p, owner, &p->locals, "$receiver");
  Text imported = lookup(p->type_imports, owner);
  if (!lookup(p->source_types, owner) &&
      (!strcmp(owner, "java.io.BufferedReader") ||
       (imported && !strcmp(imported, "java.io.BufferedReader")) ||
       (!imported && !strcmp(owner, "BufferedReader") &&
        has(p->wildcards, "java.io.")))) {
    bind_name(p, &p->locals, "read");
    p->locals->access = "$receiver.read";
    p->locals->numeric = INTEGER;
    bind_name(p, &p->locals, "readLine");
    p->locals->access = "$receiver.readLine";
  }
  if (coroutine_symbol(p, owner, lookup(p->type_imports, owner), "CoroutineScope")) {
    p->jobs_used = 1;
    bind_name(p, &p->locals, "$coroutineReceiver");
    p->locals->access = "$receiver";
    bind_name(p, &p->locals, "ensureActive");
    p->locals->access = "$receiver.ensureActive";
    bind_name(p, &p->locals, "isActive");
    p->locals->access = "$receiver.isActive";
  }
  size_t len = strlen(owner);
  for (Name *field = p->properties; field; field = field->next) {
    if (!strncmp(field->name, owner, len) && field->name[len] == '.') {
      bind_name(p, &p->locals, field->name + len + 1);
      p->locals->access = fmt(p, "$receiver.%s", p->locals->name);
      p->locals->numeric = field->numeric;
      p->locals->declared_type = field->declared_type;
    }
  }
}

static Text stmt(Parser *p) {
  Text failure = kotlin_error(p);
  if (failure) {
    return fmt(p, "throw %s;", failure);
  }
  if (at(p, "@")) {
    annotations(p);
    if (p->compose_annotation) {
      source_error(p->src, p->start, "unsupported composable statement");
    }
  }
  if (at(p, "suspend")) {
    Parser look = *p;
    next(&look);
    if (take(&look, "fun")) {
      *p = look;
      p->suspend_modifier = 1;
      return function(p, LOCAL_FUNCTION);
    }
  }
  if (at(p, "fun")) {
    Parser look = *p;
    next(&look);
    if (!at(&look, "(")) {
      next(p);
      return function(p, LOCAL_FUNCTION);
    }
  }
  if (letter(*p->token)) {
    Parser look = *p;
    next(&look);
    if (at(&look, "@") && !at(p, "return") && !at(p, "break") && !at(p, "continue")) {
      Text label = next(p);
      next(p);
      return fmt(p, "%s: %s", label, statement(p));
    }
  }
  if (take(p, ";")) {
    return "";
  }
  if (at(p, "{")) {
    return block(p);
  }
  if (take(p, "throw")) {
    return fmt(p, "throw %s;", expr(p, 0));
  }
  if (take(p, "try")) {
    Text b = block(p), handlers = "", cleanup = "";
    while (take(p, "catch")) {
      need(p, "(");
      Text n = name(p);
      need(p, ":");
      Text t = caught_type(p);
      need(p, ")");
      Text h = block(p);
      Text test = !strcmp(t, "Exception") || !strcmp(t, "Throwable")
                      ? "$error.$exception!==undefined"
                      : fmt(p, "$error.$exception===\"%s\"", t);
      if (!strcmp(t, "IllegalArgumentException")) {
        test = fmt(p, "(%s||$error.$exception==='NumberFormatException')", test);
      }
      handlers = fmt(p, "%sif(%s){const %s=$error;%s}else ", handlers, test, n, h);
    }
    if (take(p, "finally")) {
      cleanup = fmt(p, "finally%s", block(p));
    }
    if (!*handlers && !*cleanup) {
      source_error(p->src, p->start, "try requires catch or finally");
    }
    return fmt(p, "try%s%s%s", b,
               *handlers ? fmt(p,
                               "catch($error:any){if($error.$returnTo!==undefined)"
                               "throw $error;%s{throw $error;}}",
                               handlers)
                         : "",
               cleanup);
  }
  if (at(p, "val") || at(p, "var")) {
    int immutable = take(p, "val");
    if (!immutable) {
      next(p);
    }
    if (take(p, "(")) {
      unsigned temp = p->serial++;
      int index = 0;
      Text binds = "";
      do {
        Text key = name(p);
        index++;
        if (strcmp(key, "_")) {
          bind_name(p, &p->locals, key);
          binds = fmt(p,
                      "%s%s %s=Array.isArray($parts%u)?($parts%u as any)[%d]:($parts%u "
                      "as any).component%d();",
                      binds, immutable ? "const" : "let", key, temp, temp, index - 1,
                      temp, index);
        }
      } while (take(p, ","));
      need(p, ")");
      need(p, "=");
      return fmt(p, "const $parts%u=%s;%s", temp, expr(p, 0), binds);
    }
    Text n = name(p);
    if (immutable && take(p, ".")) {
      Text owner = n, property = name(p);
      Text platform = android_context_type(p, owner);
      if (platform) {
        owner = platform;
      }
      int annotated = take(p, ":");
      Numeric declared = annotated ? numeric_type(p->token) : NON_NUMERIC;
      Text ret = annotated ? fmt(p, ":%s", type(p)) : "";
      if (take(p, "by")) {
        Text delegate = expr(p, 0);
        bind_name(p, &p->extension_getters, property);
        p->extension_getters->numeric = declared;
        p->extension_getters->declared_type = owner;
        return fmt(p,
                   "const $delegate_%s=%s;const $property_%s={name:\"%s\"};function "
                   "$get_%s($receiver:any)%s{return "
                   "$delegate_%s.getValue($receiver,$property_%s);}",
                   property, delegate, property, property, property, ret, property,
                   property);
      }
      need(p, "get");
      need(p, "(");
      need(p, ")");
      int outer = p->receiver;
      Numeric outer_kind = p->receiver_kind;
      p->receiver = 1;
      p->receiver_kind = numeric_type(owner);
      Name *saved = p->locals;
      bind_extension_members(p, owner);
      Numeric inferred = NON_NUMERIC;
      Text body =
          take(p, "=") ? fmt(p, "{return %s;}", typed_expr(p, 0, &inferred)) : block(p);
      p->receiver = outer;
      p->receiver_kind = outer_kind;
      p->locals = saved;
      bind_name(p, &p->extension_getters, property);
      p->extension_getters->numeric = annotated ? declared : inferred;
      p->extension_getters->declared_type = owner;
      return fmt(p, "function $get_%s($receiver:any)%s%s", property, ret, body);
    }
    int annotated = take(p, ":");
    Text declared_type = annotated ? p->token : NULL;
    Numeric declared = annotated ? numeric_type(p->token) : NON_NUMERIC;
    Text t = annotated ? fmt(p, ":%s", type(p)) : "";
    if (take(p, "by")) {
      if (!at(p, "lazy")) {
        return delegated_local(p, n, declared, immutable);
      }
      if (!immutable) {
        source_error(p->src, p->start, "lazy requires val");
      }
      need(p, "lazy");
      need(p, "{");
      Text v = expr(p, 0);
      need(p, "}");
      bind_name(p, &p->getters, n);
      return fmt(
          p,
          "let $ready_%s=false;let $value_%s:any;function "
          "%s()%s{if(!$ready_%s){$value_%s=%s;$ready_%s=true;}return $value_%s;}",
          n, n, n, t, n, n, v, n, n);
    }
    if (take(p, "get")) {
      need(p, "(");
      need(p, ")");
      need(p, "=");
      bind_name(p, &p->getters, n);
      return fmt(p, "function %s()%s{return %s;}", n, t, expr(p, 0));
    }
    if (annotated && !immutable && !at(p, "=") && p->newline) {
      /* A do loop always executes its first statement. Only accept a
       * direct first assignment until conditional data flow is available. */
      Parser look = *p;
      if (take(&look, "do")) {
        take(&look, "{");
      }
      if (!take(&look, n) || !at(&look, "=")) {
        source_error(p->src, p->start, "expected definite assignment to %s", n);
      }
      bind_name(p, &p->locals, n);
      p->locals->numeric = declared;
      p->locals->declared_type = declared_type;
      p->locals->pending_init = 2;
      return fmt(p, "let %s%s;", n, t);
    }
    need(p, "=");
    /* A loop jump must stay in the enclosing loop, outside a value closure. */
    if (at(p, "when")) {
      Parser scan = *p;
      int depth = 0, jump = 0;
      while (*scan.token) {
        if (take(&scan, "{")) {
          depth++;
          continue;
        }
        if (take(&scan, "}")) {
          if (--depth <= 0) {
            break;
          }
          continue;
        }
        if (depth == 1 && take(&scan, "->")) {
          if (at(&scan, "continue") || at(&scan, "break") || at(&scan, "return")) {
            jump = 1;
          }
          continue;
        }
        next(&scan);
      }
      if (jump) {
        next(p);
        Text target = fmt(p, "$branch%u", p->serial++);
        Text select = choice(p, 0, target);
        bind_name(p, &p->locals, n);
        p->locals->numeric = declared;
        p->locals->declared_type = declared_type;
        return fmt(p, "let %s:any;%s%s %s%s=%s;", target, select,
                   immutable ? "const" : "let", n, t, target);
      }
    }
    if (immutable && !annotated) {
      Text fields = layout_option(p, "modifier", LOCAL_MODIFIER);
      if (fields) {
        bind_name(p, &p->locals, n);
        p->locals->declared_type = "$KModifier";
        return fmt(p, "const %s={modifier:%s};", n, fields);
      }
    }
    /* Preserve source class methods that share names with collection APIs. */
    Text constructor = p->token;
    Numeric inferred = NON_NUMERIC;
    int suspended = declared_type && !strcmp(declared_type, "suspend");
    Text v = suspended && at(p, "{") ? named_lambda(p, SUSPEND_LAMBDA, NULL)
                                     : typed_expr(p, 0, &inferred);
    if (!annotated && !strncmp(v, "$extension_", 11)) {
      Text start = v + 11;
      Text open = strchr(start, '(');
      Name *result =
          open ? find_name(p->results, source_text(p->src->arena, start, open - start))
               : NULL;
      if (result && result->declared_type) {
        declared_type = result->declared_type;
      }
    }
    Text guard = "";
    if (take(p, "?:")) {
      Text temp = fmt(p, "$checked%u", p->serial++);
      Text early = statement(p);
      guard = fmt(p, "const %s=%s;if(%s===null){%s}", temp, v, temp, early);
      v = temp;
    }
    if (collection_expression(p->list_maps, v)) {
      bind_name(p, &p->list_maps, n);
    }
    Text element = element_type(p, v);
    bind_name(p, &p->locals, n);
    p->locals->element_type = element;
    p->locals->suspends = suspended;
    p->locals->numeric = annotated ? declared : inferred;
    if (collection_expression(p->color_expressions, v)) {
      declared_type = "$KColor";
    }
    if (!annotated && collection_expression(p->notification_builders, v)) {
      declared_type = "$KNotificationBuilder";
    }
    if (!annotated && char_expression(p, v)) {
      declared_type = "Char";
    }
    if (!annotated && whole_literal(v, '"')) {
      declared_type = "String";
    }
    if (!annotated && collection_expression(p->char_arrays, v)) {
      declared_type = "$KChars";
    }
    if (!annotated && collection_expression(p->intent_expressions, v)) {
      declared_type = "$KIntent";
    }
    if (!annotated &&
        !strncmp(v, "new $KJSONObject(", sizeof("new $KJSONObject(") - 1)) {
      declared_type = "$KJSONObject";
    }
    if (!annotated && !strncmp(v, "new $KByteArrayOutputStream(",
                               sizeof("new $KByteArrayOutputStream(") - 1)) {
      declared_type = "$KByteArrayOutputStream";
    }
    if (!annotated &&
        !strncmp(v, "$KAudioTrack.Builder(", sizeof("$KAudioTrack.Builder(") - 1)) {
      declared_type = "$KAudioTrack";
    }
    if (!annotated && (collection_expression(p->async_expressions, v) ||
                       !strncmp(v, "new $KDeferred(", sizeof("new $KDeferred(") - 1))) {
      declared_type = "$KDeferred";
    }
    if (!annotated && !strncmp(v, "new $KMutex(", 12)) {
      declared_type = "$KMutex";
    }
    if (collection_expression(p->map_flows, v) || map_flow_type(t)) {
      declared_type = "$KMapFlow";
    } else if (!annotated && !strncmp(v, "new $KStateFlow", 15)) {
      declared_type = "$KStateFlow";
    }
    if (!annotated && (collection_expression(p->list_expressions, v) ||
                       !strncmp(v, "$mappedList(", 12))) {
      declared_type = "List";
    }
    if (!annotated && set_receiver(p, v)) {
      declared_type = !strcmp(constructor, "mutableSetOf") ? "MutableSet" : "Set";
    }
    if (!annotated && !strncmp(v, "new RegExp(", 11)) {
      declared_type = "Regex";
    }
    if (!annotated &&
        (!strcmp(constructor, "mutableListOf") ||
         !strcmp(constructor, "arrayListOf")) &&
        collection_expression(p->list_expressions, v)) {
      declared_type = "MutableList";
    }
    if (!annotated && map_receiver(p, v)) {
      declared_type = "Map";
    }
    if (!annotated && !strncmp(v, "new $StringBuilder(", 19)) {
      declared_type = "StringBuilder";
    }
    if (!annotated &&
        (lookup(p->data_fields, constructor) ||
         (!strncmp(v, "new ", 4) && lookup(p->source_types, constructor)))) {
      declared_type = constructor;
    }
    if (!annotated && !declared_type) {
      declared_type = suspend_property_owner(p, v);
    }
    if (!annotated && !declared_type) {
      declared_type = property_value_type(p, v);
    }
    p->locals->declared_type = declared_type;
    p->locals->nullable = strstr(t, "|null") != NULL;
    return fmt(p, "%s%s %s%s=%s;", guard, immutable ? "const" : "let", n, t, v);
  }
  if (take(p, "for")) {
    return kotlin_for(p);
  }
  if (take(p, "when")) {
    return choice(p, 2, NULL);
  }
  if (at(p, "if") || at(p, "while")) {
    Text keyword = next(p);
    need(p, "(");
    Text test = expr(p, 0);
    need(p, ")");
    Text body = statement(p);
    take(p, ";");
    Text other = !strcmp(keyword, "if") && take(p, "else")
                     ? fmt(p, "else %s", statement(p))
                     : "";
    return fmt(p, "%s(%s)%s%s", keyword, test, body, other);
  }
  if (take(p, "do")) {
    Text b = statement(p);
    need(p, "while");
    need(p, "(");
    Text test = expr(p, 0);
    need(p, ")");
    return fmt(p, "do %s while(%s);", b, test);
  }
  if (at(p, "break") || at(p, "continue")) {
    Text jump = next(p);
    return take(p, "@") ? fmt(p, "%s %s;", jump, name(p)) : fmt(p, "%s;", jump);
  }
  if (take(p, "return")) {
    Text target = return_label(p);
    if (!target && p->in_use) {
      if (!p->function_exit) {
        p->function_exit = fmt(p, "$exit%u", p->serial++);
      }
      target = p->function_exit;
    }
    int unit = p->newline || at(p, "}") || at(p, ";");
    if (target) {
      return fmt(p, "throw {$returnTo:%s,value:%s};", target,
                 unit ? "undefined" : expr(p, 0));
    }
    return unit ? "return;" : fmt(p, "return %s;", expr(p, 0));
  }
  Name *field = find_name(p->locals, p->token);
  if (field && field->pending_init != 2) {
    field = NULL;
  }
  if (p->init_depth && p->depth == p->init_depth && !find_name(p->locals, p->token)) {
    Parser look = *p;
    if (take(&look, "this")) {
      take(&look, ".");
    }
    Text key = next(&look);
    if (at(&look, "=")) {
      field = find_name(p->fields, key);
    }
  }
  Text result = expr(p, 0);
  if (field) {
    field->pending_init = 0;
  }
  return fmt(p, "%s;", result);
}

static Text statement(Parser *p) {
  enter(p);
  Text s = stmt(p);
  p->depth--;
  return s;
}

static Text function(Parser *p, FunctionKind method) {
  Name *outer_targets = p->return_targets;
  p->return_targets = NULL;
  Text outer_exit = p->function_exit;
  int outer_use = p->in_use;
  p->function_exit = NULL;
  p->in_use = 0;
  int synchronized_method = p->monitor_annotation;
  p->monitor_annotation = 0;
  if (synchronized_method && (method != METHOD || p->suspend_modifier)) {
    source_error(p->src, p->start,
                 "expected non-suspending synchronized member function");
  }
  int suspend = p->suspend_modifier || (method == TOP_FUNCTION && background_waits(*p));
  int outer_suspend = p->in_suspend;
  p->suspend_modifier = 0;
  p->in_suspend = suspend;
  int render = p->compose_annotation, outer_render = p->rendering;
  int hidden = p->hidden_function;
  p->hidden_function = p->compose_annotation = 0;
  p->rendering = render;
  if (render && method != TOP_FUNCTION) {
    source_error(p->src, p->start, "unsupported composable method");
  }
  int extension_function = 0, scope_method = 0;
  Text outer_extension_label = p->extension_label;
  int outer_receiver = p->receiver;
  Numeric outer_kind = p->receiver_kind;
  Name *saved = p->locals;
  Text outer_reified = p->reified;
  p->reified = NULL;
  Name *extension_entry = NULL;
  Text slots = "";
  Text generic = parameters(p);
  Text n = method == ANONYMOUS_FUNCTION ? "" : name(p), args = "";
  if (suspend && method == TOP_FUNCTION && !at(p, ".")) {
    bind_name(p, &p->suspending, n);
  }
  if (render) {
    p->compose_used = 1;
    args = "$scope:any";
    bind_name(p, &p->composables, n);
    if (p->reified || at(p, ".")) {
      source_error(p->src, p->start, "unsupported composable receiver or reification");
    }
  }
  if (p->reified) {
    bind_name(p, &p->reified_functions, n);
    args = "$check:(v:any)=>boolean";
  }
  int list_receiver = 0;
  if (!strcmp(n, "List") && take(p, "<")) {
    type(p);
    need(p, ">");
    list_receiver = 1;
  }
  if (take(p, ".")) {
    p->receiver_kind = numeric_type(n);
    args = fmt(p, "$receiver:any");
    while (letter(*p->token)) {
      Parser path = *p;
      Text part = next(&path);
      if (!take(&path, ".")) {
        break;
      }
      *p = path;
      n = fmt(p, "%s.%s", n, part);
      p->receiver_kind = NON_NUMERIC;
    }
    bind_extension_members(p, n);
    Text extension_owner = find_name(p->locals, "$extensionOwner")->declared_type;
    scope_method = method == METHOD &&
                   coroutine_symbol(p, n, lookup(p->type_imports, n), "CoroutineScope");
    extension_function = 1;
    p->extension_label = p->token;
    n = name(p);
    if (!scope_method) {
      bind_name(p, &p->extensions, n);
      extension_entry = p->extensions;
      p->extensions->declared_type = extension_owner;
      p->extensions->suspends = suspend;
    }
    p->receiver = 1;
    if (list_receiver) {
      bind_name(p, &p->locals, "size");
      p->locals->numeric = INTEGER;
      p->locals->access = "$receiver.length";
    }
  }
  Text callbacks = callback_slots(*p), parameter_names = "";
  need(p, "(");
  unsigned arity = 0;
  while (!take(p, ")")) {
    arity++;
    annotations(p);
    int rest = take(p, "vararg");
    if (!take(p, "noinline")) {
      take(p, "crossinline");
    }
    Text arg = name(p), parameter = arg;
    bind_name(p, &p->locals, arg);
    /* Kotlin permits JavaScript keywords in parameter position. A member
     * with the same spelling (for example File.delete) retains its name. */
    if (!strcmp(arg, "delete") || !strcmp(arg, "default") || !strcmp(arg, "function") ||
        !strcmp(arg, "debugger") || !strcmp(arg, "yield") || !strcmp(arg, "typeof") ||
        !strcmp(arg, "instanceof")) {
      arg = fmt(p, "$%s", arg);
      p->locals->access = arg;
    }
    Text t;
    if (method == ANONYMOUS_FUNCTION && !at(p, ":")) {
      t = "any";
    } else {
      need(p, ":");
      annotations(p);
      if (p->compose_annotation) {
        int receiver = layout_symbol(p, p->token, "FlowRowScope")  ? 5
                       : layout_symbol(p, p->token, "BoxScope")    ? 4
                       : layout_symbol(p, p->token, "ColumnScope") ? 2
                       : layout_symbol(p, p->token, "RowScope")    ? 3
                                                                   : 0;
        if (receiver) {
          next(p);
          need(p, ".");
        }
        if (!render || rest || !at(p, "(")) {
          source_error(p->src, p->start, "unsupported composable function parameter");
        }
        p->compose_annotation = 0;
        p->locals->content = receiver ? receiver : 1;
      }
      if (!rest) {
        p->locals->numeric = numeric_type(p->token);
        p->locals->suspends = at(p, "suspend");
        p->locals->declared_type = p->token;
      }
      Parser item = *p;
      int numbers = !rest && take(&item, "List") && take(&item, "<") &&
                    numeric_type(item.token) != NON_NUMERIC;
      t = type_with_result(p, &p->locals->callback_result);
      size_t length = strlen(t);
      if (numbers) {
        p->locals->element_type = item.token;
      } else if (length > 2 && !strcmp(t + length - 2, "[]")) {
        p->locals->element_type = source_text(p->src->arena, t, length - 2);
      }
      if (map_flow_type(t)) {
        p->locals->declared_type = "$KMapFlow";
      }
      p->locals->nullable = strstr(t, "|null") != NULL;
      if (p->locals->content) {
        if (*t != '(' || !strstr(t, ")=>")) {
          source_error(p->src, p->start, "expected composable function type");
        }
        t = fmt(p, "($scope:any%s%s%s", p->locals->content > 1 ? ",$layout:any" : "",
                t[1] == ')' ? "" : ",", t + 1);
      }
    }
    if (rest) {
      arg = fmt(p, "...%s", arg);
      t = fmt(p, "%s[]", t);
    }
    Text def = take(p, "=") ? fmt(p, "=%s", expr(p, 0)) : "";
    if (extension_entry) {
      extension_entry->variadic |= rest;
      if (!rest && !*def) {
        extension_entry->required_args = arity;
      }
    }
    parameter_names = fmt(p, "%s%s,", parameter_names, parameter);
    if (render) {
      slots = fmt(p, "%s%s", slots,
                  p->locals->content == 5   ? "F"
                  : p->locals->content == 4 ? "B"
                  : p->locals->content == 2 ? "C"
                  : p->locals->content == 3 ? "R"
                  : p->locals->content      ? "c"
                  : *def                    ? "d"
                                            : "v");
    }
    args = fmt(p, "%s%s%s:%s%s", args, *args ? "," : "", arg, t, def);
    if (!take(p, ",")) {
      need(p, ")");
      break;
    }
  }
  if (extension_entry) {
    extension_entry->fixed_args = arity;
    extension_entry->signature_known = 1;
  }
  if (!render && !extension_entry && method == TOP_FUNCTION && *parameter_names) {
    associate(p, &p->method_params, n, parameter_names);
  }
  if (render) {
    p->composables->slots = slots;
    p->composables->parameters = parameter_names;
  }
  int annotated = take(p, ":");
  Numeric declared = annotated ? numeric_type(p->token) : NON_NUMERIC;
  if (render) {
    p->composables->numeric = declared;
  }
  if (extension_entry) {
    extension_entry->numeric = declared;
  }
  Parser return_type = *p;
  Text nested_item = NULL;
  if (annotated && take(&return_type, "List") && take(&return_type, "<") &&
      (take(&return_type, "Set") || take(&return_type, "List")) &&
      take(&return_type, "<") && numeric_type(return_type.token)) {
    nested_item = fmt(p, "$items:%s", return_type.token);
  }
  Text ret = annotated ? fmt(p, ":%s", type(p)) : "";
  generic = constraints(p, generic);
  Numeric inferred = NON_NUMERIC;
  Text value = take(p, "=") ? typed_expr(p, 0, &inferred) : NULL;
  int returns_map = value && map_receiver(p, value);
  Text body = value ? fmt(p, "{return %s;}", value) : block(p);
  if (synchronized_method) {
    p->monitor_used = 1;
    body = fmt(p, "{$enter(this);try%sfinally{$exit();}}", body);
  }
  if (method == METHOD) {
    if (returns_map && p->class_label) {
      bind_name(p, &p->properties, fmt(p, "%s.%s", p->class_label, n));
      p->properties->declared_type =
          strstr(value, ".mapNotNull(") ? "$KMap<any,any[]>" : "$KMap<any,any>";
    }
    p->method_arity = arity;
    if (p->collecting && !scope_method) {
      class_method(p, n, annotated ? declared : inferred);
    }
    bind_name(p, &p->fields, n);
    p->fields->numeric = annotated ? declared : inferred;
    p->fields->suspends = suspend;
    if (scope_method) {
      p->fields->access = fmt(p, "this.$extension_%s", n);
    }
    p->fields->slots = callbacks;
  }
  if (method == TOP_FUNCTION || method == LOCAL_FUNCTION) {
    bind_name(p, &p->results, n);
    p->results->slots = callbacks;
    p->results->element_type = nested_item;
    p->results->numeric = annotated ? declared : inferred;
    if (annotated) {
      p->results->declared_type = ret + 1;
    } else if (returns_map) {
      p->results->declared_type = "$KMap<any,any>";
    }
  }
  if (render) {
    body = fmt(
        p,
        "{const $previous=$current;$current=$scope;try%sfinally{$current=$previous;}}",
        body);
  }
  if (p->function_exit) {
    body = fmt(p,
               "{const %s={};try%s catch($jump:any){if($jump.$returnTo===%s)return "
               "$jump.value;throw $jump;}%s}",
               p->function_exit, body, p->function_exit,
               annotated && strcmp(ret, ":void") ? "throw new Error('Missing return');"
                                                 : "");
  }
  p->function_exit = outer_exit;
  p->in_use = outer_use;
  p->return_targets = outer_targets;
  p->rendering = outer_render;
  p->in_suspend = outer_suspend;
  p->locals = saved;
  p->reified = outer_reified;
  p->extension_label = outer_extension_label;
  p->receiver = outer_receiver;
  p->receiver_kind = outer_kind;
  if (extension_function) {
    n = fmt(p, "$extension_%s", n);
  }
  if (method == LOCAL_FUNCTION) {
    bind_name(p, &p->locals, n);
    if (suspend) {
      p->locals->suspends = 1;
      return fmt(p, "const %s=(function*%s(%s%s):Generator<any,any,any>%s)%s;", n,
                 generic, p->class_label ? (*args ? "this:any," : "this:any") : "",
                 args, body, p->class_label ? ".bind(this)" : "");
    }
    return fmt(p, "const %s=%s(%s)%s=>%s;", n, generic, args, ret, body);
  }
  if (method == ANONYMOUS_FUNCTION) {
    return fmt(p, "((%s)%s=>%s)", args, ret, body);
  }
  if (!extension_function && (method == METHOD || method == TOP_FUNCTION)) {
    Text key = method == METHOD ? fmt(p, "%s.%s", p->class_label, n) : n;
    bind_name(p, &p->function_keys, key);
    if (callable_collision(p, key)) {
      n = fmt(p, "$call_%s", n);
    }
  }
  if (suspend) {
    return fmt(p, "%s%s%s(%s):Generator<any,any,any>%s",
               method == METHOD ? "*" : "function* ", n, generic, args, body);
  }
  if (p->filter_input && method == METHOD && !strcmp(n, "read") && arity == 3) {
    n = "readBlock";
  }
  int main = method == TOP_FUNCTION && !strcmp(n, "main");
  p->has_main |= main;
  return fmt(p, "%s%s(%s)%s%s",
             method == METHOD                ? ""
             : (main || (render && !hidden)) ? "export function "
                                             : "function ",
             fmt(p, "%s%s", n, generic), args, ret, body);
}

#include "room_dao.h"
#include "classes.h"

#include "package.h"

static Text kotlin_body(Parser *p) {
  int hidden = 0;
  p->package_name = "";
  next(p);
  Text body = "";
  while (*p->token) {
    annotations(p);
    if (!*p->token) {
      break;
    }
    if (take(p, "inline") || take(p, "actual") || take(p, "open") || take(p, "const") ||
        take(p, "tailrec")) {
      continue;
    }
    if (take(p, "private")) {
      hidden = 1;
      continue;
    }
    if (take(p, ";") || take(p, "public") || take(p, "internal")) {
      continue;
    }
    if (take(p, "package")) {
      p->package_name = name(p);
      while (take(p, ".")) {
        p->package_name = fmt(p, "%s.%s", p->package_name, name(p));
      }
      continue;
    }
    if (take(p, "import")) {
      Parser look = *p;
      int uri = take(&look, "java") && take(&look, ".") && take(&look, "net") &&
                take(&look, ".") && take(&look, "URI") && !at(&look, ".");
      look = *p;
      int random = take(&look, "kotlin") && take(&look, ".") && take(&look, "random") &&
                   take(&look, ".") && take(&look, "Random") && !at(&look, ".");
      Text symbol = name(p), path = symbol;
      while (take(p, ".")) {
        symbol = take(p, "*") ? "*" : name(p);
        path = fmt(p, "%s.%s", path, symbol);
      }
      Text alias = take(p, "as") ? name(p) : NULL;
      if (!strcmp(symbol, "*")) {
        bind_name(p, &p->wildcards, source_text(p->src->arena, path, strlen(path) - 1));
      }
      if (!strcmp(path, "androidx.activity.compose.*")) {
        p->activity_star = 1;
      }
      if (!strcmp(path, "java.time.*")) {
        p->time_star = 1;
      }
      if (!strcmp(path, "androidx.room.*")) {
        p->room_star = 1;
      }
      if (!strcmp(path, "androidx.compose.runtime.*")) {
        p->compose_star = 1;
      }
      if (!strcmp(path, "androidx.compose.runtime.saveable.*")) {
        p->saveable_star = 1;
      }
      if (!strcmp(path, "androidx.compose.foundation.layout.*")) {
        p->layout_star = 1;
      }
      if (!strcmp(path, "kotlinx.coroutines.*")) {
        p->coroutine_star = 1;
      }
      if (!strcmp(path, "androidx.compose.foundation.lazy.*")) {
        p->lazy_star = 1;
      }
      if (!strcmp(path, "androidx.compose.material3.*")) {
        p->material_star = 1;
      }
      associate(p, &p->type_imports, alias ? alias : symbol, path);
      if (random) {
        p->random_import = alias ? alias : symbol;
      } else if (uri) {
        p->uri_import = alias ? alias : symbol;
      } else if (alias) {
        associate(p, &p->imports, alias, symbol);
      }
      continue;
    }
    if (take(p, "suspend")) {
      p->suspend_modifier = 1;
      if (!at(p, "fun")) {
        source_error(p->src, p->start, "expected suspend function");
      }
    }
    Parser probe = *p;
    if (at(&probe, "data") || at(&probe, "enum") || at(&probe, "annotation")) {
      next(&probe);
    }
    if (take(&probe, "class") || take(&probe, "interface") || take(&probe, "object")) {
      Text simple = probe.token;
      Text full = *p->package_name ? fmt(p, "%s.%s", p->package_name, simple) : simple;
      associate(p, &p->source_types, simple, full);
      associate(p, &p->source_types, full, full);
    }
    if (p->file_id) {
      package_declaration(p, hidden);
    }
    if (p->compose_annotation && !at(p, "fun")) {
      source_error(p->src, p->start, "expected composable function");
    }
    p->hidden_function = hidden && at(p, "fun");
    hidden = 0;
    Text decl;
    if (take(p, "annotation")) {
      need(p, "class");
      bind_name(p, &p->annotations, name(p));
      continue;
    }
    if (take(p, "typealias")) {
      Text alias = name(p);
      need(p, "=");
      decl = fmt(p, "type %s=%s;", alias, type(p));
    } else if (take(p, "interface")) {
      decl = p->room_dao ? room_dao(p) : interface_decl(p);
      p->room_dao = 0;
    } else if (take(p, "enum")) {
      need(p, "class");
      decl = klass(p, 0, 1, 0);
    } else if (take(p, "object")) {
      decl = klass(p, 0, 0, 1);
    } else if (take(p, "fun")) {
      decl = function(p, TOP_FUNCTION);
    } else if (at(p, "val") || at(p, "var")) {
      Name *before = p->locals;
      decl = statement(p);
      if (p->locals && p->locals != before) {
        bind_name(p, &p->property_keys, p->locals->name);
      }
    } else {
      int data = take(p, "data");
      need(p, "class");
      decl = p->room_tables ? room_database(p) : klass(p, data, 0, 0);
    }
    body = fmt(p, "%s%s\n", body, decl);
  }
  return body;
}

static Node *kotlin_tree(Parser *p, Text body) {
  Source *source = p->src;
  /* A class token alone must not import the Android broadcasts provider. */
  if (p->android_context && !p->shortcut_used) {
    for (struct ClassLiteral *item = p->literals; item; item = item->next) {
      if (!strcmp(item->type, "android.content.pm.ShortcutManager")) {
        android_context_type(p, item->type);
        break;
      }
    }
  }
  for (Binding *image = p->images; image; image = image->next) {
    body = fmt(p, "import %s from \"%s\";\n%s", image->name,
               relative_image(p, image->value), body);
  }
  if (p->material_used) {
    body = fmt(p,
               "import {emitMaterial as $material,materialValue as "
               "$materialValue,materialColor as $materialColor} "
               "from 'ziran/ui/composition';\n%s",
               body);
  }
  if (p->field_used) {
    body = fmt(
        p,
        "import {emitOutlinedField as $outlinedField} from 'ziran/ui/composition';\n%s",
        body);
  }
  if (p->button_used) {
    body =
        fmt(p, "import {emitButton as $button} from 'ziran/ui/composition';\n%s", body);
  }
  if (p->android_activities && p->activity_entry && !p->has_main) {
    p->lifecycle_used = p->state_flow_used = 1;
    body = fmt(p, "%s%s", android_activity_window, body);
  }
  if (p->flow_collect_used) {
    body = fmt(p, "%s%s", flow_collect_support, body);
  }
  if (p->lifecycle_used) {
    body = fmt(p, "%s%s", lifecycle_support, body);
  }
  if (p->content_access_used) {
    body = fmt(p, "%s%s", content_access_support, body);
  }
  if (p->zip_used) {
    body = fmt(p, "%s%s", kotlin_zip_support, body);
  }
  if (p->picker_used) {
    body = fmt(p, "%s%s", picker_support, body);
  }
  if (p->activity_result_used) {
    body = fmt(p, "%s%s%s", activity_result_support,
               p->activity_launcher_used ? activity_launcher_support : "", body);
  }
  if (p->permission_used) {
    body = fmt(p, "%s%s", permission_support, body);
  }
  if (p->resume_used) {
    body = fmt(
        p,
        "import {observeResume as $observeResume} from 'ziran/ui/composition';\nimport "
        "{windowState as $windowState,onWindowState as $onWindowState} from "
        "'ziran/react/window-state';\n%s",
        body);
  }
  if (p->scroll_used) {
    body = fmt(p, "import {scrollTo as $scrollTo} from 'ziran/scroll';\n%s", body);
  }
  if (p->flow_used) {
    body = fmt(p, "import {emitFlowRow as $flowRow} from 'ziran/ui/composition';\n%s",
               body);
  }
  if (p->box_used) {
    body = fmt(p, "import {emitBox as $box} from 'ziran/ui/composition';\n%s", body);
  }
  if (p->dialog_used) {
    body =
        fmt(p, "import {emitAlertDialog as $dialog} from 'ziran/ui/composition';\n%s",
            body);
  }
  if (p->compose_used) {
    body = fmt(p, "%s%s", compose_support, body);
  }
  if (p->literals) {
    body = fmt(p, "%s%s", class_descriptors(p), body);
  }
  if (p->https_used) {
    body = fmt(p, "%s%s%s", kotlin_https_support,
               p->https_used & 2 ? kotlin_tls_support : kotlin_system_tls, body);
  }
  if (p->uuid_used) {
    body = fmt(p, "%s%s", uuid_support, body);
    if (p->uuid_used & 2) {
      body = fmt(
          p,
          "import {randomId as $kRandomId} from 'ziran';function $kRandomUUID(){const "
          "h=$kRandomId();const "
          "variant='89ab'.charAt('0123456789abcdef'.indexOf(h.charAt(16))&3);return "
          "h.slice(0,8)+'-'+h.slice(8,12)+'-4'+h.slice(13,16)+'-'+variant+h.slice(17,"
          "20)+'-'+h.slice(20);}\n%s",
          body);
    }
  }
  if (p->health_used) {
    body = fmt(p, "%s%s", health_support, body);
  }
  if (p->android_view_used) {
    body = fmt(p, "%s%s", android_view_support, body);
  }
  if (p->camera_used) {
    body = fmt(p, "%s%s", android_camera_support, body);
  }
  if (p->barcode_used) {
    body = fmt(p, "%s%s", android_barcode_support, body);
  }
  if (p->digest_used) {
    body = fmt(p,
               "import {digestSha256 as $kSha256} from 'ziran/crypto/sha256';\n"
               "class $KMessageDigest{\n"
               "static getInstance(name:string):$KMessageDigest{"
               "const n=name.toUpperCase();if(n!=='SHA-256'&&n!=='SHA256')"
               "throw {$exception:'NoSuchAlgorithmException',message:name};"
               "return new $KMessageDigest();}\n"
               "digest(input:number[]):number[]{"
               "const bytes=$kSha256(input.map((v:number)=>v&255));"
               "if(bytes===undefined)throw {$exception:'ProviderException'};"
               "return bytes.map((v:number)=>(v<<24)>>24);}}\n%s",
               body);
  }
  if (p->files_used) {
    p->bytes_used = 1;
  }
  if (p->bytes_used) {
    p->utf8_used = p->sequence_used = 1;
  }
  if (p->utf8_used) {
    body = fmt(p, "%s%s", utf8_support, body);
  }
  if (p->sensors_used) {
    body = fmt(p, "%s%s", android_sensor_support, body);
  }
  if (p->media_used) {
    body = fmt(p, "%s%s", android_player_support, body);
  }
  if (p->power_used) {
    body = fmt(p, "%s%s", android_power_support, body);
  }
  if (p->shortcut_used) {
    body = fmt(p, "%s%s", android_shortcut_support, body);
  }
  if (p->notification_used) {
    body = fmt(p, "%s%s", android_notification_support, body);
  }
  if (p->background_used) {
    body = android_background_support(p, body);
  }
  if (p->alarm_used) {
    body = fmt(p, "%s%s", android_alarm_support, body);
  }
  if (p->android_services) {
    body = fmt(p, "%s%s", android_service_support(p), body);
  }
  if (p->android_receivers) {
    body = fmt(p, "%s%s", android_receiver_support(p), body);
  }
  if (p->android_activities) {
    body = fmt(p, "%s%s", android_activity_support(p), body);
  }
  if (p->android_receivers || p->android_services || p->android_activities) {
    body = fmt(p, "%s%s", android_application_support(p), body);
  }
  if (p->location_used) {
    body = fmt(p, "%s%s", location_support, body);
  }
  if (p->android_context) {
    body = fmt(
        p, "%s%s%s%s%s%s%s%s%s%s", android_context_support,
        p->camera_used ? camera_context_members : "",
        fmt(p, "%s%s", p->gatt_used ? android_gatt_members : "",
            (p->location_used || p->pcm_used || p->gatt_used || p->alarm_used)
                ? fmt(p,
                      "getSystemService(type:any):any{%s%s%s%s%s%s%s%s%sthrow "
                      "{$exception:'UnsupportedOperationException',message:type."
                      "name};}",
                      p->location_used
                          ? "if(type.name==='android.location.LocationManager')"
                            "return $locationQuery('available')?$locationManager:null;"
                          : "",
                      p->background_used & BG_JOB ? "if(type.name==='android.app.job."
                                                    "JobScheduler')return $jobsHost();"
                                                  : "",
                      p->sensors_used ? "if(type.name==='android.hardware."
                                        "SensorManager')return $kSensors;"
                                      : "",
                      p->power_used ? "if(type.name==='android.os.PowerManager')return "
                                      "$kPower;if(type.name==='android.os.Vibrator')"
                                      "return $kVibrator;"
                                    : "",
                      p->shortcut_used ? "if(type.name==='android.content.pm."
                                         "ShortcutManager')return "
                                         "$kAlarmRequest({op:'shortcutManager'}).value?"
                                         "$kShortcuts:null;"
                                       : "",
                      p->notification_used
                          ? "if(type.name==='android.app.NotificationManager')return "
                            "$kNotifications;"
                          : "",
                      p->alarm_used
                          ? "if(type.name==='android.app.AlarmManager')return $kAlarms;"
                          : "",
                      p->pcm_used ? "if(type.name==='android.media.AudioManager')"
                                    "return $kAudioManager;"
                                  : "",
                      p->gatt_used ? "if(type.name==='android.bluetooth."
                                     "BluetoothManager')return $kBluetooth;"
                                   : "")
                : ""),
        fmt(p, "%s%s",
            p->content_access_used ? "get contentResolver(){return $kResolver;}" : "",
            p->files_used ? "get noBackupFilesDir(){return new $KFile(null,'');}" : ""),
        fmt(p, "%s%s",
            p->activity_result_used ? "startActivity(intent:$KIntent){$activityCall({"
                                      "op:'start',intent:$activityIntent(intent)});}"
                                    : "",
            p->broadcast_used ? "sendBroadcast(intent:$KIntent){$kSend(intent);}" : ""),
        p->android_services
            ? fmt(p, "%s%s", android_service_members, android_context_members)
            : android_context_members,
        p->files_used ? private_files_support : "",
        p->broadcast_used ? android_broadcast_support : "",
        p->gatt_used
            ? fmt(p, "%s%s%s%s", android_gatt_support,
                  p->ble_used ? "get bluetoothLeScanner():any{return $kLeScanner();}\n"
                              : "",
                  android_gatt_methods, p->ble_used ? android_ble_support : "")
            : "",
        p->pcm_used ? fmt(p, "%s%s", android_pcm_support, body) : body);
  }
  if (p->bytes_used) {
    body = fmt(p, "%s%s", kotlin_byte_support, body);
  }
  if (p->intent_used) {
    Text cases = "";
    for (Binding *b = p->intent_data_classes; b; b = b->next) {
      cases = fmt(p, "%s%s", cases, b->value);
    }
    body = fmt(p,
               "function $kIntentData(name:string,v:any,decode:boolean=true):any{%s "
               "throw {$exception:'IllegalArgumentException',message:'Invalid "
               "serializable extra'};}\n%s%s",
               cases, android_intent_support, body);
    p->android_uri = 1;
  }
  if (p->datastore_used) {
    body = fmt(p, "%s%s", datastore_support, body);
  }
  if (p->room_open) {
    body =
        fmt(p, "import {openAt as $roomOpenAt} from 'ziran/sqlite/sqlite';\n%s", body);
  }
  if (p->monitor_used) {
    body = fmt(p, "%s\n%s", jvm_monitors, body);
  }
  if (p->zoned_time) {
    body = fmt(p, "%s\n%s", kotlin_zoned_time_support, body);
  }
  if (p->calendar) {
    body = fmt(p, "%s\n%s", jvm_calendar_source(p->src, p->compiler_root), body);
  }
  if (p->android_uri) {
    body = fmt(p, "%s%s", android_uri_support, body);
  }
  if (p->uri || p->android_uri) {
    body = fmt(p, "%s%s", uri_support(p), body);
  }
  if (p->calendar || p->uri || p->android_uri) {
    body = fmt(p, "%s%s", jvm_jdk_profile(), body);
  }
  if (p->exception_types & 4) {
    body =
        fmt(p, "type IOException={$exception:string,message:string|null};\n%s", body);
  }
  if (p->exception_types & 8) {
    body = fmt(p, "type SecurityException={$exception:string,message:string|null};\n%s",
               body);
  }
  if (p->exception_types & 1) {
    body = fmt(
        p, "type IllegalArgumentException={$exception:string,message:string|null};\n%s",
        body);
  }
  if (p->exception_types & 2) {
    body = fmt(
        p, "type IllegalStateException={$exception:string,message:string|null};\n%s",
        body);
  }
  if (p->list_state_used) {
    body =
        fmt(p, "import {scrollList as $scrollList} from 'ziran/ui/composition';\n%s%s",
            list_state_support, body);
  }
  if (p->snackbar_used) {
    body = fmt(p, "%s%s", snackbar_support, body);
  }
  if (p->effect_used) {
    body = fmt(p, "%s%s", effect_support, body);
  }
  if (p->mutex_used) {
    body = fmt(p, "%s%s", mutex_support, body);
  }
  if (p->health_used || p->jobs_used || p->pcm_used || p->gatt_used ||
      p->sensors_used || p->activity_launcher_used) {
    if (p->blocking_used) {
      body = fmt(p, "%s%s", blocking_support, body);
    } else {
      body =
          fmt(p, "import {schedule as $kSchedule} from 'ziran/process/schedule';\n%s",
              body);
    }
  }
  if (p->jobs_used) {
    body = fmt(p, "%s%s", job_support, body);
  }
  if (p->coroutine_used || p->jobs_used) {
    body = fmt(p, "%s%s", coroutine_support, body);
  }
  if (p->serializable_used) {
    body =
        fmt(p, "interface $KSerializable{readonly $serializable:boolean;}\n%s", body);
  }
  if (p->use_used && !lookup(p->interfaces, "AutoCloseable")) {
    body = fmt(p, "interface AutoCloseable{close():void;}\n%s", body);
  }
  if (p->use_used) {
    body = fmt(p, "%s%s", use_support, body);
  }
  if (p->result) {
    body = fmt(p, "%s%s", result_support, body);
  }
  if (p->json_used) {
    body = fmt(p, "%s%s", android_json_support, body);
  }
  if (p->sequence_used) {
    body = fmt(p, "%s%s", sequence_support, body);
  }
  if (p->builder_used) {
    body = fmt(p, "%s%s", builder_support, body);
  }
  if (p->random_used) {
    body = fmt(p, "%s%s", kotlin_random_support, body);
  }
  if (p->state_flow_used) {
    body = fmt(p, "%s%s", state_flow_support, body);
  }
  if (p->list_init || p->sequence_used || p->equality_used || p->pair || p->map_used ||
      p->state_flow_used) {
    body = fmt(
        p, "%s%s%s%s", equality_support,
        p->calendar
            ? "if(a instanceof $Calendar)return b instanceof $Calendar&&a.equals(b);"
            : "",
        equality_arrays, body);
  }
  if (p->pair) {
    body = fmt(
        p,
        "class $Pair<A,B>{readonly first:A;readonly second:B;constructor(a:A,b:B){"
        "this.first=a;this.second=b;}component1(){return this.first;}"
        "component2(){return this.second;}"
        "$kotlinEquals(other:any):boolean{return other instanceof $Pair&&"
        "$kEquals(this.first,other.first)&&$kEquals(this.second,other.second);}}\n%s",
        body);
  }
  if (p->map_used) {
    body = fmt(p, "%s%s", map_support, body);
  }
  if (p->exception_types & 16) {
    body = fmt(
        p, "type NoSuchElementException={$exception:string,message:string|null};\n%s",
        body);
  }
  if (p->group_by) {
    /* Map iteration preserves first key appearance. Each selector runs once,
     * even when several items share a bucket. */
    body = fmt(p,
               "function $groupBy(xs:any,keyOf:any):$KMap<any,any[]>{"
               "const groups=new $KMap<any,any[]>([],false);for(const item of xs){"
               "const key=keyOf(item);let bucket=groups.get(key);"
               "if(bucket===null){bucket=$kList([]);groups.put(key,bucket);}"
               "bucket.push(item);}return groups;}\n%s",
               body);
  }
  if (p->count_matching) {
    body = fmt(p,
               "function $countMatching(xs:any,pred:(v:any)=>boolean):number{"
               "let result=0;for(let i=0;i<xs.length;i++){if(pred(xs[i]))result++;}"
               "return result;}\n%s",
               body);
  }
  if (p->local_delegates) {
    body = fmt(p, "%s%s", delegate_classes(p), body);
  }
  if (p->decimal) {
    body = fmt(p, "%s%s", decimal_parser(p), body);
  }
  /* The JDK character table uses bit 8 for letters or decimal digits,
   * and bit 2 for decimal digits alone. */
  if (p->number_format) {
    body = fmt(p, "%s%s", number_format_support, body);
  }
  if (p->char_predicate & 1) {
    body = fmt(p, "%s%s", character_predicate(p, "isLetterOrDigit", 256), body);
  }
  if (p->char_predicate & 4) {
    /* Decimal digits form consecutive runs from zero through nine. */
    body =
        fmt(p,
            "function $digitOrNull(c:string):number|null{if(!$isDigit(c))return null;"
            "let "
            "u=c.charCodeAt(0),start=u;while(start>0&&$isDigit(String.fromCharCode("
            "start-1)))--start;"
            "return (u-start)%%10;}function $digitToInt(c:string):number{const "
            "n=$digitOrNull(c);"
            "if(n===null)throw {$exception:'IllegalArgumentException',message:'Char "
            "'+c+' is not a decimal digit'};"
            "return n;}\n%s",
            body);
  }
  if (p->char_predicate & 2) {
    body = fmt(p, "%s%s", character_predicate(p, "isDigit", 4), body);
  }
  Text text = fmt(
      p, "import { print as $println } from \"ziran\";\n"
      "function $kString(x:any):string{"
      "if(!Array.isArray(x)||x.$kotlinList!==true)return String(x);"
      "let result='[';for(let i=0;i<x.length;i++){if(i)result+=', ';"
      "result+=x[i]===x?'(this Collection)':$kString(x[i]);}return result+']';}\n"
      "function $kPrintln(x:any=''){"
      "$println(Array.isArray(x)&&x.$kotlinList===true?$kString(x):x);}\n"
      "%s%s%s%s%s%s%s%s",
      p->list_init
          ? "function "
            "$listInit<T>(size:number,init:(index:number)=>T,array:boolean=false):T[]{"
            "if(size<0)throw "
            "{$exception:array?'NegativeArraySizeException':'IllegalArgumentException',"
            "message:array?String(size):'Negative size'};"
            "const items:T[]=[];for(let "
            "i=0;i<size;i++)items.push(init(i));return array?items:$kList(items);}\n"
          : "",
      p->coerce ? "function $coerceIn(x:number,lo:number,hi:number):number{"
                  "if(lo>hi)throw "
                  "{$exception:'IllegalArgumentException',message:'Empty range'};"
                  "return x<lo?lo:x>hi?hi:x;}\n"
                : "",
      p->narrow ? "function $toInt(x:number):number{if(x!==x)return 0;"
                  "return x>2147483647?2147483647:x< "
                  "-2147483648?-2147483648:Math.trunc(x)+0;}\n"
                : "",
      p->substring ? "function "
                     "$substring(x:string,after:boolean,delimiter:string,missing:"
                     "string=x):string{"
                     "const i=x.indexOf(delimiter);if(i<0)return missing;"
                     "return after?x.slice(i+delimiter.length):x.slice(0,i);}\n"
                   : "",
      p->division
          ? "function $idiv(a:number,b:number,narrow:boolean){"
            "if(b===0)throw {$exception:'ArithmeticException',message:'/ by zero'};"
            "if(narrow && a===-2147483648 && b===-1)return -2147483648;"
            "return Math.trunc(a/b)+0;}\n"
          : "",
      p->ranges
          ? "function $kotlinRange(a:number,b:number,mode:number){const "
            "r:number[]=[];if(mode===2)b--;if(mode<0){for(let "
            "i=a;i>=b;i--)r.push(i);}else{for(let i=a;i<=b;i++)r.push(i);}return r;}\n"
          : "",
      p->sum ? "function $sum(a:number[]){let total=0;for(const v of a) "
               "total+=v;return total;}\n"
             : "",
      body);
  Source *normalized = source_alloc(source->arena, sizeof *normalized);
  *normalized = (Source){source->path, text, strlen(text), source->arena};
  return source_parse(normalized, 0);
}

Node *kotlin_parse(Frontend *frontend, Source *source) {
  Parser state = {.src = source, .collecting = 1};
  Text body = kotlin_body(&state);
  /* Resolve calls to later functions with the same declaration facts used
   * for a package. Recheck composition and suspension scopes on this pass. */
  if (state.composables || state.compose_used || state.getters || state.suspending ||
      state.extension_getters || state.extensions || state.data_fields ||
      state.properties || state.property_keys || state.check_any_members) {
    state = (Parser){.src = source,
                     .composables = state.composables,
                     .getters = state.getters,
                     .suspending = state.suspending,
                     .extensions = state.extensions,
                     .class_methods = state.class_methods,
                     .extension_getters = state.extension_getters,
                     .data_fields = state.data_fields,
                     .method_params = state.method_params,
                     .source_types = state.source_types,
                     .property_keys = state.property_keys,
                     .function_keys = state.function_keys,
                     .properties = state.properties};
    body = kotlin_body(&state);
  }
  state.activity_entry = frontend->modules && !frontend->modules->next;
  state.compiler_root = frontend->compiler_root;
  return kotlin_tree(&state, body);
}
