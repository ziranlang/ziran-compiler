/* Exercise the loader's option reader directly, independent of which checker
 * consumes a particular option. Run in a private temporary directory. */
#include "../semantics/binding/modules.c"
#include <assert.h>
#include <stdarg.h>

_Noreturn void zx_error(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  abort();
}

static void check(const char *entry, const char *config, int strict, int nulls,
                  int js) {
  if (config) {
    FILE *file = fopen("tsconfig.json", "wx");
    assert(file);
    if (fputs(config, file) < 0 || fclose(file)) {
      abort();
    }
  }
  ImportCache cache = {0};
  Frontend f = {.entry_dir = ".", .import_cache = &cache};
  typescript_options(&f, entry);
  assert(f.arena.strict_null_checks == nulls);
  assert(f.arena.no_implicit_any == strict);
  assert(f.arena.no_implicit_this == strict);
  assert(f.arena.check_js == js);
  source_free(&f.arena);
  if (config && remove("tsconfig.json")) {
    abort();
  }
}

static void script_names(void) {
  Arena arena = {0};

  const struct {
    const char *source, *output;
    unsigned kind;
  } cases[] = {
      {"lib/main.ts", "lib/main.js", SCRIPT_TYPED},
      {"view.tsx", "view.js", SCRIPT_TYPED},
      {"view.jsx", "view.js", SCRIPT_JSX},
      {"lib/main.mts", "lib/main.mjs", SCRIPT_TYPED},
      {"lib/main.cts", "lib/main.cjs", SCRIPT_TYPED},
      {"lib/main.mjs", "lib/main.mjs", SCRIPT_MJS},
      {"lib/main.cjs", "lib/main.cjs", SCRIPT_COMMONJS},
      {"main.js", "main.js", SCRIPT_JS},
      {"package://example/view.tsx", "package://example/view.js", SCRIPT_TYPED},
      {"src.ts/no-suffix", "src.ts/no-suffix", 0},
      {"logic.c", "logic.c", 0}};

  for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
    assert(frontend_script_kind(cases[i].source) == cases[i].kind);
    assert(!strcmp(frontend_script_output(&arena, cases[i].source), cases[i].output));
  }
  source_free(&arena);
}

int main(void) {
  script_names();
  const char *entries[] = {"main.ts",  "main.js",  "main.tsx", "main.cts",
                           "main.mts", "main.jsx", "main.mjs", "main.cjs"};
  for (size_t i = 0; i < sizeof entries / sizeof *entries; i++) {
    const char *entry = entries[i];
    check(entry, NULL, 1, 1, 0);
    check(entry, "{}", 1, 1, 0);
    check(entry, "{\"compilerOptions\":{\"checkJs\":true}}", 1, 1, 1);
    check(entry, "{\"compilerOptions\":{\"strict\":false}}", 0, 0, 0);
    check(entry, "{\"compilerOptions\":{\"strictNullChecks\":false}}", 1, 0, 0);
    check(entry, "{\"compilerOptions\":{\"strict\":true,\"strictNullChecks\":false}}",
          1, 0, 0);
    check(entry, "{\"compilerOptions\":{\"strictNullChecks\":false,\"strict\":true}}",
          1, 0, 0);
    check(entry,
          "{\"compilerOptions\":{\"strictNullChecks\":true,\"strict\":false,"
          "\"checkJs\":true}}",
          0, 1, 1);
    check(entry,
          "{\"compilerOptions\":{\"strict\":false,\"checkJs\":true,"
          "\"strictNullChecks\":true}}",
          0, 1, 1);
    check(entry,
          "{\"strictNullChecks\":false,\"compilerOptions\":{\"plugins\":[{"
          "\"strictNullChecks\":false}],\"nested\":{\"strict\":false}},\"other\":{"
          "\"strictNullChecks\":false}}",
          1, 1, 0);
    check(entry,
          "{\"compilerOptions\":{/* flags "
          "*/\"strict\":false,\"nested\":{\"strictNullChecks\":true},}}",
          0, 0, 0);
  }
  puts("TypeScript compiler option checks passed");
  return 0;
}
