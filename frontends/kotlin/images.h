/* Bundled drawables. A package combines files from several folders, while the
 * loader resolves imports from the entry. Keep the real path until the package
 * is assembled, then write it relative to the entry source. */
static Text declared_image(Parser *p, size_t position, Text literal) {
  size_t size = strlen(literal);
  Text path = fmt(p, "%.*s", (int)size - 2, literal + 1);
  if (size < 3 || strpbrk(path, "\\$")) {
    source_error(p->src, position, "zxImage requires a plain file path");
  }
  if (*path != '/') {
    const char *slash = strrchr(p->src->path, '/');
    if (slash) {
      path = fmt(p, "%.*s%s", (int)(slash - p->src->path) + 1, p->src->path, path);
    }
  }
  char *resolved = host_realpath(path);
  if (!resolved) {
    source_error(p->src, position, "bundled image does not exist: %s", path);
  }
  Text result = source_text(p->src->arena, resolved, strlen(resolved));
  free(resolved);
  return result;
}

static Text relative_image(Parser *p, Text path) {
  char *entry = host_realpath(p->src->path);
  if (!entry) {
    source_error(p->src, 0, "source does not exist");
  }
  size_t common = 0;
  for (size_t i = 0; entry[i] && entry[i] == path[i]; i++) {
    if (entry[i] == '/') {
      common = i + 1;
    }
  }
  Text result = path + common;
  int nested = 0;
  for (const char *c = entry + common; *c; c++) {
    if (*c == '/') {
      result = fmt(p, "../%s", result);
      nested = 1;
    }
  }
  free(entry);
  return nested ? result : fmt(p, "./%s", result);
}
