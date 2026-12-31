/* Static websites need only their verified ZX resources. Share the ownership
   record with tools/web/site.ts so adding or removing scripts is reversible. */
#include "zx/numeric_views.h"

typedef struct {
  const char *route;
  const ZxResource *resource;
  const char *previous;
} WebRoute;

static int web_route_order(const void *a, const void *b) {
  return strcmp(((const WebRoute *)a)->route, ((const WebRoute *)b)->route);
}

static WebRoute *web_route(WebRoute *routes, size_t count, const char *name) {
  WebRoute key = {.route = name};
  return bsearch(&key, routes, count, sizeof *routes, web_route_order);
}

static void web_sort_routes(WebRoute *routes, size_t count) {
  qsort(routes, count, sizeof *routes, web_route_order);
  for (size_t i = 1; i < count; i++) {
    if (!strcmp(routes[i - 1].route, routes[i].route)) {
      zx_error("Invalid website resource reference: %s", routes[i].route);
    }
  }
}

/* Check every component, including old routes to be removed, before staging
   any files. A pre-existing identical file does not become ours. */
static const char *web_route_path(Driver *d, const char *directory, const char *name,
                                  WebRoute *files, size_t count, char digest[65]) {
  const char *target = directory;
  const char *part = name;
  for (;;) {
    const char *end = part + strcspn(part, "/\\:");
    size_t n = end - part;
    if (!n || (n == 1 && *part == '.') || (n == 2 && !memcmp(part, "..", 2)) ||
        (*end && *end != '/')) {
      zx_error("Invalid website path: %s", name);
    }
    if (*end && web_route(files, count, source_text(&d->arena, name, end - name))) {
      zx_error("Conflicting website path: %s", name);
    }
    target = driver_path(d, target, source_text(&d->arena, part, n));
    HostFileInfo info;
    int exists = !host_stat(target, 0, &info);
    if ((!exists && errno != ENOENT) ||
        (exists && info.kind != (*end ? HOST_DIRECTORY : HOST_FILE))) {
      zx_error("Conflicting website path: %s", name);
    }
    if (!*end) {
      if (exists) {
        size_t length;
        const char *bytes = host_map_regular(target, &length);
        if (!bytes) {
          zx_error("cannot read website output %s", target);
        }
        zx_sha256_hex(bytes, length, digest);
        host_unmap(bytes, length);
      }
      return target;
    }
    part = end + 1;
  }
}

static ZxValue web_site_manifest(ZxRuntime *r, const ZxResource *index) {
  const char *data = (const char *)index->bytes;
  ZxValue text = zx_utf8_bytes(r, data, index->length);
  size_t length;
  char *encoded = zx_to_utf8_bytes(r, text, &length);
  int valid = length == index->length && !memcmp(encoded, data, length);
  free(encoded);
  if (!valid) {
    zx_error("invalid UTF-8 in website index");
  }
  return compiler_json_read(r, text, "website");
}

/* Generate only parser entry stubs. frontend_website_scripts has checked
   IDs, roles and module exports against the final graph. */
static size_t web_site_scripts(Driver *d, WebRoute *files, ZxValue entries,
                               WasmReader runtime) {
  ZxResource *resources =
      source_alloc(&d->arena, (entries.heap->length + 1) * sizeof *resources);
  resources[0] =
      (ZxResource){.bytes = (unsigned char *)runtime.at, .length = wasm_left(runtime)};
  files[0] = (WebRoute){.route = "_zx/runtime.js", .resource = resources};
  size_t count = 1;
  for (size_t i = 0; i < entries.heap->length; i++) {
    ZxValue row = entries.heap->items[i];
    if (row.type != ZX_ARRAY || row.heap->length != 3) {
      zx_error("invalid website script record");
    }
    ZxValue id = row.heap->items[0];
    const char *role = package_string(d->runtime, &d->arena, row.heap->items[2],
                                      "website script role");
    if (strcmp(role, "tag") && strcmp(role, "module")) {
      continue;
    }
    char *name = source_alloc(&d->arena, 40), *body = source_alloc(&d->arena, 96);
    snprintf(name, 40, "_zx/%llu.js", (unsigned long long)id.number);
    int length =
        snprintf(body, 96, "globalThis[Symbol.for(\"ziran.website\")](%llu);\n",
                 (unsigned long long)id.number);
    resources[count] =
        (ZxResource){.bytes = (unsigned char *)body, .length = (size_t)length};
    files[count] = (WebRoute){.route = name, .resource = resources + count};
    count++;
  }
  return count;
}

