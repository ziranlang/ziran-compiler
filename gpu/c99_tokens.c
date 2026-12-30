#include "c99_tokens.h"
#ifdef ZIRAN_GPU
#include "primitives.h"
#include "shaders/c99_brackets.h"
#include "shaders/c99_layout.glsl"
#include "shaders/c99_gather.h"
#include "shaders/c99_modes.h"
#include "shaders/c99_scan.h"
#include "shaders/c99_spell.h"
#include "shaders/c99_split.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint32_t at, spelling; /* see C99_MANY_LINES */
} Result;

enum { LEVELS = 3 };

struct C99Gpu {
  GpuDevice *gpu;
  uint32_t chunk;
  size_t limit;
  GpuProgram *modes, *join_modes, *split, *add_counts, *gather, *spell, *brackets[3];
  GpuPrimitives *primitives;
  /* Grown when a text needs more, and kept for the next one. */
  GpuBuffer *text, *files, *chunk_files, *tables, *changes, *tokens, *starts, *counts,
      *failures, *found, *gathered, *spellings, *results, *depths, *bracket_tokens,
      *keys, *pairs, *marks;
  /* The last split. */
  C99GpuText *texts; /* a copy of the list, not of the characters */
  size_t texts_capacity;
  uint32_t *bounds, *owners, *broken;
  size_t bounds_capacity, owners_capacity, broken_capacity;
  Result *result;
  size_t result_capacity, result_count, next;
  /* The tokens of each spelling seen so far, from 1, and their places by id. */
  CTok *known;
  size_t known_capacity, known_count;
  uint32_t *places;
  size_t places_capacity;
  size_t least, batch_least;
  size_t served, served_bytes, small, small_bytes, batches, batched;
};

static void make_tables(uint32_t table[C99_TABLE_WORDS]) {
  memset(table, 0, C99_TABLE_WORDS * sizeof *table);
  for (unsigned c = 0; c < 256; c++) {
    int digit = c >= '0' && c <= '9';
    unsigned small = c | 32;
    int letter = small >= 'a' && small <= 'z' && c < 128;
    uint32_t kind = digit                          ? CLASS_DIGIT
                    : !letter                      ? CLASS_OTHER
                    : small == 'x'                 ? CLASS_X
                    : small == 'e'                 ? CLASS_E
                    : small == 'p'                 ? CLASS_P
                    : small == 'f'                 ? CLASS_F
                    : small <= 'd'                 ? CLASS_HEX
                    : small == 'u' || small == 'l' ? CLASS_SUFFIX
                                                   : CLASS_OTHER;
    kind |= digit ? CHAR_DIGIT : 0;
    kind |= digit || letter || c == '_' || c >= 128 ? CHAR_NAME : 0;
    table[c] = kind;
  }
  table['.'] |= CLASS_POINT;
  table['+'] |= CLASS_SIGN;
  table['-'] |= CLASS_SIGN;

  static const struct {
    const char *characters;
    uint32_t kind;
  } sets[] = {{" \t\r\v\f\n", CHAR_SPACE | CHAR_ALONE},
              {"()[]{};,~?", CHAR_ALONE},
              {"!%&*+-/<=>^|", CHAR_ASSIGN},
              {"#&+-<>|", CHAR_DOUBLE},
              {"-%:<.", CHAR_LONGER}};

  for (size_t i = 0; i < sizeof sets / sizeof *sets; i++) {
    for (const char *c = sets[i].characters; *c; c++) {
      table[(unsigned char)*c] |= sets[i].kind;
    }
  }
  static const unsigned char numbers[NUMBERS][CLASSES] = {
#define STAYS(part) [CLASS_DIGIT] = part, [CLASS_SUFFIX] = NUMBER_SUFFIX
#define HEXADECIMAL(part)                                                              \
  STAYS(part), [CLASS_HEX] = part, [CLASS_E] = part, [CLASS_F] = part,                 \
               [CLASS_POINT] = NUMBER_HEX_FRACTION, [CLASS_P] = NUMBER_P
      [NUMBER_ZERO] = {STAYS(NUMBER_DECIMAL), [CLASS_X] = NUMBER_HEX,
                       [CLASS_POINT] = NUMBER_FRACTION, [CLASS_E] = NUMBER_E},
      [NUMBER_DECIMAL] = {STAYS(NUMBER_DECIMAL), [CLASS_POINT] = NUMBER_FRACTION,
                          [CLASS_E] = NUMBER_E},
      [NUMBER_FRACTION] = {STAYS(NUMBER_FRACTION), [CLASS_POINT] = NUMBER_FRACTION,
                           [CLASS_E] = NUMBER_E, [CLASS_F] = NUMBER_SUFFIX},
      [NUMBER_E] = {[CLASS_DIGIT] = NUMBER_EXPONENT, [CLASS_SIGN] = NUMBER_EXPONENT},
      [NUMBER_EXPONENT] = {STAYS(NUMBER_EXPONENT), [CLASS_F] = NUMBER_SUFFIX},
      [NUMBER_HEX] = {HEXADECIMAL(NUMBER_HEX)},
      [NUMBER_HEX_FRACTION] = {HEXADECIMAL(NUMBER_HEX_FRACTION)},
      [NUMBER_P] = {STAYS(NUMBER_HEX_EXPONENT), [CLASS_SIGN] = NUMBER_HEX_EXPONENT,
                    [CLASS_F] = NUMBER_SUFFIX},
      [NUMBER_HEX_EXPONENT] = {STAYS(NUMBER_HEX_EXPONENT), [CLASS_F] = NUMBER_SUFFIX},
      [NUMBER_SUFFIX] = {[CLASS_SUFFIX] = NUMBER_SUFFIX},
#undef STAYS
#undef HEXADECIMAL
  };
  for (unsigned part = 0; part < NUMBERS; part++) {
    for (unsigned class = 0; class < CLASSES; class ++) {
      /* No class returns to the first zero, so its number marks the end. */
      uint32_t next = numbers[part][class];
      table[256 + part * CLASSES + class] = next ? next : NUMBER_ENDS;
    }
  }
}

