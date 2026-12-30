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
static const char *sdk_constants(Arena *arena, const char *root) {
  static const char suffix[] = "/src/compiler/shared/jvm/constants.bin";
  const char *cached = source_mapping(arena, suffix);
  if (cached) {
    return cached;
  }
  if (!root || !*root) {
    root = getenv("ZIRAN_ROOT");
  }
  if (!root || !*root) {
    zx_error("Java SDK constants require ZIRAN_ROOT");
  }
  size_t size = strlen(root) + sizeof suffix;
  char *path = source_alloc(arena, size);
  snprintf(path, size, "%s%s", root, suffix);
  size_t length;
  const char *bytes = host_map_regular(path, &length);
  if (!bytes) {
    zx_error("cannot open Java SDK constants: %s", path);
  }
  /* The compiler pins the digest of count, offsets and records together.
   * No file-supplied offset is followed until every byte has been checked. */
  char digest[65];
  if (length < 76 || memcmp(bytes, "ZJVM0001", 8) ||
      memcmp(bytes + 8, sdk_digest, 64)) {
    host_unmap(bytes, length);
    zx_error("incompatible Java SDK constants: %s", path);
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
    zx_error("corrupt Java SDK constants: %s", path);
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
  const char *table = sdk_constants(arena, root);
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
