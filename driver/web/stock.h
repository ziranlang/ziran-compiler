/* tools/web/stock.ts produces independent shell and engine packs. The digest
 * covers the ABI/variant, dependency list and every length-prefixed payload. */
#ifndef ZIRAN_DRIVER_WEB_STOCK_H
#define ZIRAN_DRIVER_WEB_STOCK_H
#include "assets.h"
#include "c_service.h"

static WasmReader web_stock_pack(Driver *d, const char *dir, const char *name,
                                 const char *scratch, const char *services) {
  const char *file = driver_path(d, dir, suffix(d, name, ".pack"));
  size_t length;
  const char *data = driver_read(d, file, &length);
  if (length < 64) {
    zx_error("truncated web SDK pack: %s", file);
  }
  char digest[65];
  zx_sha256_hex(data + 64, length - 64, digest);
  if (memcmp(digest, data, 64)) {
    zx_error("web SDK checksum mismatch: %s", file);
  }
  WasmReader r = {(const unsigned char *)data + 64,
                  (const unsigned char *)data + length};
  if (!wasm_is(wasm_chunk(&r), suffix(d, "zx-web-v1/", name))) {
    zx_error("wrong web SDK variant or ABI: %s", file);
  }
  ZxValue directories = zx_null();
  size_t count = 0;
  for (;;) {
    WasmReader input = wasm_chunk(&r);
    if (!wasm_left(input)) {
      break;
    }
    const char *path = source_text(&d->arena, (const char *)input.at, wasm_left(input));
    if (strlen(path) != wasm_left(input) || path[0] == '/' || strpbrk(path, "\\:") ||
        !strncmp(path, "../", 3) || strstr(path, "/../") || !strcmp(path, "..") ||
        (strlen(path) >= 3 && !strcmp(path + strlen(path) - 3, "/.."))) {
      zx_error("invalid web SDK input path in %s", file);
    }
    WasmReader expected = wasm_take(&r, 64);
    /* SDK headers can be links into the runtime module. Verify the target. */
    const char *input_path =
        !strncmp(path, "@zoneinfo/", 10) && path[10] && path[10] != '/'
            ? driver_path(d, "/usr/share/zoneinfo", path + 10)
            : driver_path(d, d->root, path);
    const char *artifact = NULL;
    int c_service = !strncmp(path, "@c-service/", 11);
    if (c_service || !strncmp(path, "@provider/", 10)) {
      const char *key = path + (c_service ? 11 : 10), *slash = strchr(key, '/');
      if (!services || !scratch || !slash || !package_subpath(key)) {
        zx_error("invalid web service input in %s", file);
      }
      /* Only a selected service can supply a directory and output name. */
      if (directories.type == ZX_NULL) {
        directories = compiler_json_read(d->runtime, zx_utf8(d->runtime, services),
                                         "web service directories");
      }
      const char *service = source_text(&d->arena, key, slash - key);
      ZxValue field = package_field(d->runtime, directories, service);
      const char *base =
          package_string(d->runtime, &d->arena, field,
                         c_service ? "C service path" : "web service path");
      input_path = driver_path(d, base, slash + 1);
      if (c_service && !strcmp(slash + 1, "service.json")) {
        artifact =
            driver_path(d, scratch, suffix(d, suffix(d, "service-", service), ".wasm"));
      }
    }
    char *resolved = host_realpath(input_path);
    size_t size;
    const char *bytes = resolved ? host_map_regular(resolved, &size) : NULL;
    free(resolved);
    if (!bytes) {
      zx_error("missing web SDK input: %s", path);
    }
    zx_sha256_hex(bytes, size, digest);
    if (memcmp(expected.at, digest, 64)) {
      host_unmap(bytes, size);
      zx_error("stale web SDK input: %s; rebuild %s", path, file);
    }
    if (scratch && !strcmp(path, "tools/web/native-derive-worker.js")) {
      driver_publish(&(DriverOutput){driver_path(d, scratch, "native-derive-worker.js"),
                                     bytes, size},
                     1);
    }
    host_unmap(bytes, size);
    if (artifact) {
      WasmReader module = wasm_chunk(&r);
      if (package_exists(artifact) || !web_c_service(module)) {
        zx_error("invalid web SDK C service module for %s", path);
      }
      driver_publish(
          &(DriverOutput){artifact, (const char *)module.at, wasm_left(module)}, 1);
    }
    count++;
  }
  if (!count) {
    zx_error("missing web SDK inputs: %s", file);
  }
  return r;
}

static int web_ascii_at(const ZxHeap *text, size_t offset, const char *ascii) {
  for (size_t i = 0; ascii[i]; i++) {
    if (offset + i >= text->length ||
        text->text[offset + i] != (unsigned char)ascii[i]) {
      return 0;
    }
  }
  return 1;
}

/* Match readNativeService: an operation name alone or quoted in a JSON request.
 * Scan the final image because an edit can change only a request constant. */
static int web_stock_suspends(const WebWaits *provider, const ZxProgram *p) {
  if (provider->always) {
    return 1;
  }
  const ZxHeap *waits = provider->operations.heap;
  for (size_t j = 0; j < waits->length; j += 2) {
    const ZxHeap *op = waits->items[j].heap, *quoted = waits->items[j + 1].heap;
    for (uint32_t i = 0; i < p->string_count; i++) {
      const ZxHeap *text = p->strings[i].heap;
      if (text->length == op->length &&
          !memcmp(text->text, op->text, op->length * sizeof *op->text)) {
        return 1;
      }
      for (size_t k = 0; k + quoted->length <= text->length; k++) {
        if (text->text[k] == '"' && !memcmp(text->text + k, quoted->text,
                                            quoted->length * sizeof *quoted->text)) {
          return 1;
        }
      }
    }
  }
  return 0;
}