C99Gpu *c99_gpu_open(GpuDevice *gpu, uint32_t chunk) {
  C99Gpu *g = calloc(1, sizeof *g);
  if (!g) {
    zx_error("out of memory");
  }
  g->gpu = gpu;
  g->chunk = chunk ? chunk : C99_CHUNK;
  const GpuInfo *info = gpu_info(gpu);
  if (info) {
    /* The largest buffer holds four words for each character. Ids and the levels of
       the scans set the other bounds. */
    uint64_t limit = info->buffer_bytes / 16, memory = info->memory_bytes / 64;
    uint64_t chunks = (uint64_t)C99_FAN * C99_FAN * C99_FAN;
    uint64_t groups = info->group_count * UINT64_C(64);
    limit = limit > memory ? memory : limit;
    chunks = chunks > groups ? groups : chunks;
    limit = limit > chunks * g->chunk ? chunks * g->chunk : limit;
    g->limit = limit / g->chunk * g->chunk;
  }
  return g;
}

/* The shaders wait for the first text, because most programs have none for them. */
static int prepare(C99Gpu *g) {
  GpuDevice *gpu = g->gpu;
  const GpuInfo *info = gpu_info(gpu);
  if (g->spell || !info || gpu_error(gpu)) {
    return !gpu_error(gpu);
  }
  if (info->group_size < C99_FAN) {
    gpu_fail(gpu, "%s runs only %u invocations together, and reading C needs %u",
             info->name, info->group_size, C99_FAN);
    return 0;
  }
  static const uint32_t modes = 1, counts = 0;
  g->modes = gpu_program(gpu, &gpu_c99_modes_shader, &g->chunk, 1);
  g->join_modes = gpu_program(gpu, &gpu_c99_scan_shader, &modes, 1);
  g->split = gpu_program(gpu, &gpu_c99_split_shader, &g->chunk, 1);
  g->add_counts = gpu_program(gpu, &gpu_c99_scan_shader, &counts, 1);
  g->gather = gpu_program(gpu, &gpu_c99_gather_shader, NULL, 0);
  g->spell = gpu_program(gpu, &gpu_c99_spell_shader, NULL, 0);
  uint32_t table[C99_TABLE_WORDS];
  make_tables(table);
  g->tables = gpu_buffer(gpu, sizeof table);
  gpu_stage(gpu, "C text");
  gpu_write(gpu, g->tables, 0, table, sizeof table);
  g->found = gpu_buffer(gpu, FOUND_WORDS * sizeof(uint32_t));
  return !gpu_error(gpu);
}

