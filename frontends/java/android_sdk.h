/* SDK ConstantValue fields are Java compile-time constants, not host
 * calls. Keep their declared Java type for promotion, overloads and casts. */
#include "android_constants.h"

#include "jdk_constants.h"
#include "sdk_enums.h"
#include "descriptors.h"

typedef struct {
  const char *canonical, *binary;
  int modifiers;
} SdkType;

#include "android_types.h"
#include "android_java_types.h"
#include "jdk_types.h"

static const SdkType *sdk_type_info(const char *name) {
  /* A Java class can be missing or have different modifiers on the host JDK.
   * Resolve all java.* names against the selected platform, including nested types. */
  int android_java = java_profile() != JAVA_JDK && !strncmp(name, "java.", 5);
  int android = !strncmp(name, "android.", 8) || !strncmp(name, "dalvik.", 7) ||
                !strncmp(name, "org.apache.", 11) || !strncmp(name, "org.json.", 9) ||
                !strncmp(name, "org.xmlpull.", 12) ||
                !strncmp(name, "javax.microedition.", 19);
  const SdkType *types = android ? android_types : jdk_types;
  size_t lo = 0, hi = android ? sizeof android_types / sizeof *android_types
                              : sizeof jdk_types / sizeof *jdk_types;
  if (android_java) {
    types = android_java_types;
    hi = sizeof android_java_types / sizeof *android_java_types;
  }
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int order = strcmp(name, types[mid].canonical);
    if (!order) {
      return &types[mid];
    }
    if (order < 0) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }
  return NULL;
}

static const char *class_object(Java *j, const char *name);

/* A single name ordering keeps fields from both SDKs together for static
 * wildcard imports. Negative entries address the JDK table, starting at -1. */
typedef char SdkJdkCountMatches
    [sizeof jdk_constants / sizeof *jdk_constants == sdk_jdk_count ? 1 : -1];
static const size_t sdk_count = sizeof sdk_constants / sizeof *sdk_constants;

static const char *sdk_name(size_t index) {
  int32_t entry = sdk_constants[index];
  if (entry < 0) {
    return jdk_constants[-entry - 1];
  }
  size_t offset = (size_t)entry, width = sizeof android_constant_text[0];
  return android_constant_text[offset / width] + offset % width;
}

static size_t sdk_lower_bound(const char *name) {
  size_t low = 0, high = sdk_count;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (strcmp(sdk_name(middle), name) < 0) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  return low;
}

/* Return public ConstantValue fields with literals shared by Java and Kotlin. */
const char *java_sdk_constant(const char *key) {
  size_t index = sdk_lower_bound(key);
  if (index == sdk_count || strcmp(sdk_name(index), key)) {
    return NULL;
  }
  const char *record = sdk_name(index) + strlen(key) + 1;
  if (strcmp(record, "int") && strcmp(record, "boolean") && strcmp(record, "String")) {
    return NULL;
  }
  return record + strlen(record) + 1;
}

/* A binary lookup can see protected members without granting source access. */
static int sdk_public_type(const char *name) {
  const SdkType *type = sdk_type_info(name);
  return type && (type->modifiers & 1);
}

static int sdk_class(Java *j, const char *name) {
  if (sdk_public_type(name)) {
    return 1;
  }
  const char *prefix = format(j, "%s#", name);
  size_t index = sdk_lower_bound(prefix);
  return index < sdk_count && !strncmp(sdk_name(index), prefix, strlen(prefix));
}

static const char *sdk_field(Java *j, const char *owner, const char *field) {
  const char *key = format(j, "%s#%s", owner, field);
  size_t index = sdk_lower_bound(key);
  if (index == sdk_count || strcmp(sdk_name(index), key)) {
    return NULL;
  }
  const char *record = sdk_name(index) + strlen(key) + 1;
  /* Protected fields only participate in same-package lookup here. Never
   * expose them through a public type or an unrelated static import. */
  if (*record == '@') {
    if (!j->package || strcmp(j->package, record + 1)) {
      return NULL;
    }
    record += strlen(record) + 1;
  }
  return record;
}

/* Client Characteristic Configuration values are shared mutable arrays, so
 * they cannot go in the ConstantValue table. Their low byte is the mode. */
static const char *const gatt_modes[] = {"DISABLE_NOTIFICATION_VALUE",
                                         "ENABLE_NOTIFICATION_VALUE",
                                         "ENABLE_INDICATION_VALUE"};
static const char gatt_descriptor[] = "android.bluetooth.BluetoothGattDescriptor";
static const char bluetooth_adapter[] = "android.bluetooth.BluetoothAdapter";

