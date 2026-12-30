/* Wasm encoding for the linked ZX engine. Every reader is limited to its
 * enclosing section or body, including inputs from the shared SDK cache. */
#ifndef ZIRAN_DRIVER_WEB_WASM_H
#define ZIRAN_DRIVER_WEB_WASM_H

typedef struct {
  const unsigned char *at, *end;
} WasmReader;

typedef struct {
  unsigned char *bytes;
  size_t n, capacity;
} WasmBuffer;

typedef struct {
  uint32_t *items;
  size_t n, capacity;
} WasmList;

static void *wasm_grow(void *data, size_t *capacity, size_t count, size_t unit) {
  if (count <= *capacity) {
    return data;
  }
  if (count > (SIZE_MAX / unit - 16) / 2) {
    zx_error("web engine is too large");
  }
  *capacity = count * 2 + 16;
  void *next = realloc(data, *capacity * unit);
  if (!next) {
    zx_error("cannot allocate web engine data");
  }
  return next;
}

static void wasm_add(WasmList *list, uint32_t item) {
  list->items =
      wasm_grow(list->items, &list->capacity, list->n + 1, sizeof(*list->items));
  list->items[list->n++] = item;
}

static size_t wasm_left(WasmReader r) {
  return (size_t)(r.end - r.at);
}

static WasmReader wasm_take(WasmReader *r, size_t size) {
  if (size > wasm_left(*r)) {
    zx_error("truncated web engine");
  }
  const unsigned char *start = r->at;
  r->at += size;
  return (WasmReader){start, r->at};
}

static unsigned wasm_byte(WasmReader *r) {
  if (r->at == r->end) {
    zx_error("truncated web engine instruction");
  }
  return *r->at++;
}

static uint32_t wasm_leb(WasmReader *r, int sign) {
  uint32_t value = 0;
  for (unsigned shift = 0; shift <= 28; shift += 7) {
    unsigned b = wasm_byte(r);
    if (shift == 28 && (sign ? (b > 7 && b < 120) : b > 15)) {
      zx_error("invalid web engine integer");
    }
    value |= (uint32_t)(b & 127) << shift;
    if (b < 128) {
      if (sign && shift < 28 && (b & 64)) {
        value |= UINT32_MAX << (shift + 7);
      }
      return value;
    }
  }
  zx_error("oversized web engine integer");
  return 0;
}

static uint32_t wasm_u(WasmReader *r) {
  return wasm_leb(r, 0);
}

static int32_t wasm_s(WasmReader *r) {
  return (int32_t)wasm_leb(r, 1);
}

static void wasm_skip(WasmReader *r) {
  for (unsigned i = 0; i < 10; i++) {
    if (wasm_byte(r) < 128) {
      return;
    }
  }
  zx_error("invalid web engine immediate");
}

static WasmReader wasm_chunk(WasmReader *r) {
  uint32_t length = wasm_u(r);
  return wasm_take(r, length);
}

static int wasm_is(WasmReader r, const char *text) {
  return wasm_left(r) == strlen(text) && !memcmp(r.at, text, wasm_left(r));
}

static void wasm_copy(WasmBuffer *out, const void *bytes, size_t n) {
  if (!n) {
    return;
  }
  if (n > SIZE_MAX - out->n) {
    zx_error("oversized web engine");
  }
  out->bytes = wasm_grow(out->bytes, &out->capacity, out->n + n, 1);
  memcpy(out->bytes + out->n, bytes, n);
  out->n += n;
}

static void wasm_put(WasmBuffer *out, unsigned byte) {
  unsigned char b = byte;
  wasm_copy(out, &b, 1);
}

static void wasm_unsigned(WasmBuffer *out, uint32_t value) {
  while (value >= 128) {
    wasm_put(out, (value & 127) | 128);
    value >>= 7;
  }
  wasm_put(out, value);
}

static void wasm_signed(WasmBuffer *out, int32_t value) {
  while (value < -64 || value > 63) {
    wasm_put(out, (value & 127) | 128);
    value >>= 7;
  }
  wasm_put(out, value & 127);
}

static void wasm_blob(WasmBuffer *out, const void *data, size_t size) {
  if (size > UINT32_MAX) {
    zx_error("oversized web engine section");
  }
  wasm_unsigned(out, (uint32_t)size);
  wasm_copy(out, data, size);
}

static void wasm_append(WasmBuffer *out, WasmBuffer *content) {
  wasm_blob(out, content->bytes, content->n);
}
#endif
