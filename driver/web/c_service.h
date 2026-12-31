/* The freestanding C bridge exports three () -> i32 accessors and one
 * (i32) -> i32 call. Check the actual type indices, not just export names.
 * Full instruction validation remains with the SDK producer and browser. */
#ifndef ZIRAN_DRIVER_WEB_C_SERVICE_H
#define ZIRAN_DRIVER_WEB_C_SERVICE_H
#include "../../../../modules/host/c_service.h"

/* The bridge owns two disjoint static buffers in ordinary wasm32 memory.
   Check the declared size without running provider code in the compiler. */
static int web_c_memory(WasmReader memory) {
  if (wasm_u(&memory) != 1) {
    return 0;
  }
  unsigned flags = wasm_byte(&memory);
  if (flags > 1) {
    return 0;
  }
  uint32_t initial = wasm_u(&memory);
  uint32_t limit = flags ? wasm_u(&memory) : 65536;
  return !wasm_left(memory) && initial <= limit && limit <= 65536 &&
         (uint64_t)initial * 65536 >= 2 * ZX_C_SERVICE_CAPACITY;
}

static int web_c_bodies(WasmReader types, WasmReader functions, WasmReader code) {
  uint32_t signatures = wasm_u(&types), count = wasm_u(&functions);
  if (count != wasm_u(&code)) {
    return 0;
  }
  for (uint32_t i = 0; i < count; i++) {
    WasmReader body = wasm_chunk(&code);
    if (wasm_u(&functions) >= signatures || wasm_left(body) < 2 ||
        body.end[-1] != 0x0b) {
      return 0;
    }
  }
  return !wasm_left(functions) && !wasm_left(code);
}

static int web_c_signature(WasmReader types, WasmReader functions, uint32_t index,
                           int call) {
  if (index >= wasm_u(&functions)) {
    return 0;
  }
  for (uint32_t i = 0; i < index; i++) {
    wasm_u(&functions);
  }
  uint32_t type = wasm_u(&functions);
  if (type >= wasm_u(&types)) {
    return 0;
  }
  for (uint32_t i = 0; i <= type; i++) {
    if (wasm_byte(&types) != 0x60) {
      return 0;
    }
    /* The wasm32 C ABI uses single-byte scalar value types. */
    WasmReader args = wasm_chunk(&types), results = wasm_chunk(&types);
    if (i == type) {
      return wasm_left(args) == (size_t)call && (!call || args.at[0] == 0x7f) &&
             wasm_left(results) == 1 && results.at[0] == 0x7f;
    }
  }
  return 0;
}

static int web_c_service(WasmReader module) {
  if (wasm_left(module) < 8 || memcmp(wasm_take(&module, 8).at, "\0asm\1\0\0\0", 8)) {
    return 0;
  }
  WasmReader sections[11] = {0};
  while (wasm_left(module)) {
    unsigned id = wasm_byte(&module);
    WasmReader section = wasm_chunk(&module);
    if (id && id <= 10) {
      if (sections[id].at) {
        return 0;
      }
      sections[id] = section;
    }
  }
  /* No imports or start function. Exactly one memory belongs to the service. */
  if (!sections[1].at || !sections[3].at || !sections[5].at || !sections[7].at ||
      !sections[10].at || sections[8].at ||
      (sections[2].at && (wasm_u(&sections[2]) || wasm_left(sections[2]))) ||
      !web_c_memory(sections[5]) ||
      !web_c_bodies(sections[1], sections[3], sections[10])) {
    return 0;
  }
  WasmReader exports = sections[7];
  static const char *const names[] = {"memory", "zx_c_capacity", "zx_c_request",
                                      "zx_c_reply", "zx_c_call"};
  unsigned found = 0;
  for (uint32_t n = wasm_u(&exports); n; n--) {
    WasmReader name = wasm_chunk(&exports);
    unsigned kind = wasm_byte(&exports);
    uint32_t index = wasm_u(&exports);
    for (unsigned i = 0; i < 5; i++) {
      if (wasm_is(name, names[i])) {
        if ((found & (1u << i)) ||
            (i == 0 ? kind != 2 || index != 0
                    : kind != 0 ||
                          !web_c_signature(sections[1], sections[3], index, i == 4))) {
          return 0;
        }
        found |= 1u << i;
      }
    }
  }
  return found == 31 && !wasm_left(exports);
}
#endif