/* Keep this in step with usesAsync in src/platform/web/execution.ts. */
static int web_stock_async(const WebParts *parts, const ZxProgram *p) {
  if (parts->async || parts->operations[ZX_OP_AWAIT]) {
    return 1;
  }
  static const unsigned ids[] = {58,
                                 59,
                                 60,
                                 61,
                                 62,
                                 63,
                                 98,
                                 99,
                                 100,
                                 101,
                                 102,
                                 113,
                                 192,
                                 194,
                                 195,
                                 196,
                                 ZX_BUILTIN_FIBER_NEW,
                                 ZX_BUILTIN_FIBER_RESUME,
                                 ZX_BUILTIN_FIBER_YIELD,
                                 ZX_BUILTIN_FIBER_STATE,
                                 ZX_BUILTIN_FIBER_CURRENT,
                                 ZX_BUILTIN_AWAITABLE_NEW,
                                 ZX_BUILTIN_AWAITABLE_SETTLE,
                                 ZX_BUILTIN_AWAITABLE_REACT,
                                 ZX_BUILTIN_AWAITABLE_PARENT,
                                 ZX_BUILTIN_JOB_ENQUEUE,
                                 ZX_BUILTIN_TASK_FINISH};
  for (size_t i = 0; i < sizeof ids / sizeof *ids; i++) {
    if (parts->builtins[ids[i]]) {
      return 1;
    }
  }
  if (parts->builtins[ZX_BUILTIN_DOCUMENT]) {
    static const char *const timers[] = {"setTimeout", "setInterval",
                                         "requestAnimationFrame", "queueMicrotask"};
    for (uint32_t i = 0; i < p->string_count; i++) {
      const ZxHeap *text = p->strings[i].heap;
      for (size_t j = 0; j < sizeof timers / sizeof *timers; j++) {
        if (text->length == strlen(timers[j]) && web_ascii_at(text, 0, timers[j])) {
          return 1;
        }
      }
    }
  }
  return 0;
}

static int web_stock_mounted(const ZxProgram *p) {
  const ZxModule *root = p->modules + p->root;
  for (uint32_t i = 0; i < root->export_count; i++) {
    const ZxHeap *name = p->strings[root->exports[i].name].heap;
    if (name->length < 8 || name->text[0] < 'A' || name->text[0] > 'Z' ||
        !web_ascii_at(name, name->length - 7, "Service")) {
      continue;
    }
    size_t j = 1;
    for (; j < name->length - 7; j++) {
      unsigned c = name->text[j];
      if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
          !(c >= '0' && c <= '9')) {
        break;
      }
    }
    if (j == name->length - 7) {
      return 1;
    }
  }
  return 0;
}

/* Preserve explicit toolchain choices and require matching extensions. */
static const char *web_stock_directory(Driver *d, const WebStock *stock) {
  const char *engine = driver_environment(d, "ZIRAN_WEB_ENGINE");
  const char *aot = driver_environment(d, "ZIRAN_WEB_AOT");
  const char *runner = driver_environment(d, "ZIRAN_WEB_RUNNER");
  const char *waits = driver_environment(d, "ZIRAN_WEB_WAITS");
  if (waits && strcmp(waits, "0") && strcmp(waits, "1")) {
    zx_error("ZIRAN_WEB_WAITS must be 0 or 1 when set");
  }
  if ((!stock->prepare && engine && !strcmp(engine, "build")) ||
      (driver_environment(d, "ZIRAN_WEB_ASSETS") && stock->prepare) ||
      (stock->services && driver_environment(d, "ZIRAN_WASM_CC")) ||
      (aot && strcmp(aot, "1")) || (runner && strcmp(runner, "1")) ||
      driver_environment(d, "CPATH") || driver_environment(d, "C_INCLUDE_PATH") ||
      driver_environment(d, "EMCC_CFLAGS")) {
    return NULL;
  }
  if (stock->natives && driver_environment(d, "TZDIR")) {
    return NULL;
  }
  const char *dir =
      stock->prepare ? stock->prepare : driver_environment(d, "ZIRAN_WEB_STOCK");
  if (!dir || !*dir) {
    const char *build = driver_environment(d, "BUILD_DIR");
    dir = driver_path(d, driver_path(d, d->root, build && *build ? build : "build"),
                      "web-stock");
    if (!package_exists(dir)) {
      return NULL;
    }
  }
  for (size_t i = 0; i < d->web_features.heap->length; i++) {
    const ZxHeap *name = d->web_features.heap->items[i].heap;
    if (stock->natives &&
        ((name->length == 12 && web_ascii_at(name, 0, "opens-images")) ||
         (name->length == 8 && web_ascii_at(name, 0, "zoneinfo")) ||
         (name->length == 6 && web_ascii_at(name, 0, "webgl2")) ||
         (name->length == 15 && web_ascii_at(name, 0, "host-suspension")))) {
      continue;
    }
    if (!(name->length == 11 && web_ascii_at(name, 0, "no-patterns")) &&
        !(name->length == 10 && web_ascii_at(name, 0, "c-executor"))) {
      return NULL;
    }
  }
  return dir;
}

#include "zx/wasm/typed_module.h"

static const char web_typed_version[] = "zx.typed.v1/writer-2";

/* A typed graph has no text references, addresses or external constants.
   Include all operand words, type information and line mappings, including
   those of transitive calls. IDs appear in traps and affect the output. */
