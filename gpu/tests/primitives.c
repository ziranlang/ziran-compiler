/* Compares the GPU's prefix sum, compaction and sort with plain C.
 *
 *   primitives [--items N] [--time]
 *
 * ZIRAN_GPU names the device. tools/test_gpu_device.py builds and runs this. */
#include "../primitives.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { GUARD = 8 }; /* words after the data that nothing may change */

static const uint32_t MARK = 0xdeadbeef;

static GpuDevice *gpu;
static GpuPrimitives *primitives;
static uint32_t state = 2463534242u;
static unsigned checks;

static uint32_t next_random(void) {
  state ^= state << 13;
  state ^= state >> 17;
  return state ^= state << 5;
}

static void *words(size_t count) {
  void *memory = calloc(count ? count : 1, 4);
  if (!memory) {
    fputs("no memory\n", stderr);
    exit(1);
  }
  return memory;
}

typedef enum {
  RANDOM,
  ZERO,
  ONES,
  FULL,
  RISING,
  FALLING,
  FEW,
  SPARSE,
  PATTERNS
} Pattern;

static const char *const pattern_names[] = {"random", "zero",    "ones", "full",
                                            "rising", "falling", "few",  "sparse"};

static uint32_t value(Pattern pattern, uint32_t i, uint32_t count) {
  switch (pattern) {
  case ZERO:
    return 0;
  case ONES:
    return 1;
  case FULL:
    return 0xffffffff;
  case RISING:
    return i;
  case FALLING:
    return count - i;
  case FEW:
    return next_random() % 3 * 0x01000010;
  case SPARSE:
    return next_random() % 1000 ? 0 : next_random() | 1;
  default:
    return next_random();
  }
}

/* The number of items comes from this computer, or from the GPU's own memory. */
typedef enum { PLAIN, FROM_GPU, FROM_GPU_LARGER, COUNTS } CountKind;

static void compare(const char *what, Pattern pattern, uint32_t count, CountKind kind,
                    const uint32_t *got, const uint32_t *expected, size_t length) {
  checks++;
  for (size_t i = 0; i < length; i++) {
    if (got[i] != expected[i]) {
      printf("%s of %u %s words (count kind %d): word %zu is %u, not %u\n", what, count,
             pattern_names[pattern], kind, i, got[i], expected[i]);
      exit(1);
    }
  }
}

static void submit(void) {
  if (!gpu_submit(gpu)) {
    printf("%s\n", gpu_error(gpu));
    exit(1);
  }
}

static GpuBuffer *upload(const uint32_t *data, size_t count) {
  GpuBuffer *buffer = gpu_buffer(gpu, count * 4);
  gpu_write(gpu, buffer, 0, data, count * 4);
  return buffer;
}