static const char graphics_color[] = "android.graphics.Color";

static const struct {
  const char *name;
  int arity, shift;
} color_methods[] = {{"argb", 4, 0}, {"rgb", 3, 0},   {"alpha", 1, 24},
                     {"red", 1, 16}, {"green", 1, 8}, {"blue", 1, 0}};

static int integral(const char *name);
static const char *operation(Java *j, int minimum);

static const char *color_member(Java *j, const char *member, Lexer look) {
  if (!token_is(&look, "(")) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof color_methods / sizeof *color_methods; i++) {
    if (strcmp(member, color_methods[i].name)) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    expect(j, "(");
    int arity = color_methods[i].arity;
    /* Android ORs the shifted ints without clamping or masking input bytes.
     * Emit each operand once, in Java evaluation order. */
    write_word(j, arity == 3 ? "(-16777216 |" : "(");
    for (int n = 0; n < arity; n++) {
      if (n) {
        expect(j, ",");
        write_word(j, "|");
      }
      write_word(j, "(");
      if (!integral(operation(j, 2))) {
        error(j, "packed Color methods require int arguments");
      }
      write_word(j, ")");
      if (arity == 1) {
        write_word(j, format(j, ">> %d & 255", color_methods[i].shift));
      } else if (n + 1 < arity) {
        write_word(j, format(j, "<< %d", 8 * (arity - n - 1)));
      }
    }
    expect(j, ")");
    write_word(j, ")");
    return "int";
  }
  return NULL;
}

#include "view_measure.h"
static int argument_list(Java *j, const char *first);
#include "icu_version.h"
#include "icu_units.h"
#include "android_print.h"
#include "health_units.h"
#include "health_goals.h"
#include "health_exercises.h"
#include "android_geometry.h"
#include "android_half.h"
#include "android_rfc822.h"
#include "android_text.h"
#include "android_spans.h"

static void android_imports(Java *j, const char *owner, const char *simple) {
  int span = span_kind(owner);
  for (size_t i = 0; span && i < sizeof span_statics / sizeof *span_statics; i++) {
    if (span_statics[i].owner == span) {
      declare(j, &j->static_imports, span_statics[i].name, simple, 1);
    }
  }
  for (size_t i = 0; i < sizeof view_methods / sizeof *view_methods; ++i) {
    if (!strcmp(owner, view_methods[i].owner)) {
      declare(j, &j->static_imports, view_methods[i].name, simple, 1);
    }
  }
  if (half_owner(j, owner)) {
    for (size_t i = 0; i < sizeof half_statics / sizeof *half_statics; i++) {
      declare(j, &j->static_imports, half_statics[i].name, simple, 1);
    }
  }
  int mail = rfc822_kind(j, owner);
  if (mail) {
    for (size_t i = 0; i < sizeof rfc822_statics / sizeof *rfc822_statics; i++) {
      if (mail == rfc822_statics[i].kind) {
        declare(j, &j->static_imports, rfc822_statics[i].name, simple, 1);
      }
    }
  }
  int graphics = graphics_kind(j, owner);
  if (graphics) {
    for (size_t i = 0; i < sizeof graphics_statics / sizeof *graphics_statics; i++) {
      if (graphics == graphics_statics[i].kind) {
        declare(j, &j->static_imports, graphics_statics[i].name, simple, 1);
      }
    }
  }
  const ExerciseGoal *goal = exercise_goal(owner);
  if (goal && !goal->type[0]) {
    declare(j, &j->static_imports, "INSTANCE", simple, 1);
  }
  const HealthUnit *unit = health_unit(j, owner);
  if (unit) {
    declare(j, &j->static_imports, unit->factory, simple, 1);
  } else if (java_profile() != JAVA_JDK && !strcmp(owner, text_utils_owner)) {
    for (size_t i = 0; i < sizeof text_methods / sizeof *text_methods; i++) {
      declare(j, &j->static_imports, text_methods[i].name, simple, 1);
    }
  } else if (print_geometry(owner) == PRINT_PAPER) {
    for (size_t i = 0; i < sizeof android_media / sizeof *android_media; i++) {
      declare(j, &j->static_imports, android_media[i].name, simple, 1);
    }
  } else if (print_geometry(owner) == PRINT_RANGE) {
    declare(j, &j->static_imports, "ALL_PAGES", simple, 1);
  } else if (print_geometry(owner) == PRINT_MARGINS) {
    declare(j, &j->static_imports, "NO_MARGINS", simple, 1);
  } else if (java_profile() != JAVA_JDK && icu_unit_type(owner)) {
    for (size_t i = 0; i < sizeof android_units / sizeof *android_units; i++) {
      declare(j, &j->static_imports, android_units[i].name, simple, 1);
    }
    if (!strcmp(owner, time_unit_owner)) {
      declare(j, &j->static_imports, "values", simple, 1);
    }
  } else if (java_profile() != JAVA_JDK && !strcmp(owner, icu_version_owner)) {
    declare(j, &j->static_imports, "getInstance", simple, 1);
    for (size_t i = 0; i < sizeof android_versions / sizeof *android_versions; i++) {
      declare(j, &j->static_imports, android_versions[i].name, simple, 1);
    }
  } else if (!strcmp(owner, graphics_color)) {
    for (size_t i = 0; i < sizeof color_methods / sizeof *color_methods; i++) {
      declare(j, &j->static_imports, color_methods[i].name, simple, 1);
    }
  } else if (!strcmp(owner, gatt_descriptor)) {
    for (size_t i = 0; i < sizeof gatt_modes / sizeof *gatt_modes; i++) {
      declare(j, &j->static_imports, gatt_modes[i], simple, 1);
    }
  } else if (!strcmp(owner, bluetooth_adapter)) {
    declare(j, &j->static_imports, "checkBluetoothAddress", simple, 1);
  }
}