static int web_typed_key(const ZxProgram *p, const uint32_t *ids, uint32_t count,
                         char key[65], uint32_t *members) {
  uint32_t *queue = calloc(p->function_count, sizeof *queue);
  unsigned char *seen = calloc(p->function_count, 1);
  if (!queue || !seen) {
    free(queue);
    free(seen);
    zx_error("cannot allocate compiled ZX dependencies");
  }
  ZxSha256 hash = zx_sha256_begin();
  zx_sha256_update(&hash, web_typed_version, sizeof web_typed_version);
  zx_sha256_update(&hash, &count, sizeof count);
  zx_sha256_update(&hash, ids, (size_t)count * sizeof *ids);
  for (uint32_t i = 0; i < count; i++) {
    queue[i] = ids[i];
    seen[ids[i]] = 1;
  }
  int good = 1;
  for (uint32_t i = 0; good && i < count; i++) {
    const ZxFunction *f = p->functions + queue[i];
    if (!f->types || !f->code || !f->length || f->debug_scope || f->arity > 64) {
      good = 0;
      break;
    }
    uint32_t fields[] = {queue[i],        f->arity,        f->locals,
                         f->registers,    f->length,       f->result,
                         !!f->code_lines, !!f->parameters, ZX_CALL_DEPTH};
    zx_sha256_update(&hash, fields, sizeof fields);
    zx_sha256_update(&hash, f->types, (size_t)f->arity + 1 + f->length);
    if (f->parameters) {
      zx_sha256_update(&hash, f->parameters, f->arity);
    }
    if (f->code_lines) {
      zx_sha256_update(&hash, f->code_lines, (size_t)f->length * sizeof *f->code_lines);
    }
    for (uint32_t pc = 0; pc < f->length; pc++) {
      const ZxInstruction *op = f->code + pc;
      uint32_t header[] = {op->op, op->count};
      zx_sha256_update(&hash, header, sizeof header);
      zx_sha256_update(&hash, op->args, (size_t)op->count * sizeof *op->args);
      if (op->op == ZX_OP_GLOBAL_GET || op->op == ZX_OP_GLOBAL_SET) {
        const uint32_t *at = op->args + (op->op == ZX_OP_GLOBAL_GET);
        const ZxModule *module = p->modules + at[0];
        if (!module->types || module->types[at[1]] == ZX01_DYN) {
          good = 0;
          break;
        }
        zx_sha256_update(&hash, module->types + at[1], 1);
      }
      if (op->op == ZX_OP_DIRECT && !seen[op->args[1]]) {
        queue[count++] = op->args[1];
        seen[op->args[1]] = 1;
      }
    }
  }
  free(queue);
  free(seen);
  *members = count;
  zx_sha256_finish(hash, key);
  return good;
}

/* Only numbers and digests enter the script. Never interpolate source names. */
static int web_typed(Driver *d, const char *scratch, ZxRuntime *image, const char *name,
                     const unsigned char *units, WasmBuffer *script) {
  const ZxProgram *p = &image->program;
  int listed = !strcmp(name, "@selected");
  uint32_t count = 0;
  uint32_t *ids = source_alloc(&d->arena, (size_t)p->function_count * sizeof *ids);
  const ZxHeap *wanted = listed ? NULL : zx_utf8(d->runtime, name).heap;
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxHeap *own = p->strings[p->functions[i].name].heap;
    if (listed ? (units && units[i])
               : (own->length == wanted->length &&
                  !memcmp(own->text, wanted->text, own->length * sizeof *own->text))) {
      ids[count++] = i;
    }
  }
  if (!count) {
    zx_error("unknown compiled ZX function: %s", name);
  }
  if (!listed && count != 1) {
    zx_error("ambiguous compiled ZX function: %s", name);
  }
  size_t size;
  char key[65];
  uint32_t members;
  if (!web_typed_key(p, ids, count, key, &members)) {
    return 0;
  }
  const char *cache = web_result(d, WEB_TYPED);
  const char *bytes = web_cached(d, cache, key, &size);
  unsigned char *generated = NULL;
  if (members != 1) {
    /* They stay for the next change, also when this build does not read them. */
    web_results_used |= WEB_TYPED_BODIES;
  }
  if (!bytes) {
    if (members == 1) {
      generated = zx_wasm_typed_group(image, ids, count, &size);
    } else {
      /* Keep the last unlinked bodies for these roots across source edits.
         Individual body digests decide which ones can be linked again. */
      char family[65];
      ZxSha256 hash = zx_sha256_begin();
      const char *root = d->app_root ? d->app_root : d->project_root;
      zx_sha256_update(&hash, web_typed_version, sizeof web_typed_version);
      zx_sha256_update(&hash, &count, sizeof count);
      zx_sha256_update(&hash, ids, (size_t)count * sizeof *ids);
      if (root) {
        zx_sha256_update(&hash, root, strlen(root));
      }
      zx_sha256_finish(hash, family);
      const char *slot = web_file(d, web_results[WEB_TYPED_BODIES >> 1]);
      ZxWasmTypedCache state = {.limit = WEB_CACHE_LIMIT - 128};
      state.previous =
          (const unsigned char *)web_cached(d, slot, family, &state.previous_size);
      generated = zx_wasm_typed_incremental(image, ids, count, &size, &state);
      if (state.next) {
        web_save_cache(d, slot, family, (const char *)state.next, state.next_size);
        free(state.next);
      }
    }
    if (!generated) {
      return 0;
    }
    bytes = (const char *)generated;
    web_save_cache(d, cache, key, bytes, size);
  }
  char source[65], code[65], prefix[384];
  zx_sha256_hex((const char *)d->web_image.data, d->web_image.length, source);
  zx_sha256_hex((const char *)bytes, size, code);
  static const char start[] = "import zxFactory from './native-module.mjs';\n"
                              "zxFactory.zxTyped={id:[";
  wasm_copy(script, start, sizeof start - 1);
  for (uint32_t i = 0; i < count; i++) {
    char number[16];
    snprintf(number, sizeof number, "%s%u", i ? "," : "", ids[i]);
    wasm_copy(script, number, strlen(number));
  }
  int n = snprintf(prefix, sizeof prefix, "],image:'%s',code:'%s'};\n", source, code);
  if (n < 0 || (size_t)n >= sizeof prefix) {
    zx_error("cannot write compiled ZX metadata");
  }
  wasm_copy(script, prefix, (size_t)n);
  driver_publish(
      &(DriverOutput){driver_path(d, scratch, "typed.wasm"), (const char *)bytes, size},
      1);
  free(generated);
  return 1;
}

