/* The machine code stage of `ziran build --target native --gpu`. See x86.h. */
#include "x86.h"
#ifdef ZIRAN_GPU
#include "../../zx/heap.h"
#include "../../zx/sha256.h"
#include "../codegen/native/native_emit.h"
#include "build.h"
#include <stdlib.h>
#include <string.h>

void x86_native(GpuDevice *gpu, const ZxProgram *program, CompilerImage image,
                const char *app_root, const char *object, const char *body_cache) {
#ifndef __x86_64__
  zx_error("--gpu writes machine code for x86-64 only");
#endif
  char digest[65];
  zx_sha256_hex((const char *)image.data, image.length, digest);
  unsigned char *selected;
  if (app_root) {
    selected = compiler_native_selection(program, digest);
  } else {
    /* AOT binds every body, including one-shot module initializers. */
    selected = malloc((size_t)program->function_count + 1);
    if (!selected) {
      zx_error("out of memory");
    }
    memset(selected, 1, program->function_count);
  }
  X86Plan *plan = x86_plan(program, selected);
  plan->body_cache = body_cache;
  free(selected);
  X86Code code;
  x86_generate(gpu, plan, &code);
  gpu_build_check(gpu);
  FILE *out = zx_open_output(NULL, object);
  x86_object(out, plan, &code, image, digest, app_root);
  zx_finish_output(out);
  x86_report(stderr, plan);
  x86_code_free(&code);
  x86_plan_free(plan);
}
#else
typedef int x86_build_unused;
#endif
