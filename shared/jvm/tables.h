/* Included once by the Java archive, which also serves Kotlin. */
#include "../../../zx/sha256.h"
#include "../../core/mapping.h"
#include "version.h"
#ifdef ZIRAN_COMPILER_ZX
void __c_sha256_blocks(void *state, const void *blocks, unsigned count);
#endif

static uint32_t sdk_u32(const char *bytes) {
  const unsigned char *p = (const unsigned char *)bytes;
  return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Keep returned strings alive for the whole compilation. The host maps regular
 * files natively and owns a whole-file read in the portable compiler. */
static const char *sdk_tables(Arena *arena, const char *root) {
  static const char suffix[] = "/src/compiler/shared/jvm/tables.bin";
  const char *cached = source_mapping(arena, suffix);
  if (cached) {
    return cached;
  }
  if (!root || !*root) {
    root = getenv("ZIRAN_ROOT");
  }
  if (!root || !*root) {
    zx_error("Java SDK tables require ZIRAN_ROOT");
  }
  size_t size = strlen(root) + sizeof suffix;
  char *path = source_alloc(arena, size);
  snprintf(path, size, "%s%s", root, suffix);
  size_t length;
  const char *bytes = host_map_regular(path, &length);
  if (!bytes) {
    zx_error("cannot open Java SDK tables: %s", path);
  }
  /* The compiler pins the digest of count, offsets and records together.
   * No file-supplied offset is followed until every byte has been checked. */
  char digest[65];
  if (length < 76 || memcmp(bytes, "ZJVM0002", 8) ||
      memcmp(bytes + 8, sdk_digest, 64)) {
    host_unmap(bytes, length);
    zx_error("incompatible Java SDK tables: %s", path);
  }
  ZxSha256 hash = zx_sha256_begin();
  const char *payload = bytes + 72;
  size_t size_bytes = length - 72;
#ifdef ZIRAN_COMPILER_ZX
  /* Process complete blocks in one host operation. The common implementation
   * handles the tail and padding, including the total byte count. */
  size_t blocks = size_bytes / 64;
  __c_sha256_blocks(hash.state, payload, blocks);
  hash.length = blocks * 64;
  payload += blocks * 64;
  size_bytes %= 64;
#endif
  zx_sha256_update(&hash, payload, size_bytes);
  zx_sha256_finish(hash, digest);
  if (strcmp(digest, sdk_digest)) {
    host_unmap(bytes, length);
    zx_error("corrupt Java SDK tables: %s", path);
  }
  source_keep_mapping(arena, suffix, bytes, length, host_unmap);
  return bytes;
}

static size_t sdk_count(const char *table) {
  return sdk_u32(table + 72);
}

static const char *sdk_name(const char *table, size_t index) {
  return table + sdk_u32(table + 76 + 4 * index);
}

static size_t sdk_lower_bound(const char *table, const char *name) {
  size_t low = 0, high = sdk_count(table);
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (strcmp(sdk_name(table, middle), name) < 0) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  return low;
}

static const char *sdk_record(Arena *arena, const char *root, const char *key) {
  const char *table = sdk_tables(arena, root);
  size_t index = sdk_lower_bound(table, key);
  if (index == sdk_count(table)) {
    return NULL;
  }
  const char *name = sdk_name(table, index);
  return strcmp(name, key) ? NULL : name + strlen(key) + 1;
}

const char *java_sdk_constant(Arena *arena, const char *root, const char *key) {
  const char *record = sdk_record(arena, root, key);
  if (!record || (strcmp(record, "int") && strcmp(record, "boolean") &&
                  strcmp(record, "String"))) {
    return NULL;
  }
  return record + strlen(record) + 1;
}

static const char jdk_profile[] = "const $androidLibcore=false; ";

const char *java_jdk_profile(void) {
  return jdk_profile;
}

typedef enum { JAVA_JDK, JAVA_ANDROID_JAR, JAVA_ANDROID_SOURCE } JavaProfile;

static JavaProfile java_profile(void) {
  const char *sdk = getenv("ZIRAN_JAVA_ENUM_SDK");
  if (!sdk || !strcmp(sdk, "jdk-21")) {
    return JAVA_JDK;
  }
  if (!strcmp(sdk, "android-37.0")) {
    return JAVA_ANDROID_JAR;
  }
  if (!strcmp(sdk, "android-37.0-source")) {
    return JAVA_ANDROID_SOURCE;
  }
  zx_error("ZIRAN_JAVA_ENUM_SDK must be android-37.0, android-37.0-source or jdk-21");
  return JAVA_JDK;
}

typedef struct {
  const char *canonical, *binary;
  int modifiers;
} SdkType;

static const char *sdk_metadata(Arena *arena, const char *root, char tag,
                                const char *name) {
  /* The parser probes simple source names while resolving qualified expressions. */
  if (!strchr(name, '.')) {
    return NULL;
  }
  size_t length = strlen(name);
  char *key = source_alloc(arena, length + 3);
  key[0] = '!';
  key[1] = tag;
  memcpy(key + 2, name, length + 1);
  return sdk_record(arena, root, key);
}

static const SdkType *sdk_type(Arena *arena, const char *root, const char *name) {
  /* A Java class can be missing or have different modifiers on the host JDK.
   * Resolve all java.* names against the selected platform, including nested types. */
  int android_java = java_profile() != JAVA_JDK && !strncmp(name, "java.", 5);
  int android = !strncmp(name, "android.", 8) || !strncmp(name, "dalvik.", 7) ||
                !strncmp(name, "org.apache.", 11) || !strncmp(name, "org.json.", 9) ||
                !strncmp(name, "org.xmlpull.", 12) ||
                !strncmp(name, "javax.microedition.", 19);
  const char *binary = sdk_metadata(arena, root,
                                    android_java ? 'B'
                                    : android    ? 'A'
                                                 : 'J',
                                    name);
  if (!binary) {
    return NULL;
  }
  SdkType *type = source_alloc(arena, sizeof *type);
  type->canonical = name;
  type->binary = binary;
  type->modifiers = atoi(binary + strlen(binary) + 1);
  return type;
}

const char *java_sdk_binary_name(Arena *arena, const char *root,
                                 const char *canonical) {
  const SdkType *type = sdk_type(arena, root, canonical);
  return type ? type->binary : NULL;
}
