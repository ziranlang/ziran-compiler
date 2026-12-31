/* Read the engine format produced by join() in tools/web/parts.ts. A table
 * address is recorded at its instruction, or its third byte in static data. */
#ifndef ZIRAN_DRIVER_WEB_ENGINE_H
#define ZIRAN_DRIVER_WEB_ENGINE_H
#include "wasm.h"

enum { WEB_TABLE_BASE = 1281301, WEB_ADDRESS = 65536, WEB_FACTS = 16384 };

typedef struct {
  WasmReader name, locals, code;
  WasmBuffer output;
  WasmList calls;
  int kept, relative, element;
} WebBody;

typedef struct {
  const unsigned char *bytes;
  size_t size, code_addresses;
  WasmReader sections[14], names;
  uint32_t imported, count, missing;
  WasmList elements, roots, waiting, addresses, makes, refused;
  WasmList *dependents;
  unsigned char *known;
  WebBody *functions;
  WasmBuffer data;
} WebEngine;

static WebBody *web_function(WebEngine *e, uint32_t index) {
  if (index >= e->count) {
    zx_error("invalid web engine function %u", index);
  }
  return e->functions + index;
}

static uint32_t web_element(WebEngine *e, uint32_t index) {
  if (index >= e->elements.n) {
    zx_error("invalid web engine function pointer");
  }
  return e->elements.items[index];
}

static void web_symbols(WebEngine *e) {
  WasmReader r = e->names;
  while (r.at != r.end) {
    uint32_t index = 0;
    while (r.at < r.end && *r.at >= '0' && *r.at <= '9') {
      if (index > UINT32_MAX / 10 - 1) {
        zx_error("invalid web symbol index");
      }
      index = index * 10 + wasm_byte(&r) - '0';
    }
    if (wasm_byte(&r) != ':') {
      zx_error("invalid web engine symbol map");
    }
    const unsigned char *start = r.at;
    while (r.at < r.end && *r.at != '\n') {
      r.at++;
    }
    web_function(e, index)->name = (WasmReader){start, r.at};
    if (r.at < r.end) {
      r.at++;
    }
  }
  if (!wasm_is(web_function(e, web_element(e, 0))->name, "zx_table_first")) {
    zx_error("unexpected first web engine function");
  }
}

static void web_imports(WebEngine *e, WasmReader r) {
  if (!r.at) {
    return;
  }
  for (uint32_t n = wasm_u(&r); n; n--) {
    wasm_chunk(&r);
    wasm_chunk(&r);
    unsigned kind = wasm_byte(&r);
    if (kind == 0) {
      e->imported++;
      wasm_skip(&r);
    } else if (kind == 3) {
      wasm_take(&r, 2);
    } else if (kind == 4) {
      wasm_byte(&r);
      wasm_skip(&r);
    } else if (kind == 1 || kind == 2) {
      if (kind == 1) {
        wasm_byte(&r);
      }
      unsigned flags = wasm_byte(&r);
      wasm_skip(&r);
      if (flags & 1) {
        wasm_skip(&r);
      }
    } else {
      zx_error("unexpected web engine import");
    }
  }
}

static void web_code(WebEngine *e, WasmReader r) {
  uint32_t count = wasm_u(&r);
  if (count > wasm_left(r) / 2 || count > UINT32_MAX - WEB_ADDRESS - e->imported) {
    zx_error("invalid web engine code count");
  }
  e->count = e->imported + count;
  e->functions = calloc(e->count, sizeof(WebBody));
  e->known = calloc(WEB_ADDRESS + e->count, 1);
  e->dependents = calloc(WEB_ADDRESS + e->count, sizeof(WasmList));
  if (!e->functions || !e->known || !e->dependents) {
    zx_error("cannot allocate web engine functions");
  }
  size_t a = 0;
  for (uint32_t i = e->imported; i < e->count; i++) {
    WebBody *body = e->functions + i;
    WasmReader code = wasm_chunk(&r);
    body->locals.at = code.at;
    for (uint32_t n = wasm_u(&code); n; n--) {
      wasm_skip(&code);
      wasm_byte(&code);
    }
    body->locals.end = code.at;
    body->code = code;
    while (a < e->addresses.n && e->bytes + e->addresses.items[a] < code.end) {
      const unsigned char *at = e->bytes + e->addresses.items[a++];
      if (at < code.at || *at != 0x41) {
        zx_error("bad code relocation in web engine");
      }
      WasmReader operand = {at + 1, code.end};
      int32_t address = wasm_s(&operand);
      if (address < WEB_TABLE_BASE ||
          (size_t)(address - WEB_TABLE_BASE) >= e->elements.n) {
        zx_error("web code relocation outside the function table");
      }
      if (address == WEB_TABLE_BASE && i != web_element(e, 0)) {
        unsigned next = wasm_byte(&operand);
        /* The index can already be on the stack before the table base. */
        if (next == 0x6a) {
          continue;
        }
        if (next != 0x20 && next != 0x21 && next != 0x22 && next != 0x41) {
          zx_error("unknown relative web engine call");
        }
        body->relative = 1;
      }
    }
  }
  e->code_addresses = a;
  if (r.at != r.end) {
    zx_error("unexpected trailing web engine code");
  }
}

