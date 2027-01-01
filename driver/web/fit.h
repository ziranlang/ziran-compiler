/* Fit one linked Wasm runtime to the compiler's verified application image.
 * The worklist revisits only bodies whose negative answers can change. */
#ifndef ZIRAN_DRIVER_WEB_FIT_H
#define ZIRAN_DRIVER_WEB_FIT_H
#include "cut.h"

static void web_reachable(WebEngine *e) {
  WebStack stack = {0};
  for (size_t i = 0; i < e->roots.n; i++) {
    wasm_add(&e->waiting, e->roots.items[i]);
  }
  while (e->waiting.n) {
    uint32_t index = e->waiting.items[--e->waiting.n];
    WebBody *body = web_function(e, index);
    if (index < e->imported || body->kept) {
      continue;
    }
    web_cut_body(e, body, &stack);
    body->kept = 1;
    for (size_t j = 0; j < body->calls.n; j++) {
      wasm_add(&e->waiting, body->calls.items[j]);
    }
    for (size_t j = 0; j < e->refused.n; j++) {
      WasmList *list = &e->dependents[e->refused.items[j]];
      if (!list->n || list->items[list->n - 1] != index) {
        wasm_add(list, index);
      }
    }
    for (size_t j = 0; j < e->makes.n; j++) {
      uint32_t key = e->makes.items[j];
      if (e->known[key]) {
        continue;
      }
      e->known[key] = 1;
      WasmList *again = &e->dependents[key];
      for (size_t k = 0; k < again->n; k++) {
        uint32_t other = again->items[k];
        if (e->functions[other].kept) {
          e->functions[other].kept = 0;
          wasm_add(&e->waiting, other);
        }
      }
    }
  }
  free(stack.values);
  free(stack.frames);
  for (uint32_t i = e->imported; i <= e->count; i++) {
    if (i < e->count && !e->functions[i].kept) {
      continue;
    }
    WasmList *list = i == e->count ? &e->roots : &e->functions[i].calls;
    for (size_t j = 0; j < list->n; j++) {
      uint32_t callee = list->items[j];
      if (callee >= e->imported && !web_function(e, callee)->kept) {
        zx_error("web engine lost function %u", callee);
      }
    }
  }
}

static void web_write_names(WebEngine *e, WasmBuffer *out, int all) {
  WasmBuffer names = {0}, section = {0};
  uint32_t count = 0;
  for (uint32_t i = e->imported; i < e->count; i++) {
    WebBody *b = &e->functions[i];
    if (b->kept ? all : b->element) {
      count++;
    }
  }
  wasm_unsigned(&names, count);
  for (uint32_t i = e->imported; i < e->count; i++) {
    WebBody *b = &e->functions[i];
    if (!(b->kept ? all : b->element)) {
      continue;
    }
    char label[40];
    int length = snprintf(label, sizeof(label), "function %u", i);
    size_t n = b->name.at ? wasm_left(b->name) : (size_t)length;
    wasm_unsigned(&names, i);
    wasm_unsigned(&names, n + (b->kept ? 0 : 8));
    if (!b->kept) {
      wasm_copy(&names, "without ", 8);
    }
    if (b->name.at) {
      wasm_copy(&names, b->name.at, n);
    } else {
      wasm_copy(&names, label, n);
    }
  }
  wasm_blob(&section, "name", 4);
  wasm_put(&section, 1);
  wasm_append(&section, &names);
  wasm_put(out, 0);
  wasm_append(out, &section);
  free(names.bytes);
  free(section.bytes);
}