static C99Gpu *serving;

void c99_gpu_close(C99Gpu *g) {
  if (!g) {
    return;
  }
  if (serving == g) {
    serving = NULL;
    c99_text_reader = NULL;
  }
  GpuBuffer *buffers[] = {
      g->text,    g->files,  g->chunk_files,    g->tables, g->changes,  g->tokens,
      g->starts,  g->counts, g->failures,       g->found,  g->gathered, g->spellings,
      g->results, g->depths, g->bracket_tokens, g->keys,   g->pairs,    g->marks};
  for (size_t i = 0; i < sizeof buffers / sizeof *buffers; i++) {
    gpu_release(g->gpu, buffers[i]);
  }
  gpu_primitives_free(g->primitives);
  free(g->texts);
  free(g->bounds);
  free(g->owners);
  free(g->broken);
  free(g->result);
  free(g->known);
  free(g->places);
  free(g);
}

size_t c99_gpu_limit(const C99Gpu *g) {
  return g->limit;
}

static void need(C99Gpu *g, GpuBuffer **buffer, uint64_t bytes) {
  if (gpu_buffer_bytes(*buffer) < bytes) {
    gpu_release(g->gpu, *buffer);
    /* Growing a little more than asked saves the next few texts from doing it. */
    uint64_t roomy = (bytes + bytes / 4 + 255) / 256 * 256;
    const GpuInfo *info = gpu_info(g->gpu);
    *buffer = gpu_buffer(g->gpu,
                         (size_t)(info && roomy > info->buffer_bytes ? bytes : roomy));
  }
}

static void *reserve(void *items, size_t *capacity, size_t count, size_t size) {
  if (count <= *capacity) {
    return items;
  }
  size_t next = count + count / 2;
  items = realloc(items, next * size);
  if (!items) {
    zx_error("out of memory");
  }
  *capacity = next;
  return items;
}

/* Records a scan over `count` elements at the start of `elements` and writes where its
 * higher levels are. */
static void scan(C99Gpu *g, GpuProgram *program, GpuBuffer *elements, uint32_t count,
                 uint32_t above[LEVELS - 1]) {
  uint32_t from = 0;
  above[0] = above[1] = C99_NO_LEVEL;
  for (int level = 0;; level++) {
    uint32_t blocks = (count + C99_FAN - 1) / C99_FAN;
    uint32_t to = blocks > 1 ? from + count : C99_NO_LEVEL;
    gpu_dispatch(g->gpu, program, (GpuBuffer *[]){elements, g->found}, 2,
                 (uint32_t[]){from, count, to}, 3 * sizeof(uint32_t), blocks);
    if (blocks == 1) {
      return;
    }
    above[level] = to;
    from = to;
    count = blocks;
  }
}

/* Records everything after the tokens have been counted. */
static void finish(C99Gpu *g, uint32_t chunks, const uint32_t above[LEVELS - 1],
                   uint32_t bytes, uint32_t capacity) {
  uint32_t slots = 1024;
  while (slots < bytes / 2) {
    slots *= 2;
  }
  need(g, &g->gathered, (uint64_t)capacity * 16);
  need(g, &g->results, (uint64_t)capacity * sizeof(Result));
  need(g, &g->spellings, (uint64_t)slots * 4);
  gpu_stage(g->gpu, "C spellings");
  gpu_together(g->gpu, 1);
  gpu_fill(g->gpu, g->spellings, 0, (size_t)slots * 4, 0);
  gpu_dispatch(g->gpu, g->gather,
               (GpuBuffer *[]){g->tokens, g->starts, g->counts, g->found, g->gathered},
               5, (uint32_t[]){chunks, above[0], above[1], capacity},
               4 * sizeof(uint32_t), (chunks + 63) / 64);
  gpu_together(g->gpu, 0);
  gpu_dispatch_indirect(
      g->gpu, g->spell,
      (GpuBuffer *[]){g->text, g->gathered, g->spellings, g->found, g->results}, 5,
      (uint32_t[]){slots - 1, capacity}, 2 * sizeof(uint32_t), g->found, 0);
}