/* Preserve UTF-16 names, including lone surrogates. Escape punctuation so
   artifact renaming cannot rewrite a name such as "app.zx" inside the map. */
static void web_stock_exports(WasmBuffer *script, const ZxProgram *p) {
  static const char start[] = "zxCompiled.zxExports=[";
  wasm_copy(script, start, sizeof start - 1);
  for (uint32_t i = 0; i < p->module_count; i++) {
    const ZxModule *mod = p->modules + i;
    if (i) {
      wasm_put(script, ',');
    }
    wasm_put(script, '[');
    for (uint32_t j = 0; j < mod->export_count; j++) {
      const ZxHeap *text = p->strings[mod->exports[j].name].heap;
      if (j) {
        wasm_put(script, ',');
      }
      wasm_put(script, '"');
      for (size_t k = 0; k < text->length; k++) {
        unsigned c = text->text[k];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_') {
          wasm_put(script, c);
        } else {
          char escape[7];
          snprintf(escape, sizeof escape, "\\u%04x", c);
          wasm_copy(script, escape, 6);
        }
      }
      wasm_put(script, '"');
    }
    wasm_put(script, ']');
  }
  wasm_copy(script, "];\n", 3);
}

static const char *web_stock_prefix(Driver *d, const char *root) {
  ZxValue path = zx_utf8(d->runtime, suffix(d, root, "/"));
  size_t length;
  char *json = zx_to_utf8_bytes(
      d->runtime, compiler_json_write(d->runtime, path, "web SDK path"), &length);
  const char *prefix = source_text(&d->arena, json, length - 1);
  free(json);
  return prefix;
}

static void web_stock_descriptor(Driver *d, ZxSha256 *hash, const char *start) {
  /* SDK inputs and project services can move independently. Use distinct
     markers outside JSON, keeping the original SDK marker for existing packs.
     Only match the beginning of a string, never an escaped quote inside it. */
  const char *sdk = web_stock_prefix(d, d->root);
  const char *project = d->project_root ? web_stock_prefix(d, d->project_root) : NULL;
  size_t sdk_size = strlen(sdk), project_size = project ? strlen(project) : 0;
  int quoted = 0;
  for (const char *at = start; *at; at++) {
    if (quoted && *at == '\\' && at[1]) {
      at++;
    } else if (*at == '"' && (quoted = !quoted)) {
      int from_sdk = !strncmp(at, sdk, sdk_size);
      if (from_sdk || (project && !strncmp(at, project, project_size))) {
        zx_sha256_update(hash, start, (size_t)(at - start));
        zx_sha256_update(hash, "\0", from_sdk ? 1 : 2);
        start = at + (from_sdk ? sdk_size : project_size);
        at = start - 1;
      }
    }
  }
  zx_sha256_update(hash, start, strlen(start));
}

/* Only the known license files can follow a provider. Never interpret a
   name from the pack as a destination path. */
static void web_stock_notices(Driver *d, const char *scratch, const char *name,
                              WasmReader *engine) {
  static const char *const notices[] = {"native-avif-licenses.txt",
                                        "native-cairo-licenses.txt",
                                        "native-theora-licenses.txt"};
  unsigned seen = 0;
  while (wasm_left(*engine)) {
    WasmReader entry = wasm_chunk(engine), data = wasm_chunk(engine);
    size_t i = 0;
    while (i < sizeof notices / sizeof *notices && !wasm_is(entry, notices[i])) {
      i++;
    }
    if (i == sizeof notices / sizeof *notices || !wasm_left(data) ||
        (seen & (1u << i))) {
      zx_error("invalid web SDK provider license for %s", name);
    }
    seen |= 1u << i;
    driver_publish(&(DriverOutput){driver_path(d, scratch, notices[i]),
                                   (const char *)data.at, wasm_left(data)},
                   1);
  }
}

/* Optional variants in a checkout may be absent. An explicit pack directory
   is an offline request: diagnose the selected file before invoking any tools. */
static int web_stock_available(Driver *d, const char *directory, const char *name) {
  const char *file = driver_path(d, directory, suffix(d, name, ".pack"));
  if (package_exists(file)) {
    return 1;
  }
  const char *requested = driver_environment(d, "ZIRAN_WEB_STOCK");
  if (requested && *requested) {
    zx_error(
        "missing web SDK pack: %s; prepare this variant or set ZIRAN_WEB_ENGINE=build",
        file);
  }
  return 0;
}

/* The document runner loads native gesture support when this name occurs
   anywhere in the image, including pages with no declared service. */
static int web_document_pinch(const ZxProgram *p) {
  for (uint32_t i = 0; i < p->string_count; i++) {
    const ZxHeap *name = p->strings[i].heap;
    if (name->length == 7 && web_ascii_at(name, 0, "onPinch")) {
      return 1;
    }
  }
  return 0;
}

