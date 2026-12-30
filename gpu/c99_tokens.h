#ifndef ZIRAN_GPU_C99_TOKENS_H
#define ZIRAN_GPU_C99_TOKENS_H
#include "../frontends/c99/c99.h"
#include "device.h"

/* Splits C text into tokens on the GPU, with exactly the tokens of c99_lex.
 *
 * c99_lex joins continued lines and replaces trigraphs first, because tokens point into
 * that text. The GPU then finds where each token starts, how many lines lie before it,
 * and which tokens are spelled alike. The processor decodes each spelling once, with
 * the code of c99_lex, so values, kinds and errors have one definition. */

typedef struct C99Gpu C99Gpu;

typedef C99Text C99GpuText;

/* Below this many bytes the GPU saves a millisecond at best (AMD RX 570, NVIDIA RTX
 * 5060 Ti). Above it takes half the time of c99_lex for C that repeats its names, and
 * longer for tables of strings, because c99_lex still decodes each different spelling.
 */
enum { C99_GPU_BYTES = 1 << 20 };

/* The first text prepares the shaders. `chunk` is the bytes that one invocation reads,
 * or 0 for the usual size. */
C99Gpu *c99_gpu_open(GpuDevice *, uint32_t chunk);
void c99_gpu_close(C99Gpu *);
/* The most bytes of text that one c99_gpu_split takes. */
size_t c99_gpu_limit(const C99Gpu *);
/* Finds the tokens of several texts at once. Their characters must stay until the last
 * c99_gpu_tokens. Returns 0 after a failure. */
int c99_gpu_split(C99Gpu *, const C99GpuText *, size_t count);
/* Appends the tokens of one of these texts to `c`, whose line and file serve errors.
 * Returns 0, without a token, for a text that ends inside quotes or a comment. Ask for
 * the texts in order. */
int c99_gpu_tokens(C99Gpu *, C99 *c, size_t text, const char *path);
/* Writes for each token of the last split, of all texts together, the number of the
 * bracket that belongs to it, or UINT32_MAX for other tokens and for brackets without
 * a partner. Brackets nest whatever their shape, and two of different shapes are no
 * pair. Returns 0 after a failure. */
int c99_gpu_pair(C99Gpu *, uint32_t *pairs);
size_t c99_gpu_split_tokens(const C99Gpu *);
/* The number of the first token after those of the last c99_gpu_tokens. */
size_t c99_gpu_next_token(const C99Gpu *);
/* Split joined translation units together. The threshold applies to their sum.
 * Each unit gets its own token array and file coordinates. */
void c99_gpu_batch(C99BatchInput *, size_t count);
/* Makes c99_lex use the GPU for texts of at least `bytes`, until c99_gpu_close. */
void c99_gpu_serve(C99Gpu *, size_t bytes);
/* For `ziran build --gpu`: serves batches and single texts of C99_GPU_BYTES or
 * more. ZIRAN_GPU_C99_BYTES sets both thresholds. c99_gpu_finish reports totals. */
void c99_gpu_start(GpuDevice *);
void c99_gpu_finish(void);
#endif
