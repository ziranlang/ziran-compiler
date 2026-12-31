#ifndef ZIRAN_GPU_X86_H
#define ZIRAN_GPU_X86_H
#include "../codegen/encode.h"
#include "device.h"

#ifdef ZIRAN_GPU
/* Machine code for x86-64 Linux from the functions of a ZX image, written on the GPU.
 *
 *   X86Plan *plan = x86_plan(program, selected);         on the processor
 *   X86Code code;
 *   if (!x86_generate(gpu, plan, &code)) { say gpu_error(gpu) and stop }
 *   x86_object(file, plan, &code, image, digest, app_root);
 *   x86_report(stderr, plan);
 *
 * The object takes the place of the one that LLVM makes: zx/compiled.c finds its
 * functions in zx_bodies. A function without machine code has no entry there, so the
 * runtime interprets it, and the plan counts it by its reason. */

/* The words that shaders read. shaders/x86_layout.glsl says what they mean. */
typedef struct {
  uint32_t *words;
  size_t count, capacity;
} X86Words;

typedef struct {
  const char *reason;
  uint32_t functions;
} X86Skipped;

enum { X86_REASONS = 64 };

typedef struct {
  const ZxProgram *program;
  const char *body_cache;
  X86Words items, functions;
  /* Constants and operands that the code reads, a part of the code section. */
  X86Words data;
  uint32_t register_count;
  uint32_t line;   /* in the source, of the next item */
  uint32_t *heads; /* For each function of the image its place here plus one, or 0. */
  /* And 1 for dynamic values. Pure leaves can still omit the runtime frame. */
  unsigned char *dynamic;
  uint32_t place_count; /* Fields that code remembers the place of. */
  X86Skipped skipped[X86_REASONS];
  uint32_t reason_count;
} X86Plan;

typedef struct {
  uint32_t *words;
  size_t bytes;
  uint32_t *entries; /* Function offsets followed by the end of the main code, before
                        cold paths. */
} X86Code;

/* The push constants of every shader of this stage. */
typedef struct {
  uint32_t first, count, mode, item_count, code_base, data_base;
} X86Push;

/* SELECTED has a byte for each function to compile. When it is NULL, that is every one
 * but the starts of modules, which run once. */
X86Plan *x86_plan(const ZxProgram *, const unsigned char *selected);
void x86_plan_free(X86Plan *);
uint32_t x86_data_base(void);
uint32_t x86_code_base(const X86Plan *);
int x86_generate(GpuDevice *, const X86Plan *, X86Code *);
void x86_code_free(X86Code *);
/* Says how many functions have machine code, how many do not, and why. */
void x86_report(FILE *, const X86Plan *);
/* Writes a relocatable ELF object with the code, the image and its tables. */
void x86_object(FILE *, const X86Plan *, const X86Code *, CompilerImage,
                const char *digest, const char *app_root);
/* A NULL app_root builds an AOT library with every body and no embedded image. */
void x86_native(GpuDevice *, const ZxProgram *, CompilerImage, const char *app_root,
                const char *object, const char *body_cache);
#endif
#endif