/* Encode the image digest for the browser's SHA-256 fetch integrity check. */
static void web_document_integrity(Driver *d, WasmBuffer *entry) {
  static const char alphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char hex[65], encoded[44];
  zx_sha256_hex((const char *)d->web_image.data, d->web_image.length, hex);
  unsigned value = 0, bits = 0, n = 0;
  for (size_t i = 0; i < 64; i++) {
    value = (value << 4) | (unsigned)(hex[i] <= '9' ? hex[i] - '0' : hex[i] - 'a' + 10);
    bits += 4;
    if (bits >= 6) {
      bits -= 6;
      encoded[n++] = alphabet[(value >> bits) & 63];
    }
  }
  encoded[n++] = alphabet[(value << (6 - bits)) & 63];
  encoded[n++] = '=';
  wasm_copy(entry, encoded, n);
}

/* Recheck executor eligibility on every edit for reusable browser hosts. */
static int web_stock_page(Driver *d, const WebStock *stock, const char *scratch,
                          const ZxProgram *p, WebParts *parts, int editing,
                          const unsigned char *services) {
  int linked = parts->document_native;
  if ((stock->extended && !stock->services && !linked) || p->view >= 0 ||
      driver_environment(d, "ZIRAN_WEB_TYPED")) {
    return 0;
  }
  /* Supplying a native binding to a page is distinct from running the
     program in the C executor. Never reuse a page for an engine-only import. */
  for (size_t i = 0; i < d->web_features.heap->length; i++) {
    const ZxHeap *feature = d->web_features.heap->items[i].heap;
    /* As in buildWeb, a clock import alone does not link the zone database. */
    if ((feature->length == 10 && web_ascii_at(feature, 0, "c-executor")) ||
        ((parts->zone || stock->opens) && feature->length == 8 &&
         web_ascii_at(feature, 0, "zoneinfo"))) {
      return 0;
    }
  }
  int runtime = driver_environment(d, "ZIRAN_WEB_DOCUMENT") != NULL;
  if (editing || runtime) {
    if (parts->document_engine ||
        (!stock->services && (parts->operations[ZX_OP_SERVICE] ||
                              parts->operations[ZX_OP_VALUE_SERVICE]))) {
      return 0;
    }
  }
  int pinch = web_document_pinch(p);
  const char *name = runtime ? "runtime-document" : "preview-document";
  if (!editing && !runtime) {
    char digest[65];
    zx_sha256_hex((const char *)d->web_image.data, d->web_image.length, digest);
    name = suffix(d, "document-", digest);
  }
  if (pinch) {
    name = suffix(d, name, "-pinch");
  }
  if (linked) {
    name = suffix(d, name, "-linked");
  }
  if (stock->services || linked) {
    char digest[65];
    ZxSha256 hash = zx_sha256_begin();
    /* The built-in apps adapter has no manifest entry. A document opening
       embedded images may also call apps, even with identical directories. */
    if (stock->opens) {
      unsigned char apps = 0;
      for (uint32_t i = 0; i < p->string_count; i++) {
        const ZxHeap *text = p->strings[i].heap;
        if (services[i] && text->length == 4 && web_ascii_at(text, 0, "apps")) {
          apps = 1;
          break;
        }
      }
      zx_sha256_update(&hash, &apps, 1);
    }
    unsigned char suspend = web_stock_suspends(&d->document_waits, p);
    zx_sha256_update(&hash, &suspend, 1);
    if (stock->extended || stock->opens) {
      web_stock_descriptor(d, &hash, stock->natives);
    }
    if (stock->services) {
      web_stock_descriptor(d, &hash, stock->services);
    }
    zx_sha256_finish(hash, digest);
    name = suffix(d, suffix(d, name, stock->services ? "-services-" : "-provider-"),
                  digest);
  }
  const char *assets = driver_environment(d, "ZIRAN_WEB_ASSETS");
  const char *preload = driver_environment(d, "ZIRAN_WEB_PREPARE_ASSETS");
  if (assets || (stock->prepare && preload && !strcmp(preload, "1"))) {
    if (!stock->services && !linked) {
      return 0;
    }
    name = suffix(d, "assets-", name);
  }
  if (stock->prepare) {
    parts->provider = name;
    return 0;
  }
  if (!web_stock_available(d, stock->directory, name)) {
    return 0;
  }
  WasmReader page = web_stock_pack(d, stock->directory, name, scratch, stock->services);
  WasmReader html = wasm_chunk(&page), script = wasm_chunk(&page);
  WasmReader tail = {0};
  if (runtime) {
    tail = wasm_chunk(&page);
    if (wasm_left(script) < 7 || memcmp(script.end - 7, "sha256-", 7) ||
        !wasm_left(tail) || (*tail.at != '\'' && *tail.at != '"')) {
      zx_error("invalid web SDK document integrity slot for %s", name);
    }
  }
  int module_present = wasm_left(page) && (stock->services || pinch || linked);
  if (module_present) {
    WasmReader glue = wasm_chunk(&page), wasm = wasm_chunk(&page);
    if (!wasm_left(glue) || wasm_left(wasm) < 8 ||
        memcmp(wasm.at, "\0asm\1\0\0\0", 8)) {
      zx_error("invalid web SDK document service for %s", name);
    }
    DriverOutput module[] = {{driver_path(d, scratch, "native-module.mjs"),
                              (const char *)glue.at, wasm_left(glue)},
                             {driver_path(d, scratch, "native-module.wasm"),
                              (const char *)wasm.at, wasm_left(wasm)}};
    driver_publish(module, 2);
    web_stock_notices(d, scratch, name, &page);
  }
  if (!wasm_left(html) || !wasm_left(script) || wasm_left(page) ||
      ((assets || pinch || linked) && !module_present)) {
    zx_error("invalid web SDK document payload for %s", name);
  }
  WasmBuffer entry = {0};
  if (assets) {
    web_assets(d, scratch, assets, &entry, 0);
  }
  if (assets || runtime) {
    wasm_copy(&entry, script.at, wasm_left(script));
    if (runtime) {
      web_document_integrity(d, &entry);
      wasm_copy(&entry, tail.at, wasm_left(tail));
    }
    script = (WasmReader){entry.bytes, entry.bytes + entry.n};
  }
  DriverOutput files[] = {
      {driver_path(d, scratch, "index.html"), (const char *)html.at, wasm_left(html)},
      {driver_path(d, scratch, "main.js"), (const char *)script.at, wasm_left(script)}};
  driver_publish(files, 2);
  free(entry.bytes);
  parts->stock_page = 1;
  return 1;
}