static const char *android_member(Java *j, const char *owner, const char *member,
                                  Lexer look) {
  if (!owner) {
    return NULL;
  }
  int span = span_kind(owner);
  if (span) {
    const char *result = span_member(j, span, member, look);
    if (result) {
      return result;
    }
  }
  if (span == SPAN_UTILS) {
    return text_utils_member(j, member, look);
  }
  const ExerciseGoal *goal = exercise_goal(owner);
  if (goal && !goal->type[0] && !strcmp(member, "INSTANCE")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    write_word(j, format(j, "%sInstance", goal_type(j, goal)));
    return owner;
  }
  const HealthUnit *unit = health_unit(j, owner);
  if (unit) {
    return health_factory(j, unit, member, look);
  }
  if (half_owner(j, owner)) {
    return half_static(j, member, look);
  }
  int graphics = graphics_kind(j, owner);
  if (graphics) {
    return graphics_static(j, graphics, member, look);
  }
  int mail = rfc822_kind(j, owner);
  if (mail) {
    return rfc822_static(j, mail, member, look);
  }
  if (print_geometry(owner)) {
    return print_geometry_member(j, owner, member, look);
  }
  if (java_profile() != JAVA_JDK && icu_unit_type(owner)) {
    return icu_unit_member(j, owner, member, look);
  }
  if (java_profile() != JAVA_JDK && !strcmp(owner, icu_version_owner)) {
    return icu_version_member(j, member, look);
  }
  if (!strcmp(owner, graphics_color)) {
    return color_member(j, member, look);
  }
  if (!strcmp(owner, android_view) || !strcmp(owner, measure_spec)) {
    return view_member(j, owner, member, look);
  }
  if (!strcmp(owner, gatt_descriptor)) {
    for (size_t i = 0; i < sizeof gatt_modes / sizeof *gatt_modes; i++) {
      if (!strcmp(member, gatt_modes[i])) {
        while (j->l.token.start < look.token.start) {
          next(j);
        }
        j->gatt_modes |= 1u << i;
        write_word(j, format(j, "$gattMode%u", (unsigned)i));
        return "byte[]";
      }
    }
  } else if (!strcmp(owner, bluetooth_adapter) &&
             !strcmp(member, "checkBluetoothAddress") && token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->bluetooth_address = 1;
    write_word(j, "$checkBluetoothAddress");
    if (argument_list(j, NULL) != 1) {
      error(j, "checkBluetoothAddress requires one address");
    }
    return "boolean";
  }
  return NULL;
}

static void emit_bluetooth(Java *j) {
  for (unsigned i = 0; i < sizeof gatt_modes / sizeof *gatt_modes; i++) {
    if (j->gatt_modes & (1u << i)) {
      const char *bytes = format(j, "[%u,0]", i);
      if (j->class_objects) {
        bytes = format(j, "$javaArray(%s,%s)", class_object(j, "byte[]"), bytes);
      }
      wrap(j, 0, format(j, "const $gattMode%u:number[]=%s;", i, bytes), "");
    }
  }
  if (j->bluetooth_address) {
    wrap(j, 0,
         "function $checkBluetoothAddress(s:string|null):boolean{"
         "if(s===null||s.length!==17)return false;"
         "for(let i=0;i<17;i++){const c=s.charCodeAt(i);"
         "if(i%3===2?c!==58:!((c>=48&&c<=57)||(c>=65&&c<=70)))return false;}"
         "return true;}",
         "");
  }
}

