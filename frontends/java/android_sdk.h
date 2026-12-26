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
#include "jdk_types.h"

static const SdkType *sdk_type_info(const char *name) {
  int android = !strncmp(name, "android.", 8) || !strncmp(name, "dalvik.", 7) ||
                !strncmp(name, "org.apache.", 11) || !strncmp(name, "org.json.", 9) ||
                !strncmp(name, "org.xmlpull.", 12) ||
                !strncmp(name, "javax.microedition.", 19);
  const SdkType *types = android ? android_types : jdk_types;
  size_t lo = 0, hi = android ? sizeof android_types / sizeof *android_types
                              : sizeof jdk_types / sizeof *jdk_types;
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
  return index < sdk_count && !strcmp(sdk_name(index), key)
             ? sdk_name(index) + strlen(key) + 1
             : NULL;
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