static void web_write_engine(WebEngine *e, WasmBuffer *out, int names) {
  WasmReader r = {e->bytes + 8, e->bytes + e->size};
  WasmBuffer section = {0};
  wasm_copy(out, e->bytes, 8);
  while (r.at < r.end) {
    unsigned id = wasm_byte(&r);
    WasmReader content = wasm_chunk(&r);
    if (!id) {
      continue;
    }
    wasm_put(out, id);
    section.n = 0;
    if (id == 4) {
      WasmReader prefix = wasm_take(&content, 3);
      if (prefix.at[0] != 1 || prefix.at[1] != 0x70) {
        zx_error("invalid web engine table header");
      }
      uint32_t size = wasm_u(&content);
      if (size < WEB_TABLE_BASE) {
        zx_error("invalid web engine table size");
      }
      wasm_copy(&section, prefix.at, 3);
      wasm_unsigned(&section, size - WEB_TABLE_BASE + 1);
      wasm_copy(&section, content.at, wasm_left(content));
    } else if (id == 9) {
      static const unsigned char head[] = {1, 0, 0x41, 1, 0x0b};
      wasm_copy(&section, head, sizeof(head));
      wasm_unsigned(&section, e->elements.n);
      for (size_t j = 0; j < e->elements.n; j++) {
        wasm_unsigned(&section, e->elements.items[j]);
      }
    } else if (id == 10) {
      wasm_unsigned(&section, e->count - e->imported);
      for (uint32_t j = e->imported; j < e->count; j++) {
        WebBody *b = &e->functions[j];
        if (b->kept) {
          wasm_append(&section, &b->output);
        } else {
          static const unsigned char trap[] = {3, 0, 0, 0x0b};
          wasm_copy(&section, trap, sizeof(trap));
        }
      }
    } else if (id == 11) {
      wasm_append(out, &e->data);
      continue;
    } else {
      wasm_blob(out, content.at, wasm_left(content));
      continue;
    }
    wasm_append(out, &section);
  }
  free(section.bytes);
  web_write_names(e, out, names);
}

static void web_free_engine(WebEngine *e) {
  for (uint32_t i = 0; i < e->count; i++) {
    free(e->functions[i].output.bytes);
    free(e->functions[i].calls.items);
  }
  for (size_t i = 0; i < WEB_ADDRESS + e->count; i++) {
    free(e->dependents[i].items);
  }
  free(e->dependents);
  free(e->functions);
  free(e->known);
  free(e->data.bytes);
  free(e->elements.items);
  free(e->addresses.items);
  free(e->roots.items);
  free(e->waiting.items);
  free(e->makes.items);
  free(e->refused.items);
}

/* Asyncify and whole-program builds have no part markers. Inspect actual
 * exports so an embedded string cannot be mistaken for a function. */
static int web_has_parts(const unsigned char *bytes, size_t length) {
  if (length < 8 || memcmp(bytes, "\0asm\1\0\0\0", 8)) {
    zx_error("invalid staged web engine");
  }
  WasmReader r = {bytes + 8, bytes + length};
  int parts = 0, relocations = 0;
  while (r.at < r.end) {
    unsigned id = wasm_byte(&r);
    WasmReader section = wasm_chunk(&r);
    if (!id) {
      relocations |= wasm_is(wasm_chunk(&section), "zx-addresses");
    } else if (id == 7) {
      for (uint32_t n = wasm_u(&section); n; n--) {
        WasmReader name = wasm_chunk(&section);
        unsigned kind = wasm_byte(&section);
        wasm_u(&section);
        parts |= !kind && wasm_is(name, "zx_part_missing");
      }
    }
  }
  if (parts != relocations) {
    zx_error("incomplete web engine part metadata");
  }
  return parts;
}

enum { WEB_CACHE_LIMIT = 4 << 20 };

/* What this build made or used of the results that stay. */
enum { WEB_FITTED = 1, WEB_TYPED = 2, WEB_TYPED_BODIES = 4 };

static const char *const web_results[] = {"fitted", "typed", "typed-bodies"};
static unsigned web_results_used;

static const char *web_result(Driver *d, unsigned result) {
  web_results_used |= result;
  return web_file(d, web_results[result >> 1]);
}

/* A program that no longer needs one leaves none. */
static void web_remove_results(Driver *d) {
  for (unsigned i = 0; i < 3; i++) {
    if (!(web_results_used & 1u << i)) {
      host_unlink(web_file(d, web_results[i]));
    }
  }
}

static const char *web_cached(Driver *d, const char *cache, const char *key,
                              size_t *length) {
  char digest[65];

  FILE *in = host_fopen(cache, "rb");
  if (in) {
    char header[128];
    if (fread(header, 1, sizeof(header), in) == sizeof(header) &&
        !memcmp(header, key, 64)) {
      if (!fseek(in, 0, SEEK_END)) {
        long size = ftell(in);
        if (size > 128 && size <= WEB_CACHE_LIMIT && !fseek(in, 128, SEEK_SET)) {
          size_t n = (size_t)size - 128;
          char *body = source_alloc(&d->arena, n);
          if (fread(body, 1, n, in) == n) {
            zx_sha256_hex(body, n, digest);
            if (!memcmp(digest, header + 64, 64)) {
              fclose(in);
              *length = n;
              return body;
            }
          }
        }
      }
    }
    fclose(in);
  } else if (errno != ENOENT) {
    zx_error("cannot read web build result %s", cache);
  }
  return NULL;
}