static const char *sdk_expression(Java *j) {
  if (j->l.token.kind != TOK_NAME || lookup(j->locals, j->l.token.text) ||
      lookup(j->members, j->l.token.text)) {
    return NULL;
  }
  const char *first = j->l.token.text;
  Name *import = lookup(j->declared_types, first);
  const char *owner = import ? import->type : first;
  if (!owner) {
    return NULL;
  }
  const char *constant = NULL;
  Lexer look = j->l;
  lex_next(&look);
  size_t end = look.token.start;
  Name *static_import = lookup(j->static_imports, first);
  if (static_import) {
    Name *type = lookup(j->declared_types, static_import->type);
    if (type) {
      const char *kind = android_member(j, type->type, first, look);
      if (kind) {
        return kind;
      }
      constant = sdk_field(j, type->type, first);
    }
  }
  while (!constant && token_take(&look, ".") && look.token.kind == TOK_NAME) {
    const char *field = look.token.text;
    if (!strcmp(field, "class") && sdk_public_type(owner)) {
      lex_next(&look);
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      write_word(j, class_object(j, owner));
      return "Class";
    }
    const char *android_owner = owner;
    if (!import &&
        (!strcmp(owner, "BluetoothGattDescriptor") ||
         !strcmp(owner, "BluetoothAdapter")) &&
        lookup(j->imports, "android.bluetooth")) {
      android_owner = format(j, "android.bluetooth.%s", owner);
    }
    if (!import && !strcmp(owner, "Color") && lookup(j->imports, "android.graphics")) {
      android_owner = graphics_color;
    }
    if (!import && lookup(j->imports, "android.view")) {
      if (!strcmp(owner, "View")) {
        android_owner = android_view;
      }
      if (!strcmp(owner, "View.MeasureSpec")) {
        android_owner = measure_spec;
      }
    }
    if (!import && lookup(j->imports, "android.icu.util")) {
      if (!strcmp(owner, "VersionInfo")) {
        android_owner = icu_version_owner;
      } else if (!strcmp(owner, "MeasureUnit")) {
        android_owner = measure_owner;
      } else if (!strcmp(owner, "TimeUnit")) {
        android_owner = time_unit_owner;
      }
    }
    if (!import && !strcmp(owner, "TextUtils") && lookup(j->imports, "android.text")) {
      android_owner = text_utils_owner;
    }
    if (half_owner(j, android_owner) || rfc822_kind(j, android_owner) ||
        graphics_kind(j, android_owner) || health_unit(j, android_owner) ||
        exercise_goal(android_owner) || print_geometry(android_owner) ||
        icu_unit_type(android_owner) || span_kind(android_owner) ||
        !strcmp(android_owner, icu_version_owner) ||
        !strcmp(android_owner, android_view) || !strcmp(android_owner, measure_spec) ||
        !strcmp(android_owner, graphics_color) ||
        !strcmp(android_owner, gatt_descriptor) ||
        !strcmp(android_owner, bluetooth_adapter)) {
      Lexer member = look;
      lex_next(&member);
      const char *result = android_member(j, android_owner, field, member);
      if (result) {
        return result;
      }
    }
    constant = sdk_field(j, owner, field);
    const char *enumerator = sdk_enum_member(j, owner, field);
    const char *kind = owner;
    if (!enumerator) {
      Name *object = sdk_descriptor(j, format(j, "%s.%s", owner, field));
      if (object) {
        enumerator = object->type;
        kind = format(j, "$jdk%s", object->base);
      }
    }
    if (enumerator) {
      lex_next(&look);
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      write_word(j, enumerator);
      return kind;
    }
    if (!constant && !import) {
      if (!strchr(owner, '.')) {
        constant = sdk_field(j, format(j, "java.lang.%s", owner), field);
      }
      for (Name *package = j->imports; package; package = package->next) {
        const char *candidate =
            sdk_field(j, format(j, "%s.%s", package->name, owner), field);
        if (candidate && candidate != constant) {
          if (constant) {
            error(j, "ambiguous SDK constant import");
          }
          constant = candidate;
        }
      }
    }
    owner = format(j, "%s.%s", owner, field);
    lex_next(&look);
    end = look.token.start;
  }
  if (!constant) {
    return NULL;
  }
  while (j->l.token.start < end) {
    next(j);
  }
  write_word(j, "(");
  /* The declared type is immediately followed by the Java literal. */
  write_word(j, constant + strlen(constant) + 1);
  write_word(j, ")");
  return constant;
}
