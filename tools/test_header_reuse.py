#!/usr/bin/env python3
"""Exercise immutable header tokens, live macro state and content invalidation."""

import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / "build/ziran-compile"


def main():
    with tempfile.TemporaryDirectory(prefix="compiler-headers-", dir=os.environ.get("TMPDIR")) as folder:
        temporary = Path(folder)
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=str(temporary / "cache"),
                   ZIRAN_COMPILER_PROFILE="1")
        header = temporary / "value.h"
        header.write_text('#include "empty.h"\n#line 42 "logical.h"\nenum { NAME = VALUE };\n')
        (temporary / "empty.h").write_text("")
        guarded = temporary / "guarded.h"
        guarded.write_text("#ifndef ONCE\n#define ONCE\nenum { guarded = 3 };\n#endif\n")
        source = temporary / "main.c"
        source.write_text('''#include <stdio.h>
#define HEADER "value.h"
#define NAME first
#define VALUE 7
#include HEADER
#undef NAME
#undef VALUE
#define NAME second
#define VALUE 9
#include "value.h"
#include "guarded.h"
#include "guarded.h"
int main(void) { printf("%d %d %d\\n", first, second, guarded); return 0; }
''')
        image = temporary / "main.zx"

        def build(overlays=None):
            command = [str(COMPILER), "build", str(source), "--target", "zx", "-o", str(image)]
            if overlays is not None:
                command.append("--overlay-stdin")
            result = subprocess.run(command, input=json.dumps(overlays) if overlays is not None else None,
                                    env=env, capture_output=True, text=True, check=True)
            profile = json.loads(result.stderr)
            counters = {r["phase"]: r["count"] for r in profile["records"]}
            assert counters["c99.header.lex.hits"] >= 2
            assert counters["c99.header.lex.misses"] >= 3
            subprocess.run([str(COMPILER), "inspect", str(image)], env=env, capture_output=True, check=True)
            output = subprocess.check_output([str(COMPILER), "run", str(image)],
                                             env=dict(env, ZIRAN_COMPILER_PROFILE="0"), text=True)
            return image.read_bytes(), output

        baseline, output = build()
        assert output == "7 9 3\n", output
        changed = header.read_text().replace("VALUE", "VALUE+2")
        _, output = build({str(header): changed})
        assert output == "9 11 3\n", output
        assert build()[0] == baseline
        # Same length, same restored timestamp: filesystem metadata is no key.
        stamp = header.stat()
        header.write_text(header.read_text().replace("VALUE", "   11"))
        os.utime(header, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
        assert header.stat().st_size == stamp.st_size
        _, output = build()
        assert output == "11 11 3\n", output

        # A newly present relative include must shadow the SDK header.
        shadow = temporary / "stdbool.h"
        source.write_text('#include <stdio.h>\n#include "stdbool.h"\n'
                          'int main(void) { printf("%d\\n", true); return 0; }\n')
        def shadow_output():
            subprocess.run([str(COMPILER), "build", str(source), "-o", str(image)],
                           env=dict(env, ZIRAN_COMPILER_PROFILE="0"), capture_output=True, check=True)
            return subprocess.check_output([str(COMPILER), "run", str(image)],
                                           env=dict(env, ZIRAN_COMPILER_PROFILE="0"), text=True)
        assert shadow_output() == "1\n"
        shadow.write_text("#define true 13\n")
        assert shadow_output() == "13\n"

        # Probe reuse within one live arena with the real lexer. Only retained
        # helper/lexer sections are linked, so no driver or runtime is involved.
        fixture = temporary / "content.c"
        fixture.write_text('''#include "frontends/c99/preproc.c"
#include <assert.h>
#include <stdarg.h>
_Noreturn void zx_error(const char *format, ...) { (void)format; abort(); }
_Noreturn void source_error(Source *s, size_t at, const char *format, ...) {
  (void)s; (void)at; (void)format; abort();
}
int main(void) {
  Frontend f = {0}; C99 c = {.frontend = &f}; size_t n, m;
  const CTok *a = header_tokens(&c, "same.h", "alpha", 5, &n);
  assert(n == 1 && !strcmp(a[0].text, "alpha"));
  const CTok *b = header_tokens(&c, "same.h", "bravo", 5, &m);
  assert(m == 1 && a != b && !strcmp(b[0].text, "bravo"));
  assert(header_tokens(&c, "same.h", "alpha", 5, &m) == a);
  assert(header_tokens(&c, "other.h", "alpha", 5, &m) != a);
  CTok copy = a[0]; copy.hideset = (CHide *)&c;
  assert(!a[0].hideset && !strcmp(a[0].file, "same.h"));
  assert(header_tokens(&c, "same.h", "alpha", 5, &m) == a);
  assert(copy.hideset != a[0].hideset);
  /* Exercise every multibyte punctuator, including overlapping prefixes,
     and a final single byte with no available lookahead. */
  const char *ops = "%:%: <: :> <% %> %: <<= >>= ... -> ++ -- << >> && || "
                    "== != <= >= += -= *= /= %= &= |= ^= ## >";
  c99_lex(&c, "operators.c", ops, strlen(ops));
  assert(c.count == 30 && c.tokens[29].kind == '>');
  for (size_t i = 0; i < c.count; i++) {
    size_t length = strcspn(ops, " ");
    assert(c.tokens[i].length == length && !memcmp(c.tokens[i].text, ops, length));
    ops += length;
    if (*ops) ops++;
  }
  assert(!*ops);
  free(c.tokens);
  source_free(&f.arena);
  return 0;
}
''')
        executable = temporary / "content"
        compiler_root = ROOT / "src/compiler"
        subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-O1", "-ffunction-sections",
                        "-fdata-sections", "-Wl,--gc-sections", "-I", str(compiler_root),
                        "-I", str(ROOT / "src"), str(fixture),
                        str(compiler_root / "frontends/c99/lexer.c"), str(compiler_root / "core/arena.c"),
                        str(compiler_root / "core/profile.c"), "-o", str(executable)], check=True)
        result = subprocess.run([str(executable)], env=env, capture_output=True, text=True, check=True)
        counters = {r["phase"]: r["count"] for r in json.loads(result.stderr)["records"]}
        assert counters["c99.header.lex.hits"] == 2
        assert counters["c99.header.lex.misses"] == 3
    print("header reuse: macros, guards, overlays, same-size edits, shadowing and live-arena bytes passed")


if __name__ == "__main__":
    main()
