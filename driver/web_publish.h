/* Publish a staged browser host, a shared host directory or a prepared SDK
   pack with the current application's image. Names in text are replaced in
   one pass over the original bytes, never over already renamed references. */
typedef struct {
  const char *original, *name, *data;
  size_t length, size;
  int mode;
} WebFile;

static const char *web_name(Driver *d, const char *stem, const char *file) {
  if (!strcmp(file, "index.html")) {
    return suffix(d, stem, ".html");
  }
  if (!strcmp(file, "main.js")) {
    return suffix(d, stem, ".js");
  }
  if (!strcmp(file, "native-module.wasm")) {
    return suffix(d, stem, ".wasm");
  }
  if (!strcmp(file, "app.zx")) {
    return suffix(d, stem, "-web.zx");
  }
  return suffix(d, suffix(d, stem, "-"), file);
}

static int web_word(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '_' || c == '.' || c == '-';
}

static void web_text(const char *path, const char *bytes, size_t size,
                     const WebFile *files, size_t count) {
  FILE *out = host_tmpfile();
  if (!out) {
    zx_error("cannot stage web text %s", path);
  }
  size_t start = 0;
  for (size_t i = 0; i < size;) {
    if (i && web_word(bytes[i - 1])) {
      i++;
      continue;
    }
    size_t j = 0;
    for (; j < count; j++) {
      const WebFile *ref = &files[j];
      if (bytes[i] == ref->original[0] && ref->length <= size - i &&
          (i + ref->length == size || !web_word(bytes[i + ref->length])) &&
          !memcmp(bytes + i, ref->original, ref->length)) {
        if (fwrite(bytes + start, 1, i - start, out) != i - start ||
            fputs(ref->name, out) == EOF) {
          zx_error("cannot rewrite web references in %s", path);
        }
        i += ref->length;
        start = i;
        break;
      }
    }
    if (j == count) {
      i++;
    }
  }
  char *text = NULL;
  size_t length = 0;
  if (fwrite(bytes + start, 1, size - start, out) != size - start ||
      host_stream_finish(out, &text, &length)) {
    zx_error("cannot finish web text %s", path);
  }
  driver_publish(&(DriverOutput){path, text, length}, 1);
  free(text);
}

static size_t web_position(ZxValue value, size_t limit) {
  if (value.type != ZX_NUMBER || !(value.number >= 0 && value.number <= limit) ||
      (double)(size_t)value.number != value.number) {
    zx_error("invalid preview SDK artifact range");
  }
  return (size_t)value.number;
}