static void web_write_site(Driver *d, const char *output, const char *record,
                           ZxValue manifest, WasmReader runtime) {
  ZxRuntime *r = d->runtime;
  const ZxProgram *p = &r->program;
  ZxValue routes = package_field(r, manifest, "files");
  if (routes.type != ZX_ARRAY || !routes.heap->length ||
      package_field(r, manifest, "bindings").type != ZX_ARRAY) {
    zx_error("Missing website entry document or bindings");
  }
  const char *slash = strrchr(output, '/');
  if (!slash || !slash[1]) {
    zx_error("invalid web output: %s", output);
  }
  const char *directory = source_text(&d->arena, output, slash + 1 - output);
  const char *entry = suffix(d, slash + 1, ".html");
  ZxValue previous = zx_array(r, NULL, 0);
  if (package_exists(record)) {
    size_t length;
    const char *data = driver_read(d, record, &length);
    previous = compiler_json_read(r, zx_utf8_bytes(r, data, length), record);
    if (previous.type != ZX_ARRAY) {
      zx_error("invalid website record %s", record);
    }
  }
  size_t count = routes.heap->length, old_count = previous.heap->length;
  ZxValue entries = package_field(r, manifest, "scripts");
  size_t capacity = count + 1 + (runtime.at ? entries.heap->length + 1 : 0);
  WebRoute *files = source_alloc(&d->arena, (capacity + old_count) * sizeof *files);
  WebRoute *old = files + capacity;
  int alias = 1;
  for (size_t i = 0; i < count + old_count; i++) {
    ZxValue pair = i < count ? routes.heap->items[i] : previous.heap->items[i - count];
    if (pair.type != ZX_ARRAY || pair.heap->length != 2) {
      zx_error("Invalid website resource record");
    }
    const char *name =
        package_string(r, &d->arena, pair.heap->items[0], "website route");
    ZxValue value = pair.heap->items[1];
    if (i >= count) {
      const char *hash = package_string(r, &d->arena, value, "website digest");
      if (strlen(hash) != 64 || strspn(hash, "0123456789abcdef") != 64) {
        zx_error("invalid website digest for %s", name);
      }
      old[i - count] = (WebRoute){.route = name, .previous = hash};
      continue;
    }
    if (value.type != ZX_NUMBER ||
        !(value.number >= 0 && value.number < p->resource_count - 1) ||
        value.number != (uint32_t)value.number || !strncmp(name, "_zx/", 4)) {
      zx_error("Invalid website resource reference");
    }
    const ZxResource *resource = p->resources + (uint32_t)value.number;
    if (!strcmp(resource->mime, "text/javascript") ||
        (!i && strcmp(resource->mime, "text/html"))) {
      zx_error("Invalid website resource type: %s", name);
    }
    files[i] = (WebRoute){.route = name, .resource = resource};
    if (!strcmp(name, entry)) {
      if (resource != files[0].resource) {
        zx_error("Website output name collides with another page: %s", entry);
      }
      alias = 0;
    }
  }
  if (alias) {
    files[count++] = (WebRoute){.route = entry, .resource = files[0].resource};
  }
  if (runtime.at) {
    count += web_site_scripts(d, files + count, entries, runtime);
  }
  web_sort_routes(files, count);
  web_sort_routes(old, old_count);
  DriverOutput *writes = source_alloc(&d->arena, (count + 1) * sizeof *writes);
  const char **remove = source_alloc(&d->arena, (old_count + 1) * sizeof *remove);
  size_t changed = 0, obsolete = 0;
  ZxValue next = zx_array(r, NULL, 0);
  for (size_t i = 0; i < count + old_count; i++) {
    const WebRoute *file = i < count ? files + i : old + (i - count);
    const char *name = file->route;
    if (!file->resource && web_route(files, count, name)) {
      continue;
    }
    char current[65] = {0};
    const char *path = web_route_path(d, directory, name, files, count, current);
    if (!file->resource) {
      if (!strcmp(current, file->previous)) {
        remove[obsolete++] = path;
      }
      continue;
    }
    const WebRoute *prior = web_route(old, old_count, name);
    int owned = prior && !strcmp(current, prior->previous);
    const char *bytes = (const char *)file->resource->bytes;
    size_t length = file->resource->length;
    char hash[65];
    zx_sha256_hex(bytes, length, hash);
    if (strcmp(current, hash)) {
      if (*current && !owned) {
        zx_error("Website output would overwrite an unrelated file: %s", name);
      }
      writes[changed++] = (DriverOutput){path, bytes, length};
    } else if (!owned) {
      continue;
    }
    ZxValue fields[] = {zx_utf8(r, name), zx_utf8(r, hash)};
    zx_set(r, next, zx_number(next.heap->length), zx_array(r, fields, 2));
  }
  size_t length;
  char *json = zx_to_utf8_bytes(r, compiler_json_write(r, next, record), &length);
  if (changed) {
    driver_publish(writes, changed);
  }
  for (size_t i = 0; i < obsolete; i++) {
    if (host_unlink(remove[i])) {
      zx_error("cannot remove website output %s", remove[i]);
    }
  }
  driver_publish(&(DriverOutput){record, json, length}, 1);
  free(json);
}