int c99_gpu_split(C99Gpu *g, const C99GpuText *texts, size_t count) {
  GpuDevice *gpu = g->gpu;
  if (!prepare(g)) {
    return 0;
  }
  g->texts = reserve(g->texts, &g->texts_capacity, count + 1, sizeof *g->texts);
  if (count) {
    memcpy(g->texts, texts, count * sizeof *texts);
  }
  g->next = g->result_count = 0;
  g->bounds = reserve(g->bounds, &g->bounds_capacity, count * 2 + 2, sizeof *g->bounds);
  g->broken = reserve(g->broken, &g->broken_capacity, count + 1, sizeof *g->broken);
  uint64_t bytes = 0;
  for (size_t i = 0; i < count; i++) {
    if (texts[i].length > g->limit || bytes > g->limit - texts[i].length) {
      gpu_fail(gpu, "%s cannot read %zu bytes of C at once",
               gpu_info(gpu) ? gpu_info(gpu)->name : "the GPU", texts[i].length);
      return 0;
    }
    g->bounds[i * 2] = (uint32_t)bytes;
    g->bounds[i * 2 + 1] = (uint32_t)(bytes + texts[i].length);
    bytes = (bytes + texts[i].length + g->chunk - 1) / g->chunk * g->chunk;
  }
  uint32_t chunks = (uint32_t)(bytes / g->chunk);
  if (!chunks) {
    memset(g->broken, 0, (count + 1) * sizeof *g->broken);
    return !gpu_error(gpu);
  }
  if (count > 1) {
    g->owners = reserve(g->owners, &g->owners_capacity, chunks, sizeof *g->owners);
    for (size_t i = 0; i < count; i++) {
      for (uint64_t at = g->bounds[i * 2]; at < g->bounds[i * 2 + 1]; at += g->chunk) {
        g->owners[at / g->chunk] = (uint32_t)i;
      }
    }
  }
  /* The levels above the chunks hold less than a hundredth of them. */
  uint64_t elements = (uint64_t)chunks + chunks / 128 + 4;
  need(g, &g->text, bytes + 4);
  need(g, &g->files, count * 8);
  need(g, &g->chunk_files, (uint64_t)chunks * 4);
  need(g, &g->changes, elements * 8);
  need(g, &g->tokens, bytes * 16);
  need(g, &g->starts, (uint64_t)chunks * 4);
  need(g, &g->counts, elements * 8);
  need(g, &g->failures, count * 4);

  gpu_stage(gpu, "C text");
  gpu_together(gpu, 1);
  for (size_t i = 0; i < count; i++) {
    size_t whole = texts[i].length & ~(size_t)3, rest = texts[i].length - whole;
    gpu_write(gpu, g->text, g->bounds[i * 2], texts[i].text, whole);
    if (rest) {
      uint32_t word = 0;
      memcpy(&word, texts[i].text + whole, rest);
      gpu_write(gpu, g->text, g->bounds[i * 2] + whole, &word, sizeof word);
    }
  }
  gpu_write(gpu, g->files, 0, g->bounds, count * 8);
  if (count > 1) {
    gpu_write(gpu, g->chunk_files, 0, g->owners, (size_t)chunks * 4);
  } else {
    gpu_fill(gpu, g->chunk_files, 0, (size_t)chunks * 4, 0);
  }
  gpu_fill(gpu, g->failures, 0, count * 4, 0);
  gpu_together(gpu, 0);

  gpu_stage(gpu, "C modes");
  uint32_t groups = (chunks + 63) / 64, above[LEVELS - 1];
  gpu_dispatch(
      gpu, g->modes,
      (GpuBuffer *[]){g->text, g->files, g->chunk_files, g->tables, g->changes}, 5,
      &chunks, sizeof chunks, groups);
  scan(g, g->join_modes, g->changes, chunks, above);
  gpu_stage(gpu, "C tokens");
  gpu_dispatch(gpu, g->split,
               (GpuBuffer *[]){g->text, g->files, g->chunk_files, g->tables, g->changes,
                               g->tokens, g->starts, g->counts, g->failures},
               9, (uint32_t[]){chunks, above[0], above[1]}, 3 * sizeof(uint32_t),
               groups);
  scan(g, g->add_counts, g->counts, chunks, above);

  /* Most C has more than three characters a token. Only denser text needs a second
     run with the size that the first one found. */
  uint32_t capacity = (uint32_t)(bytes / 3 + 64);
  uint32_t expected = (uint32_t)(bytes / 4 + 64);
  uint32_t found[FOUND_WORDS];
  finish(g, chunks, above, (uint32_t)bytes, capacity);
  g->result = reserve(g->result, &g->result_capacity, expected, sizeof *g->result);
  gpu_read(gpu, g->found, 0, found, sizeof found);
  gpu_read(gpu, g->failures, 0, g->broken, count * 4);
  gpu_read(gpu, g->results, 0, g->result, expected * sizeof *g->result);
  if (!gpu_submit(gpu)) {
    return 0;
  }
  uint32_t total = found[FOUND_TOKENS];
  if (total > bytes || total > SPELLING_MASK - SPELLING_TOKEN) {
    gpu_fail(gpu, "%u C tokens in %zu bytes are too many to read at once", total,
             (size_t)bytes);
    return 0;
  }
  if (total > expected) {
    g->result = reserve(g->result, &g->result_capacity, total, sizeof *g->result);
    if (total > capacity) {
      finish(g, chunks, above, (uint32_t)bytes, total);
      expected = 0;
    }
    gpu_read(gpu, g->results, expected * sizeof *g->result, g->result + expected,
             (total - expected) * sizeof *g->result);
    if (!gpu_submit(gpu)) {
      return 0;
    }
  }
  g->result_count = total;
  g->places = reserve(g->places, &g->places_capacity, total + SPELLING_TOKEN,
                      sizeof *g->places);
  memset(g->places, 0, (total + SPELLING_TOKEN) * sizeof *g->places);
  g->known_count = 1;
  return 1;
}

