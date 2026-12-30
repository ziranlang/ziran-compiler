/* AOT edits can leave most functions in place. The shaders produce a hot
 * and a cold range for each body. Only reuse bytes when the input words,
 * both layouts and every direct call displacement still agree. Constants
 * in the separate data pool are always written from the new plan. */
#include "../../zx/sha256.h"
#include <unistd.h>

typedef struct {
  char key[65];
  unsigned char reused;
} BodyKey;

typedef struct {
  BodyKey *keys;
  unsigned char *previous;
  uint32_t *sizes;
  uint32_t count, items;
} BodyCache;

enum { BODY_LIMIT = 64 * 1024 * 1024 };

static void body_checksum(const char *path, BodyKey *keys, uint32_t count,
                          const void *code, size_t bytes, char sum[65]) {
  ZxSha256 hash = zx_sha256_begin();
  zx_sha256_update(&hash, path, strlen(path));
  zx_sha256_update(&hash, keys, count * sizeof *keys);
  zx_sha256_update(&hash, code, bytes);
  zx_sha256_finish(hash, sum);
}

static void body_save(BodyCache *cache, const char *path, const X86Code *code) {
  if (!cache->keys || code->bytes > BODY_LIMIT) {
    return;
  }
  char sum[65], name[4096];
  for (uint32_t f = 0; f < cache->count; f++) {
    cache->keys[f].reused = 0;
  }
  body_checksum(path, cache->keys, cache->count, code->words, code->bytes, sum);
  if (snprintf(name, sizeof name, "%s.XXXXXX", path) >= (int)sizeof name) {
    return;
  }
  int fd = mkstemp(name);
  if (fd < 0) {
    return;
  }
  FILE *out = fdopen(fd, "wb");
  if (!out) {
    close(fd);
    unlink(name);
    return;
  }
  int ok =
      fwrite(sum, 1, 64, out) == 64 &&
      fwrite(cache->keys, sizeof *cache->keys, cache->count, out) == cache->count &&
      fwrite(code->words, 1, code->bytes, out) == code->bytes;
  if (fclose(out) || !ok || rename(name, path)) {
    unlink(name);
  }
}

static uint32_t body_end(const X86Plan *plan, uint32_t i, uint32_t items, uint32_t f) {
  while (i < items && plan->items.words[(size_t)i * ITEM_WORDS + ITEM_FUNCTION] == f) {
    i++;
  }
  return i;
}

static void body_load(BodyCache *cache, const X86Plan *plan, uint32_t bytes) {
  if (!cache->sizes || bytes > BODY_LIMIT) {
    return;
  }
  uint32_t count = cache->count, items = cache->items, base = x86_code_base(plan);
  cache->keys = calloc(count, sizeof *cache->keys);
  if (!cache->keys) {
    zx_error("out of memory");
  }
  for (uint32_t f = 0, i = 0; f < count; f++) {
    uint32_t end = body_end(plan, i, items, f);
    ZxSha256 hash = zx_sha256_begin();
    zx_sha256_update(&hash, &base, sizeof base);
    zx_sha256_update(&hash, &i, sizeof i);
    zx_sha256_update(&hash, &end, sizeof end);
    zx_sha256_update(&hash, plan->functions.words + (size_t)f * FUNCTION_WORDS,
                     FUNCTION_WORDS * 4);
    zx_sha256_update(&hash, plan->items.words + (size_t)i * ITEM_WORDS,
                     (size_t)(end - i) * ITEM_WORDS * 4);
    for (uint32_t side = 0; side < 2; side++) {
      zx_sha256_update(&hash, cache->sizes + side * items + i,
                       (size_t)(end - i + 1) * 4);
    }
    for (; i < end; i++) {
      const uint32_t *item = plan->items.words + (size_t)i * ITEM_WORDS;
      if ((item[ITEM_KIND] & 255) == KIND_CALL) {
        zx_sha256_update(&hash, cache->sizes + item[ITEM_Z], 4);
      }
    }
    zx_sha256_finish(hash, cache->keys[f].key);
  }
  FILE *in = fopen(plan->body_cache, "rb");
  if (!in) {
    return;
  }
  char sum[65], expected[64];
  BodyKey *old = calloc(count, sizeof *old);
  unsigned char *previous = malloc((size_t)bytes + 1);
  int ok = old && previous && fread(expected, 1, 64, in) == 64 &&
           fread(old, sizeof *old, count, in) == count;
  size_t length = ok ? fread(previous, 1, (size_t)bytes + 1, in) : 0;
  ok = ok && length <= bytes && feof(in) && !ferror(in);
  fclose(in);
  if (ok) {
    body_checksum(plan->body_cache, old, count, previous, length, sum);
    if (!memcmp(sum, expected, 64)) {
      uint32_t reused = 0;
      for (uint32_t f = 0, i = 0; f < count; f++) {
        i = body_end(plan, i, items, f);
        if (cache->sizes[items + i] <= length &&
            !memcmp(old[f].key, cache->keys[f].key, 64)) {
          cache->keys[f].reused = 1;
          reused++;
        }
      }
      if (reused) {
        fprintf(stderr, "gpu: reused %u of %u function encodings\n", reused, count);
        cache->previous = previous;
        previous = NULL;
      }
    }
  }
  free(old);
  free(previous);
}