static void web_data(WebEngine *e, WasmReader r) {
  size_t a = e->code_addresses;
  if (!r.at) {
    if (a != e->addresses.n) {
      zx_error("web engine has relocations without data");
    }
    return;
  }
  uint32_t count = wasm_u(&r);
  wasm_unsigned(&e->data, count);
  while (count--) {
    unsigned passive = wasm_u(&r);
    int32_t base = 0;
    if (!passive) {
      if (wasm_byte(&r) != 0x41) {
        zx_error("invalid web data offset");
      }
      base = wasm_s(&r);
      if (wasm_byte(&r) != 0x0b) {
        zx_error("invalid web data expression");
      }
    } else if (passive != 1) {
      zx_error("unexpected web engine data segment");
    }
    WasmReader segment = wasm_chunk(&r);
    size_t first = segment.at - e->bytes, last = segment.end - e->bytes, begin = a;
    while (a < e->addresses.n && e->addresses.items[a] < last) {
      if (e->bytes + e->addresses.items[a] < segment.at) {
        zx_error("invalid web data relocation");
      }
      a++;
    }
    /* A linker can omit leading and trailing zeroes from an active segment. */
    if (begin < a) {
      size_t lo = e->addresses.items[begin] - 2,
             hi = (size_t)e->addresses.items[a - 1] + 2;
      if (lo < first) {
        first = lo;
      }
      if (hi > last) {
        last = hi;
      }
    }
    size_t pad = (size_t)(segment.at - e->bytes) - first;
    if (passive && last - first != wasm_left(segment)) {
      zx_error("partial address in passive web data");
    }
    wasm_put(&e->data, passive);
    if (!passive) {
      wasm_put(&e->data, 0x41);
      wasm_signed(&e->data, (int32_t)((uint32_t)base - pad));
      wasm_put(&e->data, 0x0b);
    }
    wasm_unsigned(&e->data, last - first);
    size_t start = e->data.n;
    for (size_t j = 0; j < pad; j++) {
      wasm_put(&e->data, 0);
    }
    wasm_copy(&e->data, segment.at, wasm_left(segment));
    while (e->data.n - start < last - first) {
      wasm_put(&e->data, 0);
    }
    for (size_t j = begin; j < a; j++) {
      unsigned char *p = e->data.bytes + start + (e->addresses.items[j] - 2 - first);
      uint32_t value = 0;
      for (unsigned k = 0; k < 4; k++) {
        value |= (uint32_t)p[k] << (8 * k);
      }
      uint32_t slot = value - WEB_TABLE_BASE, index = web_element(e, slot);
      e->known[WEB_ADDRESS + index] = 1;
      wasm_add(&e->roots, index);
      for (unsigned k = 0; k < 4; k++) {
        p[k] = (slot + 1) >> (8 * k);
      }
    }
  }
  if (r.at != r.end || a != e->addresses.n) {
    zx_error("invalid web data section");
  }
}

static void web_read_engine(WebEngine *e, const unsigned char *bytes, size_t size) {
  if (size < 8 || size > UINT32_MAX || memcmp(bytes, "\0asm\1\0\0\0", 8)) {
    zx_error("invalid web engine header");
  }
  e->bytes = bytes;
  e->size = size;
  WasmReader r = {bytes + 8, bytes + size};
  while (r.at < r.end) {
    unsigned id = wasm_byte(&r);
    WasmReader s = wasm_chunk(&r);
    if (!id) {
      WasmReader name = wasm_chunk(&s);
      if (wasm_is(name, "zx-addresses")) {
        if (e->addresses.n) {
          zx_error("duplicate web engine relocations");
        }
        size_t at = 0;
        while (s.at < s.end) {
          uint32_t delta = wasm_u(&s);
          if (!delta || delta >= size - at) {
            zx_error("invalid web engine relocation");
          }
          at += delta;
          wasm_add(&e->addresses, at);
        }
      } else if (wasm_is(name, "zx-names")) {
        e->names = s;
      }
    } else {
      if (id >= 14 || e->sections[id].at) {
        zx_error("unexpected web engine section %u", id);
      }
      e->sections[id] = s;
    }
  }
  if (!e->addresses.n || !e->sections[9].at || !e->sections[10].at ||
      !e->sections[7].at || !e->sections[4].at) {
    zx_error("incomplete web engine");
  }
  web_imports(e, e->sections[2]);
  r = e->sections[9];
  if (wasm_u(&r) != 1 || wasm_u(&r) != 0 || wasm_byte(&r) != 0x41 ||
      wasm_s(&r) != WEB_TABLE_BASE || wasm_byte(&r) != 0x0b) {
    zx_error("unexpected web engine table");
  }
  for (uint32_t n = wasm_u(&r); n; n--) {
    wasm_add(&e->elements, wasm_u(&r));
  }
  web_code(e, e->sections[10]);
  for (size_t i = 0; i < e->elements.n; i++) {
    web_function(e, e->elements.items[i])->element = 1;
  }
  web_symbols(e);
  r = e->sections[7];
  e->missing = UINT32_MAX;
  for (uint32_t n = wasm_u(&r); n; n--) {
    WasmReader name = wasm_chunk(&r);
    unsigned kind = wasm_byte(&r);
    uint32_t index = wasm_u(&r);
    if (!kind) {
      wasm_add(&e->roots, index);
      if (wasm_is(name, "zx_part_missing")) {
        e->missing = index;
      }
    }
  }
  if (e->missing == UINT32_MAX) {
    zx_error("web engine has no part markers");
  }
  if (e->sections[8].at) {
    r = e->sections[8];
    wasm_add(&e->roots, wasm_u(&r));
  }
  web_data(e, e->sections[11]);
}
#endif