size_t c99_gpu_split_tokens(const C99Gpu *g) {
  return g->result_count;
}

size_t c99_gpu_next_token(const C99Gpu *g) {
  return g->next;
}

int c99_gpu_pair(C99Gpu *g, uint32_t *pairs) {
  GpuDevice *gpu = g->gpu;
  uint32_t tokens = (uint32_t)g->result_count, groups = (tokens + 63) / 64;
  if (!tokens) {
    return !gpu_error(gpu);
  }
  if (!g->primitives) {
    g->primitives = gpu_primitives(gpu);
    for (uint32_t step = 0; step < 3; step++) {
      g->brackets[step] =
          gpu_program(gpu, &gpu_c99_brackets_shader, (uint32_t[]){step, g->chunk}, 2);
    }
  }
  need(g, &g->depths, ((uint64_t)tokens + 1) * 4);
  need(g, &g->marks, (uint64_t)tokens * 4);
  need(g, &g->bracket_tokens, (uint64_t)tokens * 4);
  need(g, &g->keys, (uint64_t)tokens * 4);
  need(g, &g->pairs, (uint64_t)tokens * 4);
  GpuBuffer *marking[] = {g->results, g->depths,      g->marks, g->keys,
                          g->found,   g->chunk_files, g->pairs};
  GpuBuffer *sorting[] = {g->results, g->depths,      g->bracket_tokens, g->keys,
                          g->found,   g->chunk_files, g->pairs};
  GpuCount all = {tokens, NULL, 0};
  GpuCount found = {tokens, g->found, FOUND_BRACKETS * sizeof(uint32_t)};
  /* A key is a depth from -tokens to tokens, plus tokens. */
  uint32_t bits = 1;
  while (bits < 32 && (uint64_t)tokens * 2 >> bits) {
    bits++;
  }
  gpu_stage(gpu, "C brackets");
  gpu_dispatch(gpu, g->brackets[0], marking, 7, &tokens, sizeof tokens, groups);
  gpu_scan(g->primitives, g->depths, all);
  gpu_compact(g->primitives, g->marks, NULL, all, g->bracket_tokens, g->found,
              found.offset);
  gpu_stage(gpu, "C brackets");
  gpu_dispatch(gpu, g->brackets[1], sorting, 7, &tokens, sizeof tokens, groups);
  gpu_sort(g->primitives, g->keys, g->bracket_tokens, found, 0, bits);
  gpu_stage(gpu, "C brackets");
  gpu_dispatch(gpu, g->brackets[2], sorting, 7, &tokens, sizeof tokens, groups);
  gpu_read(gpu, g->pairs, 0, pairs, (size_t)tokens * 4);
  return gpu_submit(gpu);
}