/* The SDK supplies both sides of a quoted string. Only the base64 alphabet
   and a delimiter enter it, including for script names containing quotes. */
static void web_site_encoded(ZxRuntime *r, WasmBuffer *body, const unsigned char *data,
                             size_t length) {
  ZxValue bytes = zx_numeric_array(r, ZX_TA_U8, data, length);
  size_t size;
  char *text = zx_to_utf8_bytes(r, zx_view_base64(r, bytes), &size);
  wasm_copy(body, text, size);
  free(text);
}

static WasmReader web_site_shell(Driver *d, WasmReader pack, CompilerImage image,
                                 const ZxResource *index, WasmBuffer *body) {
  WasmReader before = wasm_chunk(&pack), after = wasm_chunk(&pack);
  if (wasm_left(pack) || !wasm_left(before) || !wasm_left(after) ||
      before.end[-1] != '"' || *after.at != '"') {
    zx_error("invalid website image slot");
  }
  wasm_copy(body, before.at, wasm_left(before));
  web_site_encoded(d->runtime, body, image.data, image.length);
  wasm_copy(body, ".", 1);
  web_site_encoded(d->runtime, body, index->bytes, index->length);
  wasm_copy(body, after.at, wasm_left(after));
  return (WasmReader){body->bytes, body->bytes + body->n};
}

static const char *web_site_key(Driver *d, const ZxResource *index,
                                CompilerImage image) {
  char digest[65];
  zx_sha256_hex((const char *)index->bytes, index->length, digest);
  ZxSha256 hash = zx_sha256_begin();
  zx_sha256_update(&hash, digest, 64);
  zx_sha256_update(&hash, image.data, image.length);
  zx_sha256_finish(hash, digest);
  return suffix(d, "website-", digest);
}

static int web_site(Driver *d, const char *output, const char *record,
                    const char *scratch) {
  const char *ahead = driver_environment(d, "ZIRAN_WEB_AOT");
  if (ahead && !strcmp(ahead, "1")) {
    zx_error("WebAssembly AOT requires an application image, received a website");
  }
  const ZxProgram *p = &d->runtime->program;
  const ZxResource *index = &p->resources[p->resource_count - 1];
  ZxValue manifest = web_site_manifest(d->runtime, index);
  ZxValue entries = package_field(d->runtime, manifest, "scripts");
  if (entries.type != ZX_ARRAY) {
    zx_error("rebuild this website from HTML to compile page scripts into ZX");
  }
  const char *engine = driver_environment(d, "ZIRAN_WEB_ENGINE");
  int source = engine && !strcmp(engine, "build");
  WasmReader runtime = {0};
  WasmBuffer body = {0};
  if (entries.heap->length) {
    /* The encoder may reorder slots and add descriptors. Extract scripts
       from the same verified bytes for HTML and already-built ZX inputs. */
    ZxRuntime linked = {0};
    zx_load(&linked, d->web_image.data, d->web_image.length);
    Arena arena = {0};
    ZxProgram scripts = frontend_website_scripts(&arena, &linked);
    CompilerImage image = zx_encode_graph(&scripts, NULL, zx_void());
    source_free(&arena);
    compiler_dispose(&linked);
    zx_raise_runtime(d->runtime);
    const char *directory =
        source || driver_environment(d, "ZIRAN_WEB_PREPARE_PROVIDER")
            ? NULL
            : web_stock_directory(d, &(WebStock){0});
    if (directory) {
      int reusable = driver_environment(d, "ZIRAN_WEB_DOCUMENT") != NULL;
      const char *name = reusable ? "runtime-website" : web_site_key(d, index, image);
      if (web_stock_available(d, directory, name)) {
        WasmReader pack = web_stock_pack(d, directory, name, NULL, NULL);
        if (reusable) {
          runtime = web_site_shell(d, pack, image, index, &body);
        } else {
          runtime = wasm_chunk(&pack);
          if (!wasm_left(runtime) || wasm_left(pack)) {
            zx_error("invalid website SDK payload for %s", name);
          }
        }
      }
    }
    if (!runtime.at) {
      driver_publish_image(driver_path(d, scratch, "scripts.zx"), image);
      source = 1;
    }
    free(image.data);
  }
  if (source) {
    return 0;
  }
  web_write_site(d, output, record, manifest, runtime);
  free(body.bytes);
  return 1;
}
