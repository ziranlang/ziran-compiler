/* Run in an empty temporary directory with ZIRAN_PS_BINDINGS unset. */
#include "../ps_bindings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void zx_error(const char *message, ...) {
  fputs(message, stderr);
  abort();
}

static Arena arena;
static Source script = {"sample.ps", "", 0, &arena};

static void write_descriptor(const char *text) {
  FILE *file = fopen("sample.ps.bindings", "wb");
  assert(file && fputs(text, file) >= 0 && !fclose(file));
}

static void reject(const char *text) {
  write_descriptor(text);
  jmp_buf trap;
  arena.trial = &trap;
  arena.trial_silent = 1;
  if (!setjmp(trap)) {
    ps_bindings_load(&script);
    fprintf(stderr, "accepted malformed descriptor %s\n", text);
    abort();
  }
  arena.trial = NULL;
  source_free(&arena);
}

int main(void) {
  assert(!ps_bindings_load(&script));
  write_descriptor(" # providers\r\n\nIMPORT Sensor.Read(Integer, var Boolean):Real = "
                   "./Sensor.ts#readValue;\r\nexport OnSample()");
  PsBinding *b = ps_bindings_load(&script);
  assert(b && !strcmp(b->name, "sensor.read") && !strcmp(b->symbol, "readValue"));
  assert(!strcmp(b->module, "./Sensor.ts") && !strcmp(b->result, "real"));
  assert(!strcmp(b->params->type, "integer") && !b->params->reference);
  assert(!strcmp(b->params->next->type, "boolean") && b->params->next->reference);
  assert(!b->params->next->next);
  b = b->next;
  assert(b && !strcmp(b->name, "onsample") && !strcmp(b->symbol, "OnSample"));
  assert(!b->params && !b->module && !b->result && !b->next);
  source_free(&arena);
  reject("type T = ");
  reject("type T = Integer; {$I other.ps}");
  reject("type T = Integer;\ntype t = Real;");
  reject("export Foo()\nexport FOO()");
  reject("import A.B(var) = ./p.ts#f");
  reject("import A.B(Integer,) = ./p.ts#f");
  reject("import A.B() = ./p.ts'#f");
  reject("import A.B() = ./p.ts#f();");
  reject("import A.B() = ./p.ts");
  reject("export A.B()");
  reject("export OnTick() = x");
  assert(!remove("sample.ps.bindings"));
  return 0;
}