static void web_save_cache(Driver *d, const char *cache, const char *key,
                           const char *bytes, size_t size) {
  char digest[65];
  if (size <= WEB_CACHE_LIMIT - 128) {
    driver_directory(cache);
    char *record = source_alloc(&d->arena, size + 128);
    memcpy(record, key, 64);
    zx_sha256_hex(bytes, size, digest);
    memcpy(record + 64, digest, 64);
    memcpy(record + 128, bytes, size);
    write_preview_record(d, cache, record, size + 128);
  }
}

/* Keep the last fitted engine. Version the native transformation independently. Names
 * affect bytes also when it is reused. */
static void web_fit(Driver *d, const char *scratch, const WebParts *parts) {
  const char *file = driver_path(d, scratch, "native-module.wasm");
  unsigned char mode = parts->stock_mode;
  size_t length = parts->stock_length;
  const unsigned char *bytes = parts->stock_wasm;
  if (!bytes) {
    const char *options = driver_path(d, scratch, "web-fit");
    const char *data = driver_read(d, options, &length);
    if (length != 1 || host_unlink(options)) {
      zx_error("invalid web engine selection");
    }
    mode = (unsigned char)data[0];
  }
  /* A document graph can select the browser executor, with no engine to fit. */
  if (mode == 16 && parts->graph) {
    return;
  }
  if (mode != 1 && (mode & ~14u)) {
    zx_error("invalid web engine flags");
  }
  if (!bytes) {
    bytes = (const unsigned char *)driver_read(d, file, &length);
  }
  if (!web_has_parts(bytes, length)) {
    if (parts->stock_wasm && mode == 1) {
      /* A preview must support subsequent edits and has no cut metadata. */
      write_preview_record(d, file, (const char *)bytes, length);
    } else if (parts->stock_wasm) {
      zx_error("missing web SDK engine part metadata");
    }
    return;
  }
  unsigned char facts[WEB_FACTS] = {0};
  if (mode & 1) {
    for (unsigned i = 0; i < 4; i++) {
      memset(facts + (i << 12), 1, WEB_PARTS);
    }
  } else {
    memcpy(facts, parts->operations, WEB_PARTS);
    memcpy(facts + 0x1000, parts->builtins, WEB_PARTS);
    memcpy(facts + 0x2000, parts->methods, WEB_PARTS);
    unsigned char *values = facts + 0x3000;
    memcpy(values, parts->values, sizeof(parts->values));
    values[ZX_PART_HOSTED] = !!(mode & 2);
    values[ZX_PART_LIVE] &= !!(mode & 4);
    values[ZX_PART_REALM] = !!(mode & 8);
  }
  const char *setting = driver_environment(d, "ZIRAN_WEB_NAMES");
  unsigned char names = setting && *setting;
  ZxSha256 hash = zx_sha256_begin();
  char key[65];
  zx_sha256_update(&hash, "web-fit-v1", sizeof("web-fit-v1"));
  zx_sha256_update(&hash, &names, 1);
  zx_sha256_update(&hash, facts, sizeof(facts));
  zx_sha256_update(&hash, bytes, length);
  zx_sha256_finish(hash, key);
  const char *cache = web_result(d, WEB_FITTED);
  size_t size;
  const char *hit = web_cached(d, cache, key, &size);
  if (hit) {
    write_preview_record(d, file, hit, size);
    return;
  }
  WebEngine engine = {0};
  WasmBuffer out = {0};
  web_read_engine(&engine, bytes, length);
  memcpy(engine.known, facts, sizeof(facts));
  web_reachable(&engine);
  web_write_engine(&engine, &out, names);
  web_free_engine(&engine);
  write_preview_record(d, file, (const char *)out.bytes, out.n);
  web_save_cache(d, cache, key, (const char *)out.bytes, out.n);
  free(out.bytes);
}
#endif
