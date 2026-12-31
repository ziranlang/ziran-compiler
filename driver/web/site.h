/* Static websites need only their verified ZX resources. Share the ownership
   record with tools/web/site.ts so adding or removing scripts is reversible. */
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

static void web_static_site(Driver *d, const char *output, const char *record,
                            ZxValue manifest) {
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
  WebRoute *files = source_alloc(&d->arena, (count + 1 + old_count) * sizeof *files);
  WebRoute *old = files + count + 1;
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
