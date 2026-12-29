/* Link with ps_lexer.c, core/arena.c and core/diagnostics.c. Run in an empty
 * temporary directory with a subdirectory named parts. Run again with
 * ZIRAN_PS_INCLUDE=.. to exercise entry-relative lookup and shared includes. */
#include "../ps_lexer.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void zx_error(const char *message, ...) {
  fputs(message, stderr);
  abort();
}

static Arena arena;

static void reject(const char *text) {
  jmp_buf trap;
  arena.trial = &trap;
  arena.trial_silent = 1;
  if (!setjmp(trap)) {
    Source s = {"main.ps", text, strlen(text), &arena};
    size_t n;
    ps_lex(&s, &n);
    fprintf(stderr, "accepted %s\n", text);
    abort();
  }
  arena.trial = NULL;
  source_free(&arena);
}

static void fixture(const char *path, const char *text) {
  FILE *f = fopen(path, "wb");
  assert(f);
  assert(fputs(text, f) >= 0);
  assert(!fclose(f));
}

int main(void) {
  const char *dir = getenv("ZIRAN_PS_INCLUDE");
  if (dir && *dir) {
    assert(!strcmp(dir, ".."));
    fixture("shared.inc", "Foo {$I local.inc} {$I 'nested.inc'}");
    fixture("local.inc", "Wrong");
    fixture("parts/local.inc", "Correct");
    fixture("nested.inc", "Bar");
    const char input[] = "{$I shared.inc} {$I local.inc}";
    Source entry = {"parts/main.ps", input, sizeof input - 1, &arena};
    size_t count;
    PsToken *tokens = ps_lex(&entry, &count);
    assert(count == 4 && !strcmp(tokens[0].text, "foo"));
    assert(!strcmp(tokens[0].source->path, "parts/../shared.inc"));
    assert(!strcmp(tokens[1].text, "correct") && !strcmp(tokens[3].text, "correct"));
    assert(!strcmp(tokens[1].source->path, "parts/local.inc"));
    assert(!strcmp(tokens[2].source->path, "parts/../nested.inc"));
    assert(tokens[2].start == 0 && tokens[2].end == 3);
    source_free(&arena);
    puts("Pascal Script shared includes passed");
    return 0;
  }
  fixture("parts/one.inc",
          "{$ifdef ok}\r\nFoo_1 := (*$include 'two.inc'*) {$undef Ok}{$endif}");
  fixture("parts/two.inc", "\xef\xbb\xbf$Fe");
  const char text[] =
      "{$DEFINE OK}{$i parts/one.inc}{$ifdef ok}{$i absent}{$ifndef "
      "no}bad{$else}bad{$endif}{$else}//x\r\n"
      "{a} (*b*) 1..9 1.25E-2 'can''t'#0#$E9#128512'!' '' <> <= >= {$endif} End.";
  Source s = {"main.ps", text, sizeof text - 1, &arena};
  size_t n;
  PsToken *t = ps_lex(&s, &n);
  assert(n == 14);
  assert(t[0].kind == TOK_NAME && !strcmp(t[0].text, "foo_1"));
  assert(!strcmp(t[0].source->path, "parts/one.inc") && t[0].start == 13 &&
         t[0].end == 18);
  assert(!strcmp(t[1].text, ":="));
  assert(!strcmp(t[2].source->path, "parts/two.inc") && t[2].start == 3 &&
         t[2].end == 6);
  assert(t[2].kind == TOK_NUMBER && t[2].number == 254 && !strcmp(t[2].text, "$Fe"));
  assert(t[3].number == 1 && t[4].kind == TOK_OPERATOR && !strcmp(t[4].text, "..") &&
         t[5].number == 9);
  assert(t[6].number == 0.0125 && !strcmp(t[6].text, "1.25E-2"));
  const char decoded[] = "can't\0\xc3\xa9\xf0\x9f\x98\x80!";
  assert(t[7].kind == TOK_STRING && t[7].text_length == sizeof decoded - 1 &&
         !memcmp(t[7].text, decoded, sizeof decoded));
  assert(t[8].kind == TOK_STRING && !t[8].text_length);
  assert(!strcmp(t[9].text, "<>") && !strcmp(t[10].text, "<=") &&
         !strcmp(t[11].text, ">="));
  assert(!strcmp(t[12].text, "end") && t[12].source == &s && !strcmp(t[13].text, "."));
  assert(t[n].kind == TOK_END && t[n].start == s.length && t[n].end == s.length &&
         t[n].source == &s);
  source_free(&arena);
  fixture("parts/loop.inc", "{$i loop.inc}");
  const char *bad[] = {"{$i parts/loop.inc}",
                       "{$i missing.inc}",
                       "{$i}",
                       "{$ifdef x}",
                       "{$else}",
                       "{$endif}",
                       "{$ifdef x}{$else}{$else}{$endif}",
                       "{$define 1}",
                       "{$unknown}",
                       "{",
                       "(*",
                       "'x\n'",
                       "'",
                       "#",
                       "#$",
                       "#$d800",
                       "#1114112",
                       "$",
                       "$gf",
                       "1e-",
                       "1e999",
                       "123x",
                       "?"};
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    reject(bad[i]);
  }
  char many[512];
  memset(many, '+', sizeof many);
  s.text = many;
  s.length = sizeof many;
  t = ps_lex(&s, &n);
  assert(n == sizeof many && t[511].start == 511 && t[n].kind == TOK_END);
  source_free(&arena);
  puts("Pascal Script lexer passed");
  return 0;
}