/* The picker opens arbitrary images, so retain the whole view engine. The
   program supplied at build time selects providers and is never published. */
static int web_stock_runner(Driver *d, const WebStock *stock, const char *scratch,
                            WebParts *parts, int editing, const ZxProgram *p,
                            const unsigned char *services) {
  int custom = stock->natives || parts->operations[ZX_OP_SERVICE] ||
               parts->operations[ZX_OP_VALUE_SERVICE];
  if (editing || (!custom && d->web_engine.heap->length) ||
      driver_environment(d, "ZIRAN_WEB_TYPED")) {
    const char *requested = driver_environment(d, "ZIRAN_WEB_STOCK");
    if (requested && *requested) {
      zx_error(
          "incompatible web SDK runner; set ZIRAN_WEB_ENGINE=build for a source build");
    }
    return 0;
  }
  const char *dir = stock->directory;
  const char *assets = driver_environment(d, "ZIRAN_WEB_ASSETS");
  const char *preload = driver_environment(d, "ZIRAN_WEB_PREPARE_ASSETS");
  int archive = assets || (stock->prepare && preload && !strcmp(preload, "1"));
  const char *shell = archive ? "assets-shell-runner" : "shell-runner";
  const char *name = archive ? "assets-view-async-patterns" : "view-async-patterns";
  if (custom) {
    /* The runner embeds the service list and engine imports, never guest code.
       Keep mounted apps and request-dependent suspension choices distinct. */
    ZxSha256 hash = zx_sha256_begin();
    unsigned char flags[] = {p->view >= 0 && web_stock_mounted(p),
                             web_stock_suspends(&d->executor_waits, p)};
    zx_sha256_update(&hash, flags, sizeof flags);
    for (uint32_t i = 0; i < p->string_count; i++) {
      if (services[i]) {
        const ZxHeap *text = p->strings[i].heap;
        zx_sha256_update(&hash, text->text, text->length * sizeof *text->text);
        zx_sha256_update(&hash, "", 1);
      }
    }
    web_stock_descriptor(d, &hash, stock->natives ? stock->natives : "{}");
    web_stock_descriptor(d, &hash, stock->services ? stock->services : "{}");
    int zones = 0;
    for (size_t i = 0; i < d->web_features.heap->length; i++) {
      const ZxHeap *feature = d->web_features.heap->items[i].heap;
      zones |= feature->length == 8 && web_ascii_at(feature, 0, "zoneinfo");
    }
    char digest[65];
    zx_sha256_finish(hash, digest);
    name = suffix(d, zones ? "runner-zones-" : "runner-provider-", digest);
    if (archive) {
      name = suffix(d, "assets-", name);
    }
    if (stock->prepare) {
      parts->provider = name;
      return 0;
    }
  } else if (!web_stock_available(d, dir, shell)) {
    return 0;
  }
  if (!web_stock_available(d, dir, name)) {
    return 0;
  }
  WasmReader engine = web_stock_pack(d, dir, name, scratch, stock->services);
  WasmReader glue = wasm_chunk(&engine), wasm = wasm_chunk(&engine);
  WasmReader page =
      custom ? wasm_chunk(&engine) : web_stock_pack(d, dir, shell, NULL, NULL);
  if (custom) {
    web_stock_notices(d, scratch, name, &engine);
  }
  WasmReader html = wasm_chunk(&page), picker = wasm_chunk(&page),
             guest = wasm_chunk(&page);
  if (wasm_left(engine) || wasm_left(page) || !wasm_left(glue) || !wasm_left(wasm) ||
      !wasm_left(html) || !wasm_left(picker) || !wasm_left(guest)) {
    zx_error("invalid web SDK runner payload");
  }
  WasmBuffer entry = {0};
  if (assets) {
    web_assets(d, scratch, assets, &entry, 1);
    wasm_copy(&entry, guest.at, wasm_left(guest));
    guest = (WasmReader){entry.bytes, entry.bytes + entry.n};
  }
  DriverOutput files[] = {
      {driver_path(d, scratch, "native-module.mjs"), (const char *)glue.at,
       wasm_left(glue)},
      {driver_path(d, scratch, "index.html"), (const char *)html.at, wasm_left(html)},
      {driver_path(d, scratch, "main.js"), (const char *)picker.at, wasm_left(picker)},
      {driver_path(d, scratch, "guest.js"), (const char *)guest.at, wasm_left(guest)}};
  driver_publish(files, sizeof files / sizeof *files);
  free(entry.bytes);
  if (host_unlink(driver_path(d, scratch, "app.zx"))) {
    zx_error("cannot remove runner input image");
  }
  parts->stock_mode = 1;
  parts->stock_wasm = wasm.at;
  parts->stock_length = wasm_left(wasm);
  return 1;
}