static size_t lines_between(const char *text, size_t from, size_t to) {
  size_t lines = 0;
  while (from < to) {
    const char *line = memchr(text + from, '\n', to - from);
    if (!line) {
      break;
    }
    lines++;
    from = (size_t)(line - text) + 1;
  }
  return lines;
}

int c99_gpu_tokens(C99Gpu *g, C99 *c, size_t index, const char *path) {
  const char *text = g->texts[index].text;
  size_t length = g->texts[index].length;
  uint32_t begin = g->bounds[index * 2], end = g->bounds[index * 2 + 1];
  size_t i = g->next;
  while (i < g->result_count && g->result[i].at < begin) {
    i++;
  }
  /* The tokens are in the order of the text. */
  size_t low = i, high = g->result_count;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (g->result[middle].at < end) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  size_t stop = g->next = low;
  if (g->broken[index]) {
    return 0;
  }
  size_t count = stop - i;
  if (count >= c->capacity_tokens - c->count) {
    /* Room for one more token spares header_tokens from copying them all. */
    size_t capacity = c->count + count + 1;
    CTok *tokens = realloc(c->tokens, capacity * sizeof *tokens);
    if (!tokens) {
      zx_error("out of memory");
    }
    c->tokens = tokens;
    c->capacity_tokens = capacity;
  }
  CTok *out = c->tokens + c->count;
  size_t line = 1, column = 0;
  for (; i < stop; i++, out++) {
    size_t before = column;
    column = g->result[i].at - begin;
    uint32_t id = g->result[i].spelling & SPELLING_MASK;
    uint32_t lines = g->result[i].spelling >> SPELLING_BITS;
    if (out == c->tokens + c->count || lines == C99_MANY_LINES) {
      line += lines_between(text, before, column);
    } else {
      line += lines;
    }
    uint32_t place = g->places[id];
    if (!place) {
      C99 one = {.frontend = c->frontend, .file = path, .line = line};
      g->known =
          reserve(g->known, &g->known_capacity, g->known_count + 1, sizeof *g->known);
      place = (uint32_t)g->known_count;
      size_t after = c99_lex_one(&one, path, text, length, column, &g->known[place]);
      if (after > (i + 1 < stop ? g->result[i + 1].at - begin : length)) {
        gpu_fail(g->gpu, "a C token at byte %zu of %s ends at %zu, not before the next",
                 column, path, after);
        zx_error("--gpu failed: %s", gpu_error(g->gpu));
      }
      g->known_count++;
      g->places[id] = place;
    }
    *out = g->known[place];
    out->line = line;
    out->column = column;
    out->blank = c99_blank_before(text, column);
    out->file = path;
  }
  c->count += count;
  memset(c->tokens + c->count, 0, (c->capacity_tokens - c->count) * sizeof *c->tokens);
  return 1;
}

/* A mismatched bracket inside a pair can change parenthesis depth. Only
 * expose spans with a fully matched interior to macro argument parsing. */
static void macro_groups(C99 *c, const uint32_t *pairs, size_t first) {
  size_t valid = c->count;
  for (size_t i = c->count; i--;) {
    int k = c->tokens[i].kind;
    uint32_t other = pairs[first + i];
    if (other == UINT32_MAX) {
      if (k == '(' || k == ')' || k == '[' || k == ']' || k == '{' || k == '}') {
        valid = i;
      }
    } else if (k == '(' && other < first + valid) {
      c->tokens[i].value.group = other - (first + i);
    }
  }
}