static void publish_web(Driver *d, const char *output, const char *folder,
                        const char *record, const EditorHost *host) {
  ZxRuntime *r = d->runtime;
  const char *slash = strrchr(output, '/');
  if (!slash || !slash[1]) {
    zx_error("invalid web output: %s", output);
  }
  const char *stem = slash + 1;
  const char *directory = source_text(&d->arena, output, stem - output);
  char **names = NULL;
  size_t count;
  if (host->payload) {
    if (host->plan.type != ZX_ARRAY || !host->plan.heap->length) {
      zx_error("invalid preview SDK artifact list");
    }
    count = host->plan.heap->length;
  } else {
    int n = host_list(folder, &names);
    if (n <= 0) {
      zx_error("cannot list web artifacts in %s", folder);
    }
    count = (size_t)n;
  }
  /* Cached hosts never own the app image. Standalone runners omit it. */
  WebFile *files = source_alloc(&d->arena, (count + 1) * sizeof *files);
  for (size_t i = 0; i < count; i++) {
    WebFile *file = &files[i];
    *file = (WebFile){0};
    if (host->payload) {
      ZxValue row = host->plan.heap->items[i];
      if (row.type != ZX_ARRAY || row.heap->length != 4) {
        zx_error("invalid preview SDK artifact");
      }
      ZxValue *fields = row.heap->items;
      file->original = package_string(r, &d->arena, fields[0], "web artifact");
      file->mode = (int)web_position(fields[1], 0777);
      size_t offset = web_position(fields[2], host->size);
      file->size = web_position(fields[3], host->size - offset);
      file->data = host->payload + offset;
    } else {
      file->original = names[i];
    }
    if (!*file->original || strpbrk(file->original, "/\\\r\n") ||
        !strcmp(file->original, ".") || !strcmp(file->original, "..")) {
      zx_error("invalid web artifact name: %s", file->original);
    }
  }
  if (host->rows) {
    files[count++] = (WebFile){.original = "app.zx"};
  }
  ZxValue manifest = zx_array(r, NULL, 0);
  for (size_t i = 0; i < count; i++) {
    files[i].length = strlen(files[i].original);
    files[i].name = web_name(d, stem, files[i].original);
    for (size_t j = 0; j < i; j++) {
      if (!strcmp(files[i].name, files[j].name)) {
        zx_error("duplicate web output: %s", files[i].name);
      }
    }
    zx_array_push(r, manifest, zx_utf8(r, files[i].name));
  }
  char key[65];
  zx_sha256_hex(output, strlen(output), key);
  const char *project = d->project_root ? d->project_root : d->root;
  const char *cache = package_project_cache(&d->arena, project);
  const char *owned =
      driver_path(d, driver_path(d, cache, "web-artifacts"), suffix(d, key, ".json"));
  ZxValue previous =
      package_exists(owned) ? package_json(r, &d->arena, owned) : zx_array(r, NULL, 0);
  if (previous.type != ZX_ARRAY) {
    zx_error("invalid web artifact record: %s", owned);
  }
  FILE *stamps = NULL;
  if (record) {
    stamps = host_tmpfile();
    if (!stamps || host->length < 4 ||
        memcmp(host->rows + host->length - 4, "end\n", 4) ||
        fwrite(host->rows, 1, host->length - 4, stamps) != host->length - 4) {
      zx_error("cannot start preview record %s", record);
    }
  }
  driver_directory(output);
  for (size_t i = 0; i < count; i++) {
    WebFile *file = &files[i];
    const char *path = driver_path(d, directory, file->name);
    if (!strcmp(file->original, "app.zx")) {
      driver_publish_image(path, d->web_image);
      continue;
    }
    const char *ext = strrchr(file->original, '.');
    const char *source = file->data ? NULL : driver_path(d, folder, file->original);
    if (ext && (!strcmp(ext, ".js") || !strcmp(ext, ".mjs") || !strcmp(ext, ".html"))) {
      const char *bytes =
          file->data ? file->data : host_map_regular(source, &file->size);
      if (!bytes) {
        zx_error("cannot read web artifact %s", source);
      }
      web_text(path, bytes, file->size, files, count);
      if (source) {
        host_unmap(bytes, file->size);
      }
    } else if (file->data) {
      driver_publish(&(DriverOutput){path, file->data, file->size}, 1);
      if (host_mode(path, file->mode)) {
        zx_error("cannot set web artifact mode %s", path);
      }
    } else if (host_copy(source, path, 1)) {
      zx_error("cannot copy web artifact %s to %s", source, path);
    }
    if (stamps) {
      HostFileInfo st;
      if (host_stat(path, 1, &st) ||
          fprintf(stamps, "%lld %lld %s\n", (long long)st.changed_ns,
                  (long long)st.size, path) < 0) {
        zx_error("cannot record web artifact %s", path);
      }
    }
  }
  for (size_t i = 0; i < previous.heap->length; i++) {
    const char *old =
        package_string(r, &d->arena, previous.heap->items[i], "web artifact");
    size_t n = strlen(stem);
    if (strncmp(old, stem, n) || (old[n] != '-' && old[n] != '.') ||
        strpbrk(old, "/\\")) {
      zx_error("invalid web artifact record: %s", owned);
    }
    size_t j = 0;
    while (j < count && strcmp(old, files[j].name)) {
      j++;
    }
    if (j == count && host_unlink(driver_path(d, directory, old)) && errno != ENOENT) {
      zx_error("cannot remove obsolete web artifact %s", old);
    }
  }
  size_t length;
  char *json =
      zx_to_utf8_bytes(r, compiler_json_write(r, manifest, "web artifacts"), &length);
  write_preview_record(d, owned, json, length);
  free(json);
  if (stamps) {
    char *text = NULL;
    if (fputs("end\n", stamps) == EOF || host_stream_finish(stamps, &text, &length)) {
      zx_error("cannot finish preview record %s", record);
    }
    write_preview_record(d, record, text, length);
    free(text);
  }
  if (names) {
    for (size_t i = 0; i < count - (host->rows != NULL); i++) {
      free(names[i]);
    }
    free(names);
  }
}