/* `most` is what the primitives get, `count` how many items there really are. */
static void check_all(Pattern pattern, uint32_t count, CountKind kind) {
  uint32_t most = kind == FROM_GPU_LARGER ? count + count / 3 + 7 : count;
  size_t room = (size_t)most + 1 + GUARD;
  uint32_t *input = words(room), *order = words(room), *got = words(room);
  uint32_t *expected = words(room), *got_values = words(room),
           *expected_values = words(room);
  for (size_t i = 0; i < room; i++) {
    input[i] = i < count ? value(pattern, (uint32_t)i, count) : MARK;
    order[i] = i < count ? (uint32_t)i * 3 + 1 : MARK;
  }
  uint32_t counts[] = {MARK, MARK, count, MARK};
  GpuCount number = {.most = most};
  GpuBuffer *counter = upload(counts, 4);
  if (kind != PLAIN) {
    number.buffer = counter;
    number.offset = 8;
  }

  /* Prefix sum. */
  GpuBuffer *a = upload(input, room), *b, *c, *d;
  gpu_scan(primitives, a, number);
  gpu_read(gpu, a, 0, got, room * 4);
  submit();
  uint32_t sum = 0;
  for (size_t i = 0; i < room; i++) {
    expected[i] = i <= count ? sum : MARK;
    sum += i < count ? input[i] : 0;
  }
  compare("scan", pattern, count, kind, got, expected, room);
  gpu_release(gpu, a);

  /* Compaction of indexes and of values, whose number a second step uses at once. */
  for (int with_values = 0; with_values < 2; with_values++) {
    uint32_t total[3] = {MARK, MARK, MARK}, kept = 0;
    a = upload(input, room);
    b = upload(order, room);
    c = gpu_buffer(gpu, room * 4);
    d = upload(total, 3);
    gpu_fill(gpu, c, 0, room * 4, MARK);
    gpu_compact(primitives, a, with_values ? b : NULL, number, c, d, 4);
    gpu_read(gpu, c, 0, got, room * 4);
    gpu_read(gpu, d, 0, total, 12);
    gpu_scan(primitives, c, (GpuCount){.most = most, .buffer = d, .offset = 4});
    gpu_read(gpu, c, 0, got_values, room * 4);
    submit();
    for (uint32_t i = 0; i < count; i++) {
      if (input[i]) {
        expected[kept++] = with_values ? order[i] : i;
      }
    }
    for (size_t i = kept; i < room; i++) {
      expected[i] = MARK;
    }
    const uint32_t totals[] = {MARK, kept, MARK};
    compare("compaction total", pattern, count, kind, total, totals, 3);
    compare("compaction", pattern, count, kind, got, expected, room);
    sum = 0;
    for (size_t i = 0; i < room; i++) {
      expected_values[i] = i <= kept ? sum : MARK;
      sum += i < kept ? expected[i] : 0;
    }
    compare("scan of a compaction", pattern, count, kind, got_values, expected_values,
            room);
    gpu_release(gpu, a);
    gpu_release(gpu, b);
    gpu_release(gpu, c);
    gpu_release(gpu, d);
  }

  /* Sorting by all bits, by some, and by none. A stable reference: digit by digit. */
  static const uint32_t ranges[][2] = {{0, 32}, {0, 4},  {3, 7},
                                       {30, 2}, {31, 1}, {5, 0}};
  for (size_t r = 0; r < sizeof ranges / sizeof *ranges; r++) {
    uint32_t first = ranges[r][0], bits = ranges[r][1];
    int with_values = r != 1;
    a = upload(input, room);
    b = upload(order, room);
    gpu_sort(primitives, a, with_values ? b : NULL, number, first, bits);
    gpu_read(gpu, a, 0, got, room * 4);
    gpu_read(gpu, b, 0, got_values, room * 4);
    submit();
    memcpy(expected, input, room * 4);
    memcpy(expected_values, order, room * 4);
    uint32_t *keys = words(count), *values = words(count);
    for (uint32_t bit = first; bit < first + bits; bit++) {
      uint32_t place = 0;
      for (uint32_t wanted = 0; wanted < 2; wanted++) {
        for (uint32_t i = 0; i < count; i++) {
          if ((expected[i] >> bit & 1) == wanted) {
            keys[place] = expected[i];
            values[place++] = expected_values[i];
          }
        }
      }
      memcpy(expected, keys, (size_t)count * 4);
      memcpy(expected_values, values, (size_t)count * 4);
    }
    free(keys);
    free(values);
    /* Words between the real count and `most` are scratch of the caller. */
    if (kind == FROM_GPU_LARGER) {
      memcpy(got + count, expected + count, (size_t)(most - count) * 4);
      memcpy(got_values + count, expected_values + count, (size_t)(most - count) * 4);
    }
    compare("sort keys", pattern, count, kind, got, expected, room);
    compare("sort values", pattern, count, kind, got_values,
            with_values ? expected_values : order, room);
    gpu_release(gpu, a);
    gpu_release(gpu, b);
  }
  gpu_release(gpu, counter);
  free(input);
  free(order);
  free(got);
  free(expected);
  free(got_values);
  free(expected_values);
}

/* Mistakes must give a reason and must not reach the driver. */
static void check_mistakes(void) {
  char reason[GPU_REASON];
  for (int mistake = 0; mistake < 6; mistake++) {
    GpuDevice *device = gpu_open(NULL, reason);
    if (!device) {
      printf("%s\n", reason);
      exit(1);
    }
    GpuPrimitives *p = gpu_primitives(device);
    GpuBuffer *small = gpu_buffer(device, 16);
    uint32_t data[8] = {0};
    switch (mistake) {
    case 0:
      gpu_write(device, small, 0, data, 20);
      break;
    case 1:
      gpu_read(device, small, 2, data, 4);
      break;
    case 2:
      gpu_scan(p, small, (GpuCount){.most = 4});
      break;
    case 3:
      gpu_sort(p, small, NULL, (GpuCount){.most = 4}, 30, 4);
      break;
    case 4:
      gpu_compact(p, small, NULL, (GpuCount){.most = 4}, small, small, 0);
      break;
    case 5:
      gpu_copy(device, small, 0, small, 4, 8);
      break;
    }
    if (gpu_submit(device) || !gpu_error(device) || gpu_buffer(device, 4) ||
        gpu_primitives(device)) {
      printf("mistake %d went unnoticed\n", mistake);
      exit(1);
    }
    printf("mistake %d: %s\n", mistake, gpu_error(device));
    gpu_primitives_free(p);
    gpu_close(device);
  }
}

static double seconds(void) {
  struct timespec time;
  clock_gettime(CLOCK_MONOTONIC, &time);
  return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}