void c99_gpu_batch(C99BatchInput *inputs, size_t count) {
  C99Gpu *g = serving;
  size_t total = 0;
  for (size_t i = 0; i < count; i++) {
    total += inputs[i].source.length;
  }
  if (total < (count > 1 ? g->batch_least : g->least)) {
    g->small += count;
    g->small_bytes += total;
    return;
  }
  C99GpuText *texts = malloc(count * sizeof *texts);
  if (!texts) {
    zx_error("out of memory");
  }
  while (count) {
    size_t n = 0, bytes = 0;
    do {
      texts[n] = inputs[n].source;
      bytes += (texts[n].length + g->chunk - 1) / g->chunk * g->chunk;
      n++;
    } while (n < count && bytes <= g->limit &&
             inputs[n].source.length <= g->limit - bytes);
    if (!c99_gpu_split(g, texts, n)) {
      zx_error("--gpu failed: %s", gpu_error(g->gpu));
    }
    uint32_t *pairs = malloc((g->result_count + 1) * sizeof *pairs);
    if (!pairs) {
      zx_error("out of memory");
    }
    if (!c99_gpu_pair(g, pairs)) {
      zx_error("--gpu failed: %s", gpu_error(g->gpu));
    }
    for (size_t i = 0; i < n; i++) {
      size_t first = g->next;
      C99 *c = inputs[i].unit;
      if (c99_gpu_tokens(g, c, i, inputs[i].path)) {
        macro_groups(c, pairs, first);
        inputs[i].read = C99_TEXT_READ;
      } else {
        inputs[i].read = C99_TEXT_BROKEN;
      }
    }
    free(pairs);
    g->batches++;
    g->batched += n;
    g->served += n;
    inputs += n;
    count -= n;
  }
  free(texts);
  g->served_bytes += total;
}

static int serve(C99 *c, const char *path, const char *text, size_t length) {
  C99Gpu *g = serving;
  if (length < g->least) {
    g->small++;
    g->small_bytes += length;
    return C99_TEXT_LEFT;
  }
  if (!c99_gpu_split(g, &(C99GpuText){text, length}, 1)) {
    zx_error("--gpu failed: %s", gpu_error(g->gpu));
  }
  g->served++;
  g->served_bytes += length;
  return c99_gpu_tokens(g, c, 0, path) ? C99_TEXT_READ : C99_TEXT_BROKEN;
}

void c99_gpu_serve(C99Gpu *g, size_t bytes) {
  g->least = g->batch_least = bytes;
  serving = g;
  c99_text_reader = serve;
}

void c99_gpu_start(GpuDevice *gpu) {
  const char *setting = getenv("ZIRAN_GPU_C99_BYTES");
  char *end;
  size_t bytes = C99_GPU_BYTES;
  if (setting) {
    bytes = strtoull(setting, &end, 10);
    if (*setting < '0' || *setting > '9' || *end) {
      zx_error("ZIRAN_GPU_C99_BYTES must be a number of bytes");
    }
  }
  c99_gpu_serve(c99_gpu_open(gpu, 0), bytes);
  if (!setting) {
    /* Sibling imports share a dispatch and spelling table. */
    serving->batch_least = 0;
  }
}

void c99_gpu_finish(void) {
  C99Gpu *g = serving;
  if (!g) {
    return;
  }
  if (g->served) {
    fprintf(stderr, "gpu: split %zu C files (%zu bytes) into tokens\n", g->served,
            g->served_bytes);
  }
  if (g->batches) {
    fprintf(stderr, "gpu: paired brackets in %zu C inputs across %zu batches\n",
            g->batched, g->batches);
  }
  if (g->small) {
    fprintf(
        stderr,
        "gpu: the processor split %zu C files (%zu bytes) into tokens, because the GPU "
        "gains little below %zu bytes\n",
        g->small, g->small_bytes, g->least);
  }
  c99_gpu_close(g);
}
#endif
