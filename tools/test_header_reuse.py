#!/usr/bin/env python3
"""Exercise immutable header tokens, live macro state and content invalidation."""

import json
import os
from pathlib import Path
import subprocess
import tempfile

from standalone import check_cc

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
            assert counters["c99.header.storage.bytes_reused"] >= guarded.stat().st_size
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

        # A call can straddle an include return. The next join reuses and
        # grows the same buffer before the parser sees the first declaration.
        (temporary / "start.h").write_text("enum { first_join = SUM(10,\n")
        (temporary / "next.h").write_text("enum { second_join = SUM(20,\n")
        source.write_text('#include <stdio.h>\n#define SUM(a,b) ((a)+(b))\n'
                          '#include "start.h"\n3) };\n#include "next.h"\n'
                          + '1' + '+1' * 150 + ') };\n'
                          'int main(void) { printf("%d %d\\n", first_join, second_join); return 0; }\n')
        assert shadow_output() == "13 171\n"

        # Exercise both inline and grown argument storage, including empty
        # spans, repeated expansion, nested commas and raw # / ## operands.
        source.write_text(r'''#include <stdio.h>
#define ZERO() 0
#define SUM(a,b) ((a)+(b))
#define TWICE(x) SUM(x,x)
#define PICK(a,b,c,d,e,f,g,h,i,j) TWICE(j)
#define TEXT(x) #x
#define CAT(a,b) a##b
#define VALUES(...) { __VA_ARGS__ }
#define N 7
int main(void) {
  int vN = 12;
  int values[] = VALUES(1,2,3,4,5,6,7,8,9,SUM(10,11));
  printf("%s:%s:%d:%d:%d\n", TEXT(), TEXT(N), CAT(v,N), values[9],
         PICK(,2,,4,5,6,7,8,9,SUM(N,1+2+3+4+5+6+7+8+9+ZERO())));
  return 0;
}
''')
        assert shadow_output() == ":N:12:21:104\n"
        source.write_text('#define ID(x) x\nint n = ID(42;\n')
        failure = subprocess.run([str(COMPILER), "check", str(source)], capture_output=True,
                                 env=dict(env, ZIRAN_COMPILER_PROFILE="0"), text=True)
        assert failure.returncode and "unterminated invocation of macro ID" in failure.stderr

        # Guard skips must agree with a live directive walk and native C,
        # including re-entry after undef and envelopes with active tails/else.
        (temporary / "outer-else.h").write_text(
            "#ifndef OUTER\n#define OUTER\nenum { outer = 2 };\n#else\n"
            "#define ALTERNATE 13\n#endif\n")
        (temporary / "tail.h").write_text(
            "#ifndef TAIL\n#define TAIL\nenum { prefix = 5 };\n#endif\n"
            "enum { NAME = VALUE };\n")
        (temporary / "reenter.h").write_text(
            "#ifndef REENTER\n#define REENTER\n#if 1\nenum { NAME = VALUE };\n#endif\n"
            "#undef REENTER\n#endif\n")
        (temporary / "nested.h").write_text(
            "#ifndef NESTED\n#define NESTED\n#if 0\n#error inactive\n"
            "#elif 1\nenum { nested = 17 };\n#else\n#error inactive\n#endif\n#endif\n")
        source.write_text('''#include <stdio.h>
#include "outer-else.h"
#include "outer-else.h"
#define NAME first_tail
#define VALUE 19
#include "tail.h"
#undef NAME
#undef VALUE
#define NAME second_tail
#define VALUE 23
#include "tail.h"
#undef NAME
#undef VALUE
#define NAME first_reentry
#define VALUE 29
#include "reenter.h"
#undef NAME
#undef VALUE
#define NAME second_reentry
#define VALUE 31
#include "reenter.h"
#include "nested.h"
#include "nested.h"
int main(void) {
  printf("%d %d %d %d %d %d %d %d\\n", outer, ALTERNATE, prefix,
         first_tail, second_tail, first_reentry, second_reentry, nested);
  return 0;
}
''')
        native = temporary / "native"
        subprocess.run([*check_cc(), "-std=c99", str(source),
                        "-o", str(native)], check=True, timeout=45)
        expected = subprocess.check_output([str(native)], text=True, timeout=45)
        images = []
        for enabled in ("0", "1"):
            result = subprocess.run([str(COMPILER), "build", str(source), "-o", str(image)],
                                    env=dict(env, ZIRAN_C99_HEADER_GUARDS=enabled),
                                    capture_output=True, text=True, check=True, timeout=45)
            counters = {r["phase"]: r["count"] for r in json.loads(result.stderr)["records"]}
            hits = counters.get("c99.header.guard.hits", 0)
            assert hits > 0 if enabled == "1" else hits == 0
            output = subprocess.check_output([str(COMPILER), "run", str(image)],
                                            env=dict(env, ZIRAN_COMPILER_PROFILE="0"),
                                            text=True, timeout=45)
            assert output == expected, (enabled, output, expected)
            images.append(image.read_bytes())
        assert images[0] == images[1], "guard skip changed the portable image"

        # Probe reuse within one live arena with the real lexer. Only retained
        # helper/lexer sections are linked, so no driver or runtime is involved.
        fixture = temporary / "content.c"
        fixture.write_text(r'''#include "frontends/c99/preproc.c"
#include <assert.h>
#include <stdarg.h>
_Noreturn void zx_error(const char *format, ...) { (void)format; abort(); }
int main(void) {
  Frontend f = {0}; C99 c = {.frontend = &f}; size_t n, m;
  const CTok *a = header_tokens(&c, "same.h", "alpha", 5, &n, NULL);
  assert(n == 1 && !strcmp(a[0].text, "alpha"));
  const CTok *b = header_tokens(&c, "same.h", "bravo", 5, &m, NULL);
  assert(m == 1 && a != b && !strcmp(b[0].text, "bravo"));
  assert(header_tokens(&c, "same.h", "alpha", 5, &m, NULL) == a);
  assert(header_tokens(&c, "other.h", "alpha", 5, &m, NULL) != a);
  CTok copy = a[0]; copy.hideset = (CHide *)&c;
  assert(!a[0].hideset && !strcmp(a[0].file, "same.h"));
  assert(header_tokens(&c, "same.h", "alpha", 5, &m, NULL) == a);
  assert(copy.hideset != a[0].hideset);
  /* Check storage identity and same-size changes across read boundaries
     inside one live frontend, including a tail after the changed block. */
  char data[24577];
  memset(data, ' ', sizeof data);
  struct C99HeaderTokens cached = {.path = "blocks.h", .text = data,
                                   .length = sizeof data, .next = f.c99_headers};
  f.c99_headers = &cached;
  FILE *stream = tmpfile();
  assert(stream && fwrite(data, 1, sizeof data, stream) == sizeof data);
  rewind(stream);
  size_t length;
  assert(read_header(&c, stream, cached.path, sizeof data, &length) == data);
  assert(length == sizeof data);
  size_t offsets[] = {0, 8191, 8192, 8193, 16384, sizeof data - 1};
  for (size_t k = 0; k < sizeof offsets / sizeof *offsets; k++) {
    size_t at = offsets[k];
    assert(!fseek(stream, (long)at, SEEK_SET) && fputc('x', stream) == 'x');
    rewind(stream);
    char *changed = read_header(&c, stream, cached.path, sizeof data, &length);
    assert(changed != data && length == sizeof data && !changed[length]);
    assert(changed[at] == 'x' && data[at] == ' ');
    changed[at] = ' ';
    assert(!memcmp(changed, data, sizeof data));
    assert(!fseek(stream, (long)at, SEEK_SET) && fputc(' ', stream) == ' ');
  }
  fclose(stream);
  f.c99_headers = cached.next;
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
  /* int, agc and bed hash to the same slot. Replacing a name must never
     change an earlier token or evict a keyword. */
  const char *words = "int agc agc bed int agc \\u03B1 α __zx_value";
  c.count = 0;
  c99_lex(&c, "words.c", words, strlen(words));
  assert(c.count == 9 && c.tokens[0].kind == C_KW_INT && c.tokens[4].kind == C_KW_INT);
  assert(c.tokens[1].kind == C_TOK_NAME && c.tokens[1].text == c.tokens[2].text);
  assert(!strcmp(c.tokens[1].text, "agc") && !strcmp(c.tokens[3].text, "bed"));
  assert(!strcmp(c.tokens[5].text, "agc") && !strcmp(c.tokens[6].text, "α"));
  assert(c.tokens[6].text == c.tokens[7].text && c.tokens[8].kind == C_KW_VALUE);
  /* Rewind a dirty buffer, retain its prefix and grow beyond the old end. */
  char many[601];
  memset(many, ';', 600);
  many[600] = 0;
  c.count = 1;
  memset(c.tokens + 1, 0xa5, (c.capacity_tokens - 1) * sizeof *c.tokens);
  c99_lex(&c, "more.c", many, 600);
  assert(c.count == 601 && c.tokens[0].kind == C_KW_INT);
  for (size_t i = 1; i < c.count; i++) {
    CTok *t = &c.tokens[i];
    assert(t->kind == ';' && !t->hideset && !t->literal_kind && !t->value.integer);
    assert(t->column == i - 1);
  }
  c.count = 0;
  const char *wide = "  L\"word\"";
  c99_lex(&c, "wide.c", wide, strlen(wide));
  assert(c.count == 1 && c.tokens[0].column == 2 && c.tokens[0].literal_kind == C_INT);
  assert(c.tokens[0].value.quoted->length == 7);
  assert(!memcmp(c.tokens[0].value.quoted->spelling, wide + 2, 7));
  free(c.tokens);

  const char *ts = "( \\u0061 123 1_234 12_3n 0xF_Fn ?. (";
  Source input = {"tokens.ts", ts, strlen(ts), &f.arena};
  Lexer lexer = {.source = &input};
  const char *expected[] = {"(", "a", "123", "1_234", "123", "0xFF", "?.", "("};
  const char *first = NULL;
  for (size_t i = 0; i < sizeof expected / sizeof *expected; i++) {
    lex_next(&lexer);
    if (!i) first = lexer.token.text;
    assert(lexer.token.text_length == strlen(expected[i]));
    assert(!strcmp(lexer.token.text, expected[i]));
  }
  assert(lexer.token.text == first && !f.arena.diagnostics);
  c99_free_headers(&f);
  assert(!f.c99_headers);
  source_free(&f.arena);
  return 0;
}
''')
        executable = temporary / "content"
        compiler_root = ROOT / "src/compiler"
        subprocess.run([*check_cc(), "-std=gnu11", "-O1", "-ffunction-sections",
                        "-fdata-sections", "-Wl,--gc-sections", "-I", str(compiler_root),
                        "-I", str(ROOT / "src"), str(fixture),
                        str(compiler_root / "frontends/c99/lexer.c"), str(compiler_root / "core/arena.c"),
                        str(compiler_root / "frontends/typescript/lexer.c"),
                        str(compiler_root / "frontends/typescript/parser.c"),
                        str(compiler_root / "semantics/binding/interface.c"),
                        str(compiler_root / "core/diagnostics.c"),
                        str(compiler_root / "core/profile.c"), "-o", str(executable)], check=True)
        result = subprocess.run([str(executable)], env=env, capture_output=True, text=True, check=True)
        counters = {r["phase"]: r["count"] for r in json.loads(result.stderr)["records"]}
        assert counters["c99.header.lex.hits"] == 2
        assert counters["c99.header.lex.misses"] == 3
    print("header reuse: macros, guards, overlays, same-size edits, shadowing and live-arena bytes passed")


if __name__ == "__main__":
    main()
