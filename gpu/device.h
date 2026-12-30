#ifndef ZIRAN_GPU_DEVICE_H
#define ZIRAN_GPU_DEVICE_H
#include <stddef.h>
#include <stdint.h>

/* Only ziran-compile for Linux can use a GPU so far, and ZIRAN_NO_GPU leaves it out.
 * Without ZIRAN_GPU the C files of this folder are empty but for build.c, and nothing
 * may call them. */
#if defined(__linux__) && !defined(__ANDROID__) && !defined(ZX_PORTABLE) &&            \
    !defined(ZIRAN_NO_GPU)
#define ZIRAN_GPU 1
#endif

/* Compute work on a GPU through Vulkan 1.3, for `ziran build --gpu` alone.
 * libvulkan.so.1 is loaded by gpu_open, so a normal build neither links nor opens it.
 *
 *   char reason[GPU_REASON];
 *   GpuDevice *gpu = gpu_open(NULL, reason);          NULL: say reason and stop
 *   GpuProgram *program = gpu_program(gpu, &gpu_example_shader, NULL, 0);
 *   GpuBuffer *data = gpu_buffer(gpu, bytes);
 *   gpu_stage(gpu, "example");
 *   gpu_write(gpu, data, 0, input, bytes);
 *   gpu_dispatch(gpu, program, &data, 1, &push, sizeof push, groups);
 *   gpu_read(gpu, data, 0, output, bytes);
 *   if (!gpu_submit(gpu)) { say gpu_error(gpu) and stop }
 *   gpu_close(gpu);
 *
 * The first failure stays: later calls do nothing, the functions that return a pointer
 * return NULL and accept NULL, and gpu_submit returns 0. One check after gpu_submit
 * therefore covers everything recorded before it. A device belongs to one thread. */

typedef struct GpuDevice GpuDevice;
typedef struct GpuBuffer GpuBuffer;
typedef struct GpuProgram GpuProgram;

enum {
  GPU_REASON = 512,     /* bytes of the reason gpu_open writes */
  GPU_BUFFERS = 16,     /* most buffers of one program */
  GPU_PUSH_BYTES = 128, /* most bytes of push constants, which every GPU offers */
  GPU_CONSTANTS = 8     /* most specialization constants of one program */
};

/* A compiled shader. tools/gpu-shaders.py writes these from gpu/shaders/NAME.comp into
 * gpu/shaders/NAME.h as gpu_NAME_shader. Its storage buffers are set 0, bindings 0 to
 * buffers - 1. */
typedef struct {
  const char *name;
  const uint32_t *words; /* SPIR-V */
  size_t word_count;
  uint32_t buffers;
  uint32_t push_bytes;
  /* Runs in full subgroups of exactly GpuInfo.subgroup_size invocations. Its
     local_size_x must then be a multiple of that size. */
  uint32_t subgroups;
} GpuShader;

typedef struct {
  char name[256], driver[256];
  int software;           /* a processor pretending to be a GPU, such as llvmpipe */
  uint32_t subgroup_size; /* 64 on AMD RX 570, 32 on NVIDIA; a power of two */
  uint32_t group_count;   /* most workgroups of one dispatch in x */
  uint32_t group_size;    /* most invocations of one workgroup, and in x */
  uint32_t shared_bytes;  /* most shared memory of one workgroup */
  uint64_t buffer_bytes;  /* most bytes of one buffer */
  uint64_t memory_bytes;  /* the GPU's own memory */
} GpuInfo;

/* Opens the most capable GPU, or the one whose name contains `name`, ignoring case.
 * The environment's ZIRAN_GPU names one when `name` is NULL. A software device is used
 * only when it is named. Returns NULL and writes the reason when there is none. */
GpuDevice *gpu_open(const char *name, char reason[GPU_REASON]);
void gpu_close(GpuDevice *);
const GpuInfo *gpu_info(const GpuDevice *);
/* What failed first, or NULL. */
const char *gpu_error(const GpuDevice *);
/* Fails the device from a caller, such as when a result makes no sense. */
void gpu_fail(GpuDevice *, const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

/* Memory of the GPU, not cleared. Offsets and sizes below are multiples of four. A
 * buffer may be released as soon as the steps that use it are recorded. gpu_close
 * releases what is left. */
GpuBuffer *gpu_buffer(GpuDevice *, size_t bytes);
/* Coherent transfer source for streaming uploads. Only write ranges that
 * submitted work cannot read. Release as for gpu_buffer. */
GpuBuffer *gpu_upload_buffer(GpuDevice *, size_t bytes, unsigned char **mapped);
size_t gpu_buffer_bytes(const GpuBuffer *);
void gpu_release(GpuDevice *, GpuBuffer *);

/* Prepares a shader. `constants` sets its specialization constants 0 to count - 1. Keep
 * the program: preparing one is slow. It lives until gpu_close. */
GpuProgram *gpu_program(GpuDevice *, const GpuShader *, const uint32_t *constants,
                        uint32_t count);

/* The rest records work, which gpu_submit runs. Each step sees the finished memory of
 * all steps recorded before it. */

/* Names the following steps in gpu_timings. The text must outlive the device. */
void gpu_stage(GpuDevice *, const char *name);
/* Copies the data at once, so that the caller may change it afterwards. */
void gpu_write(GpuDevice *, GpuBuffer *, size_t offset, const void *data, size_t bytes);
/* Fills `data` before gpu_submit returns. */
void gpu_read(GpuDevice *, GpuBuffer *, size_t offset, void *data, size_t bytes);
void gpu_fill(GpuDevice *, GpuBuffer *, size_t offset, size_t bytes, uint32_t word);
void gpu_copy(GpuDevice *, GpuBuffer *from, size_t from_offset, GpuBuffer *to,
              size_t to_offset, size_t bytes);
/* Runs `groups` workgroups in x. The buffers are the shader's bindings in order. */
void gpu_dispatch(GpuDevice *, GpuProgram *, GpuBuffer *const *buffers, uint32_t count,
                  const void *push, size_t push_bytes, uint32_t groups);
/* Runs as many workgroups as three words (x, y, z) at `offset` of `groups` say when the
 * step starts. An earlier step may write them. */
void gpu_dispatch_indirect(GpuDevice *, GpuProgram *, GpuBuffer *const *buffers,
                           uint32_t count, const void *push, size_t push_bytes,
                           GpuBuffer *groups, size_t offset);
/* Between on = 1 and on = 0, steps do not wait for one another, only for the steps
 * before on = 1. They must not touch the same memory unless all of them only read. */
void gpu_together(GpuDevice *, int on);
/* Runs the recorded steps and waits for them. Returns 0 after a failure. */
int gpu_submit(GpuDevice *);
/* Run independent host work after submission and before waiting. It must
 * return normally, never call the device and never touch in-flight data. */
int gpu_submit_with(GpuDevice *, void (*prepare)(void *), void *context);

/* Time by stage, in the order the stages first ran. The device adds its own stages:
 * "open", "programs" (preparing shaders), "copy in", "wait" (gpu_submit until the GPU
 * is done) and "copy out". Steps of a stage have GPU time only. */
typedef struct {
  const char *name;
  uint64_t host_ns; /* on this computer's processor */
  uint64_t gpu_ns;  /* on the GPU, 0 when its queue has no clock */
  uint32_t runs;    /* steps, or calls of "open", "programs" and "wait" */
} GpuTiming;

const GpuTiming *gpu_timings(const GpuDevice *, size_t *count);
#endif