/* Times each primitive on the GPU's clock, and the same work in plain C. */
static void time_all(uint32_t count) {
  uint32_t *data = words((size_t)count + 1), *other = words((size_t)count + 1);
  for (uint32_t i = 0; i < count; i++) {
    data[i] = next_random();
  }
  GpuBuffer *a = gpu_buffer(gpu, ((size_t)count + 1) * 4);
  GpuBuffer *b = gpu_buffer(gpu, ((size_t)count + 1) * 4), *total = gpu_buffer(gpu, 4);
  static const char *const names[] = {"scan", "compact", "sort 32 bits"};
  for (int kind = 0; kind < 3; kind++) {
    double best = 1e9, c_best = 1e9;
    for (int run = 0; run < 5; run++) {
      gpu_write(gpu, a, 0, data, (size_t)count * 4);
      gpu_submit(gpu);
      size_t length;
      uint64_t before = 0, after = 0;
      const GpuTiming *timings = gpu_timings(gpu, &length);
      for (size_t i = 0; i < length; i++) {
        before += strcmp(timings[i].name, names[kind]) ? 0 : timings[i].gpu_ns;
      }
      gpu_stage(gpu, names[kind]);
      if (kind == 0) {
        gpu_scan(primitives, a, (GpuCount){.most = count});
      } else if (kind == 1) {
        gpu_compact(primitives, a, NULL, (GpuCount){.most = count}, b, total, 0);
      } else {
        gpu_sort(primitives, a, NULL, (GpuCount){.most = count}, 0, 32);
      }
      submit();
      timings = gpu_timings(gpu, &length);
      for (size_t i = 0; i < length; i++) {
        after += strcmp(timings[i].name, names[kind]) ? 0 : timings[i].gpu_ns;
      }
      double elapsed = (double)(after - before) / 1e6;
      best = elapsed < best ? elapsed : best;

      double start = seconds();
      if (kind == 0) {
        uint32_t sum = 0;
        for (uint32_t i = 0; i < count; i++) {
          other[i] = sum;
          sum += data[i];
        }
      } else if (kind == 1) {
        uint32_t kept = 0;
        for (uint32_t i = 0; i < count; i++) {
          other[kept] = i;
          kept += data[i] != 0;
        }
      } else {
        uint32_t *from = words(count), *to = other;
        memcpy(from, data, (size_t)count * 4);
        for (uint32_t shift = 0; shift < 32; shift += 8) {
          uint32_t places[257] = {0};
          for (uint32_t i = 0; i < count; i++) {
            places[(from[i] >> shift & 255) + 1]++;
          }
          for (int i = 0; i < 256; i++) {
            places[i + 1] += places[i];
          }
          for (uint32_t i = 0; i < count; i++) {
            to[places[from[i] >> shift & 255]++] = from[i];
          }
          uint32_t *swap = from;
          from = to;
          to = swap;
        }
        free(to == other ? from : to);
      }
      elapsed = (seconds() - start) * 1e3;
      c_best = elapsed < c_best ? elapsed : c_best;
      if (other[count / 2] == 0x12345678) {
        puts(""); /* keeps the C work from being left out */
      }
    }
    printf("time %s of %u words: GPU %.3f ms, one C thread %.3f ms\n", names[kind],
           count, best, c_best);
  }
  gpu_release(gpu, a);
  gpu_release(gpu, b);
  gpu_release(gpu, total);
  free(data);
  free(other);
}

int main(int argc, char **argv) {
  uint32_t large = 3000001;
  int timing = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--items") && i + 1 < argc) {
      large = (uint32_t)strtoul(argv[++i], NULL, 10);
    } else if (!strcmp(argv[i], "--time")) {
      timing = 1;
    }
  }
  char reason[GPU_REASON];
  gpu = gpu_open(NULL, reason);
  if (!gpu) {
    printf("%s\n", reason);
    return 2;
  }
  const GpuInfo *info = gpu_info(gpu);
  printf("device %s, %s, subgroups of %u, %llu MB\n", info->name, info->driver,
         info->subgroup_size, (unsigned long long)(info->memory_bytes >> 20));
  primitives = gpu_primitives(gpu);
  if (timing) {
    for (uint32_t count = 10000; count <= large; count *= 10) {
      time_all(count);
    }
  } else {
    static const uint32_t sizes[] = {
        0,    1,     2,     3,     63,      64,      65,     255,  256,
        257,  1022,  1023,  1024,  1025,    2047,    2048,   2049, 4096,
        5000, 65535, 65536, 65537, 1047551, 1047552, 1047553};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
      if (sizes[i] > large) {
        break;
      }
      for (int pattern = 0; pattern < PATTERNS; pattern++) {
        for (int kind = 0; kind < COUNTS; kind++) {
          if (sizes[i] < 60000 || (pattern + kind) % 5 == 0) {
            check_all((Pattern)pattern, sizes[i], (CountKind)kind);
          }
        }
      }
    }
    for (int i = 0; i < 40; i++) {
      check_all((Pattern)(next_random() % PATTERNS), next_random() % 20000,
                (CountKind)(next_random() % COUNTS));
    }
    check_all(RANDOM, large, FROM_GPU);
    printf("%u comparisons with plain C are equal\n", checks);
    check_mistakes();
  }
  size_t count;
  const GpuTiming *timings = gpu_timings(gpu, &count);
  for (size_t i = 0; i < count; i++) {
    printf("stage %-14s %8.2f ms here, %8.2f ms on the GPU, %u runs\n", timings[i].name,
           (double)timings[i].host_ns / 1e6, (double)timings[i].gpu_ns / 1e6,
           timings[i].runs);
  }
  gpu_primitives_free(primitives);
  gpu_close(gpu);
  return 0;
}
