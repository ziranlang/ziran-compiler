/* CPython 3.13.5 Lib/site.py setquit and setcopyright (PSF license).
 * Reuse the Python classes, including their stdin handling and page cache. */
enum {
  SITE_QUIT = 1,
  SITE_EXIT = 2,
  SITE_COPYRIGHT = 4,
  SITE_CREDITS = 8,
  SITE_LICENSE = 16,
  SITE_ALL = 31
};

static unsigned site_builtin(const char *id) {
  if (!strcmp(id, "quit")) {
    return SITE_QUIT;
  }
  if (!strcmp(id, "exit")) {
    return SITE_EXIT;
  }
  if (!strcmp(id, "copyright")) {
    return SITE_COPYRIGHT;
  }
  if (!strcmp(id, "credits")) {
    return SITE_CREDITS;
  }
  if (!strcmp(id, "license")) {
    return SITE_LICENSE;
  }
  return 0;
}

/* The same license must be available without the SDK on the target. */
static void emit_license(Python *p) {
  const char *root =
      p->compiler_root && *p->compiler_root ? p->compiler_root : getenv("ZIRAN_ROOT");
  if (!root || !*root) {
    source_error(p->source, 0, "Python: no SDK root for license text");
  }
  const char *path = join(p, root, "/modules/python/", "LICENSE-CPython.txt");
  size_t length;
  const char *data = python_input(p, path, &length);
  emit(p, "'");
  size_t start = 0;
  for (size_t i = 0; i < length; i++) {
    unsigned char c = data[i];
    if (c == '\'' || c == '\\' || c < 32) {
      emit(p, "%.*s\\x%02x", (int)(i - start), data + start, (unsigned)c);
      start = i + 1;
    }
  }
  emit(p, "%.*s'", (int)(length - start), data + start);
}

static void install_site_builtins(Python *p) {
  PyModule *site = find_module(p, "_sitebuiltins");
  emit(p, "const $site=$import($module%u);\n", site->id);
  if (p->site_builtins & SITE_QUIT) {
    emit(p, "$builtinScope.quit=$site._quitter('quit');\n");
  }
  if (p->site_builtins & SITE_EXIT) {
    emit(p, "$builtinScope.exit=$site._quitter('exit');\n");
  }
  if (p->site_builtins & SITE_COPYRIGHT) {
    emit(p, "$builtinScope.copyright=$site._Printer('copyright',$sys_copyright());\n");
  }
  if (p->site_builtins & SITE_CREDITS) {
    emit(p, "$builtinScope.credits=$site._credits();\n");
  }
  if (p->site_builtins & SITE_LICENSE) {
    emit(p, "$site._license_text=");
    emit_license(p);
    emit(p, ";$builtinScope.license=$site._Printer('license',$site._license_text);\n");
  }
}
