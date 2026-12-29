#include "../ps_lexer.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void zx_error(const char *message, ...) {
  (void)message;
  abort();
}

int main(void) {
  Arena arena = {0};
  const char text[] = "{$EVENT evtTick:Step} {$ifdef off}{$CMD hidden:Ignored}"
                      "{$endif} (*$command run: Play *) {$cmd stop:Finish}";
  Source s = {"directives.ps", text, sizeof text - 1, &arena};
  size_t n;
  PsToken *t = ps_lex(&s, &n);
  assert(n == 3 && t[0].kind == PS_EVENT && t[0].start == 0);
  assert(!strcmp(t[0].text, "evtTick:Step") && t[0].text_length == 12);
  assert(t[1].kind == PS_COMMAND && !strcmp(t[1].text, "run: Play"));
  assert(t[2].kind == PS_COMMAND && !strcmp(t[2].text, "stop:Finish"));
  source_free(&arena);
  return 0;
}