static int web_stock(Driver *d, const WebStock *stock, const char *scratch,
                     ZxRuntime *image, WebParts *parts, const unsigned char *units,
                     int editing, const unsigned char *services) {
  const ZxProgram *p = &image->program;
  const char *directory = stock->directory;
  int view = p->view >= 0;
  int ahead = driver_environment(d, "ZIRAN_WEB_AOT") != NULL;
  if (driver_environment(d, "ZIRAN_WEB_RUNNER")) {
    if (ahead) {
      zx_error("ZIRAN_WEB_AOT requires a fixed C engine without a native profile");
    }
    return web_stock_runner(d, stock, scratch, parts, editing, p, services);
  }
  if (ahead && (editing || parts->graph || stock->opens ||
                driver_environment(d, "ZIRAN_WEB_TYPED") ||
                driver_environment(d, "ZIRAN_NATIVE_PROFILE") ||
                (view && web_stock_mounted(p)))) {
    zx_error("ZIRAN_WEB_AOT requires a fixed C engine without a native profile");
  }
  if (!parts->graph && driver_environment(d, "ZIRAN_WEB_DOCUMENT")) {
    zx_error("ZIRAN_WEB_DOCUMENT=runtime requires a browser document");
  }
  if (parts->graph) {
    int ready = web_stock_page(d, stock, scratch, p, parts, editing, services);
    const char *requested = driver_environment(d, "ZIRAN_WEB_STOCK");
    if (!ready && !stock->prepare && requested && *requested) {
      zx_error("incompatible web SDK document; set ZIRAN_WEB_ENGINE=build for a source "
               "build");
    }
    return ready;
  }
  int mounted = view && web_stock_mounted(p);
  if ((mounted && !stock->services) ||
      (!stock->services &&
       (parts->operations[ZX_OP_SERVICE] || parts->operations[ZX_OP_VALUE_SERVICE]))) {
    return 0;
  }
  /* Like buildWeb, a suspending stock engine interprets selected functions.
   * A plain synchronous engine can compile the entire numeric list directly. */
  const char *setting = driver_environment(d, "ZIRAN_WEB_WAITS");
  int no_waits = setting && !strcmp(setting, "0");
  int async = stock->opens || web_stock_async(parts, p);
  int waits = async && !no_waits;
  const char *typed = driver_environment(d, "ZIRAN_WEB_TYPED");
  int suspend = stock->services && web_stock_suspends(&d->executor_waits, p);
  for (size_t i = 0; i < d->web_features.heap->length; i++) {
    const ZxHeap *feature = d->web_features.heap->items[i].heap;
    suspend |= feature->length == 15 && web_ascii_at(feature, 0, "host-suspension");
  }
  /* A no-waits engine keeps async opcodes but traps instead of suspending.
     It needs a separate provider pack even for a plain console. */
  if (no_waits) {
    suspend = 0;
  }
  int provider = stock->natives || no_waits;
  if (ahead && waits && !suspend) {
    zx_error("ZIRAN_WEB_AOT cannot compile resumable calls");
  }
  int compiled = ahead || (units && (!waits || suspend) && !typed);
  if (stock->prepare && !provider && !compiled) {
    return 0;
  }
  int automatic = 0;
  if ((compiled && driver_environment(d, "ZIRAN_NATIVE_PROFILE")) ||
      (units && (!waits || suspend) && typed && strcmp(typed, "@selected"))) {
    return 0;
  }
  const char *kind = view ? "view" : "console";
  const char *name = async ? suffix(d, kind, "-async") : kind;
  if (editing || driver_patterns(d)) {
    name = suffix(d, name, "-patterns");
  }
  if (editing) {
    name = suffix(d, "preview-", name);
  }
  const char *assets = driver_environment(d, "ZIRAN_WEB_ASSETS");
  const char *preload = driver_environment(d, "ZIRAN_WEB_PREPARE_ASSETS");
  if (assets || (stock->prepare && preload && !strcmp(preload, "1"))) {
    name = suffix(d, "assets-", name);
  }
  if (provider || compiled) {
    /* Preserve registration and link order. The descriptor includes sources,
       include paths, features, files and ports. Zone data is pruned by use. */
    char digest[65];
    ZxSha256 hash = zx_sha256_begin();
    const char *start = stock->natives ? stock->natives : "{}";
    if (stock->services) {
      name = suffix(d, name, mounted ? "-services-mounted" : "-services");
      if (stock->opens) {
        name = suffix(d, name, "-images");
      }
      start = suffix(d, suffix(d, start, "\n"), stock->services);
      /* Registration order follows the service operands in string table order. */
      for (uint32_t i = 0; i < p->string_count; i++) {
        if (services[i]) {
          const ZxHeap *s = p->strings[i].heap;
          zx_sha256_update(&hash, s->text, s->length * sizeof *s->text);
          zx_sha256_update(&hash, "", 1);
        }
      }
      unsigned char locale = !!parts->builtins[ZX_BUILTIN_LOCALE];
      zx_sha256_update(&hash, &locale, 1);
    }
    if (suspend) {
      name = suffix(d, name, "-suspend");
    }
    if (no_waits) {
      zx_sha256_update(&hash, "no-waits", sizeof "no-waits");
    }
    web_stock_descriptor(d, &hash, start);
    ZxSha256 reusable = hash;
    const char *base = name;
    const char *variant = parts->zone ? "-zones-" : "-provider-";
    /* Selective LLVM bodies embed slots, constants and the image digest.
       Reuse them only for asset edits with an identical image and selection. */
    if (compiled) {
      name = suffix(d, name, ahead ? "-aot" : "-compiled");
      if (!ahead) {
        zx_sha256_update(&hash, units, p->function_count);
      }
      zx_sha256_update(&hash, d->web_image.data, d->web_image.length);
    }
    zx_sha256_finish(hash, digest);
    name = suffix(d, suffix(d, name, variant), digest);
    if (stock->prepare) {
      parts->provider = name;
      return 0;
    }
    /* Prefer a prepared image-specific engine. A numeric graph cannot suspend,
       even if its caller waits on a host service between calls. It can bind to
       the same provider without embedded LLVM units after an edit. */
    if (compiled && !ahead &&
        !package_exists(driver_path(d, directory, suffix(d, name, ".pack")))) {
      if (provider) {
        zx_sha256_finish(reusable, digest);
        name = suffix(d, suffix(d, base, variant), digest);
      } else {
        name = base;
      }
      automatic = 1;
    }
    if (!web_stock_available(d, directory, name)) {
      return 0;
    }
  }
  const char *shell = suffix(d, "shell-", kind);
  if (editing) {
    shell = suffix(d, "preview-", shell);
    if (assets) {
      shell = suffix(d, "assets-", shell);
    }
    /* Preview packs are optional and always include locale and pattern support. */
    if (!stock->services && !web_stock_available(d, directory, shell)) {
      return 0;
    }
  } else if (parts->builtins[ZX_BUILTIN_LOCALE]) {
    shell = suffix(d, shell, "-locale");
  }
  if (assets && !editing) {
    shell = suffix(d, "assets-", shell);
    if (!web_stock_available(d, directory, name)) {
      return 0;
    }
  }
  WasmBuffer direct = {0};
  if (automatic) {
    /* Decide eligibility before staging assets or opening the engine. A list
       with any nonnumeric root still belongs to the source compiler. */
    if (!web_typed(d, scratch, image, "@selected", units, &direct)) {
      const char *requested = driver_environment(d, "ZIRAN_WEB_STOCK");
      if (requested && *requested) {
        zx_error("unsupported compiled ZX function list; prepare this image or set "
                 "ZIRAN_WEB_ENGINE=build");
      }
      return 0;
    }
    compiled = 0;
  }
  WasmReader engine = web_stock_pack(d, directory, name, scratch, stock->services);
  WasmReader glue = wasm_chunk(&engine), wasm = wasm_chunk(&engine);
  WasmReader page = stock->services ? wasm_chunk(&engine)
                                    : web_stock_pack(d, directory, shell, NULL, NULL);
  unsigned hosted = stock->services ? wasm_byte(&page) : 0;
  if (hosted > 1) {
    zx_error("incompatible hosted web SDK service for %s", name);
  }
  WasmReader html = wasm_chunk(&page), before = wasm_chunk(&page),
             after = wasm_chunk(&page);
  if (stock->natives) {
    web_stock_notices(d, scratch, name, &engine);
  }
  /* Full runtime shells decode the view slot from each incoming image. */
  int indexed = view && !editing && !mounted && !d->web_window_adapter &&
                !(stock->opens && hosted);
  if (wasm_left(engine) || wasm_left(page) || !wasm_left(glue) || !wasm_left(wasm) ||
      !wasm_left(html) || !wasm_left(before) || (mounted && !hosted) ||
      !!wasm_left(after) != indexed) {
    zx_error("invalid web SDK payload for %s", name);
  }
  WasmBuffer script = {0};
  if (assets) {
    web_assets(d, scratch, assets, &script, 0);
  }
  int fixed_hosted_view = hosted && indexed;
  if (compiled || fixed_hosted_view) {
    char image_digest[65];
    zx_sha256_hex((const char *)d->web_image.data, d->web_image.length, image_digest);
    static const char start[] =
        "import zxCompiled from './native-module.mjs';\nzxCompiled.zxImage='";
    wasm_copy(&script, start, sizeof start - 1);
    wasm_copy(&script, image_digest, 64);
    wasm_copy(&script, "';\n", 3);
  }
  if (fixed_hosted_view) {
    web_stock_exports(&script, p);
  }
  if (typed && !web_typed(d, scratch, image, typed, units, &direct)) {
    zx_error("unsupported compiled ZX function: %s", typed);
  }
  if (direct.n) {
    wasm_copy(&script, direct.bytes, direct.n);
    free(direct.bytes);
    parts->values[ZX_PART_LIVE] = 1;
  }
  wasm_copy(&script, before.at, wasm_left(before));
  if (indexed) {
    char index[16];
    snprintf(index, sizeof index, "%d", p->view);
    wasm_copy(&script, index, strlen(index));
    wasm_copy(&script, after.at, wasm_left(after));
  }
  /* Unknown guest images can use every part, including the scheduler. */
  int whole = ahead || editing || suspend || stock->opens;
  unsigned char flags = whole ? 1 : compiled ? 0 : 4;
  for (uint32_t i = 0; !whole && i < p->string_count && !(flags & 8); i++) {
    const ZxHeap *text = p->strings[i].heap;
    for (size_t j = 0; j + 11 <= text->length; j++) {
      if (web_ascii_at(text, j, "ShadowRealm")) {
        flags |= 8;
        break;
      }
    }
  }
  parts->stock_mode = flags | (hosted && !whole ? 2 : 0);
  parts->stock_wasm = wasm.at;
  parts->stock_length = wasm_left(wasm);
  DriverOutput files[] = {
      {driver_path(d, scratch, "native-module.mjs"), (const char *)glue.at,
       wasm_left(glue)},
      {driver_path(d, scratch, "index.html"), (const char *)html.at, wasm_left(html)},
      {driver_path(d, scratch, "main.js"), (const char *)script.bytes, script.n}};
  driver_publish(files, sizeof files / sizeof *files);
  free(script.bytes);
  return 1;
}
#endif
