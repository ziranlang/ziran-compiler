#ifndef ZIRAN_C99_ANDROID_NEURAL_NETWORKS_H
#define ZIRAN_C99_ANDROID_NEURAL_NETWORKS_H
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* Android 9 fixed-shape FLOAT32 binary arithmetic. */
enum {
  ANEURALNETWORKS_NO_ERROR = 0,
  ANEURALNETWORKS_OUT_OF_MEMORY = 1,
  ANEURALNETWORKS_UNEXPECTED_NULL = 3,
  ANEURALNETWORKS_BAD_DATA = 4,
  ANEURALNETWORKS_OP_FAILED = 5,
  ANEURALNETWORKS_BAD_STATE = 6,
  ANEURALNETWORKS_UNMAPPABLE = 7,
  ANEURALNETWORKS_INT32 = 1,
  ANEURALNETWORKS_TENSOR_FLOAT32 = 3,
  ANEURALNETWORKS_ADD = 0,
  ANEURALNETWORKS_MUL = 18,
  ANEURALNETWORKS_FUSED_NONE = 0,
  ANEURALNETWORKS_FUSED_RELU = 1,
  ANEURALNETWORKS_FUSED_RELU1 = 2,
  ANEURALNETWORKS_FUSED_RELU6 = 3,
  ANEURALNETWORKS_PREFER_LOW_POWER = 0,
  ANEURALNETWORKS_PREFER_FAST_SINGLE_ANSWER = 1,
  ANEURALNETWORKS_PREFER_SUSTAINED_SPEED = 2
};

typedef int32_t ANeuralNetworksOperationType;

typedef struct {
  size_t size, offset;
  int fd, protect;
  unsigned char *mapping;
} ANeuralNetworksMemory;

static inline int ANeuralNetworksMemory_createFromFd(size_t size, int protect, int fd,
                                                     size_t offset,
                                                     ANeuralNetworksMemory **out) {
  if (!out) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  *out = NULL;
  if (fd < 0) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (!size) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  int owned = dup(fd);
  if (owned < 0) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  ANeuralNetworksMemory *memory = calloc(1, sizeof(ANeuralNetworksMemory));
  if (!memory) {
    close(owned);
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  memory->fd = owned;
  memory->size = size;
  memory->protect = protect;
  memory->offset = offset;
  *out = memory;
  return 0;
}

static inline void ANeuralNetworksMemory_free(ANeuralNetworksMemory *memory) {
  if (!memory) {
    return;
  }
  if (memory->mapping) {
    munmap(memory->mapping, memory->size);
  }
  close(memory->fd);
  free(memory);
}

/* Keep the descriptor independent of the caller and share a single view across
 * all slices. A mapping can be larger than the logical pool due to page rounding. */
static inline int __nn_slice(const ANeuralNetworksMemory *memory, size_t offset,
                             size_t bytes, int access, void **out) {
  if (offset > memory->size || bytes > memory->size - offset) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  if (!(memory->protect & access)) {
    return ANEURALNETWORKS_UNMAPPABLE;
  }
  if (!memory->mapping) {
    void *p = mmap(NULL, memory->size, memory->protect, MAP_SHARED, memory->fd,
                   memory->offset);
    if (p == MAP_FAILED) {
      return ANEURALNETWORKS_UNMAPPABLE;
    }
    ((ANeuralNetworksMemory *)memory)->mapping = p;
  }
  *out = memory->mapping + offset;
  return 0;
}

typedef struct {
  int32_t type;
  uint32_t dimensionCount;
  const uint32_t *dimensions;
  float scale;
  int32_t zeroPoint;
} ANeuralNetworksOperandType;

typedef struct {
  uint32_t dim[4], rank;
  size_t bytes;
  void *value;
  int borrowed;
} __nn_operand;

typedef struct {
  int32_t type;
  uint32_t left, right, activation, out;
} __nn_op;

typedef struct {
  __nn_operand *args;
  __nn_op *ops;
  uint32_t count, steps, inputs, outputs;
  uint32_t *ports;
  int finished, relax;
} ANeuralNetworksModel;

typedef struct {
  ANeuralNetworksModel *model;
  int preference, finished;
} ANeuralNetworksCompilation;

typedef struct {
  ANeuralNetworksModel *model;
  void **values;
} ANeuralNetworksExecution;

typedef struct {
  int status;
} ANeuralNetworksEvent;

static inline int ANeuralNetworksModel_create(ANeuralNetworksModel **out) {
  if (!out) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  *out = calloc(1, sizeof(ANeuralNetworksModel));
  return *out ? 0 : ANEURALNETWORKS_OUT_OF_MEMORY;
}

static inline void ANeuralNetworksModel_free(ANeuralNetworksModel *m) {
  if (!m) {
    return;
  }
  for (uint32_t i = 0; i < m->count; ++i) {
    if (!m->args[i].borrowed) {
      free(m->args[i].value);
    }
  }
  free(m->args);
  free(m->ops);
  free(m->ports);
  free(m);
}

static inline int ANeuralNetworksModel_addOperand(ANeuralNetworksModel *m,
                                                  const ANeuralNetworksOperandType *t) {
  if (!m || !t) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (m->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  uint32_t rank = t->dimensionCount;
  if (rank > 4 || (rank && !t->dimensions) || t->scale || t->zeroPoint ||
      t->type != (rank ? ANEURALNETWORKS_TENSOR_FLOAT32 : ANEURALNETWORKS_INT32)) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  size_t bytes = 4;
  for (uint32_t j = 0; j < rank; ++j) {
    uint32_t d = t->dimensions[j];
    if (!d || bytes > UINT32_MAX / d) {
      return ANEURALNETWORKS_BAD_DATA;
    }
    bytes *= d;
  }
  if (m->count >= UINT32_MAX / sizeof(__nn_operand)) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  __nn_operand *args = realloc(m->args, (m->count + 1) * sizeof(__nn_operand));
  if (!args) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  m->args = args;
  __nn_operand *a = args + m->count++;
  a->bytes = bytes;
  a->rank = rank;
  a->value = NULL;
  a->borrowed = 0;
  for (int i = 0; i < 4; ++i) {
    a->dim[i] = i + rank < 4 ? 1 : t->dimensions[i + rank - 4];
  }
  return 0;
}

static inline int ANeuralNetworksModel_setOperandValue(ANeuralNetworksModel *m,
                                                       int32_t index, const void *data,
                                                       size_t bytes) {
  if (!m || (!data && bytes)) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (m->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  if (index < 0 || (uint32_t)index >= m->count || bytes != m->args[index].bytes) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  void *p = malloc(bytes);
  if (!p) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  memcpy(p, data, bytes);
  if (!m->args[index].borrowed) {
    free(m->args[index].value);
  }
  m->args[index].value = p;
  m->args[index].borrowed = 0;
  return 0;
}

static inline int
ANeuralNetworksModel_setOperandValueFromMemory(ANeuralNetworksModel *m, int32_t index,
                                               const ANeuralNetworksMemory *memory,
                                               size_t offset, size_t bytes) {
  if (!m || !memory) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (m->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  if (index < 0 || (uint32_t)index >= m->count || bytes != m->args[index].bytes) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  void *p = NULL;
  int status = __nn_slice(memory, offset, bytes, PROT_READ, &p);
  if (status) {
    return status;
  }
  if (!m->args[index].borrowed) {
    free(m->args[index].value);
  }
  m->args[index].value = p;
  m->args[index].borrowed = 1;
  return 0;
}

static inline int ANeuralNetworksModel_addOperation(ANeuralNetworksModel *m,
                                                    ANeuralNetworksOperationType type,
                                                    uint32_t n, const uint32_t *in,
                                                    uint32_t k, const uint32_t *out) {
  if (!m || !in || !out) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (m->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  if ((type != ANEURALNETWORKS_MUL && type != ANEURALNETWORKS_ADD) || n != 3 ||
      k != 1 || *out >= m->count) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  for (int j = 0; j < 3; ++j) {
    if (in[j] >= m->count) {
      return ANEURALNETWORKS_BAD_DATA;
    }
  }
  __nn_operand *a = m->args + in[0], *b = m->args + in[1], *c = m->args + *out;
  if (!a->rank || !b->rank || m->args[in[2]].rank ||
      c->rank != (a->rank > b->rank ? a->rank : b->rank)) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  for (int j = 0; j < 4; ++j) {
    uint32_t x = a->dim[j], y = b->dim[j];
    if ((x != 1 && y != 1 && x != y) || c->dim[j] != (x > y ? x : y)) {
      return ANEURALNETWORKS_BAD_DATA;
    }
  }
  if (m->steps >= UINT32_MAX / sizeof(__nn_op)) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  __nn_op *ops = realloc(m->ops, (m->steps + 1) * sizeof(__nn_op));
  if (!ops) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  m->ops = ops;
  __nn_op *op = ops + m->steps++;
  op->type = type;
  op->left = in[0];
  op->right = in[1];
  op->activation = in[2];
  op->out = *out;
  return 0;
}

static inline int ANeuralNetworksModel_identifyInputsAndOutputs(ANeuralNetworksModel *m,
                                                                uint32_t n,
                                                                const uint32_t *in,
                                                                uint32_t k,
                                                                const uint32_t *out) {
  if (!m || !in || !out) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (m->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  if (m->ports || !n || !k || n > m->count || k > m->count - n) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  uint32_t *ports = malloc((n + k) * sizeof(uint32_t));
  if (!ports) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  for (uint32_t i = 0; i < n + k; ++i) {
    uint32_t p = i < n ? in[i] : out[i - n];
    if (p >= m->count || m->args[p].value) {
      free(ports);
      return ANEURALNETWORKS_BAD_DATA;
    }
    for (uint32_t j = 0; j < i; ++j) {
      if (ports[j] == p) {
        free(ports);
        return ANEURALNETWORKS_BAD_DATA;
      }
    }
    ports[i] = p;
  }
  m->ports = ports;
  m->inputs = n;
  m->outputs = k;
  return 0;
}

static inline int
ANeuralNetworksModel_relaxComputationFloat32toFloat16(ANeuralNetworksModel *m,
                                                      bool allow) {
  if (!m) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (m->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  m->relax = allow;
  return 0;
}

/* Order the graph by dependencies and require a single producer per output. */
static inline int ANeuralNetworksModel_finish(ANeuralNetworksModel *m) {
  if (!m) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (m->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  if (!m->ports || !m->steps) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  unsigned char *ready = calloc(m->count, 1);
  if (!ready) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  m->finished = -1;
  for (uint32_t i = 0; i < m->count; ++i) {
    ready[i] = m->args[i].value != NULL;
  }
  for (uint32_t i = 0; i < m->inputs + m->outputs; ++i) {
    if (ready[m->ports[i]]) {
      free(ready);
      return ANEURALNETWORKS_BAD_DATA;
    }
    if (i < m->inputs) {
      ready[m->ports[i]] = 1;
    }
  }
  for (uint32_t i = 0; i < m->steps; ++i) {
    uint32_t j = i;
    for (; j < m->steps; ++j) {
      __nn_op *op = m->ops + j;
      if (ready[op->left] && ready[op->right] && ready[op->activation]) {
        break;
      }
    }
    if (j == m->steps || ready[m->ops[j].out]) {
      free(ready);
      return ANEURALNETWORKS_BAD_DATA;
    }
    if (i != j) {
      __nn_op tmp = m->ops[i];
      m->ops[i] = m->ops[j];
      m->ops[j] = tmp;
    }
    ready[m->ops[i].out] = 1;
  }
  for (uint32_t i = 0; i < m->outputs; ++i) {
    if (!ready[m->ports[m->inputs + i]]) {
      free(ready);
      return ANEURALNETWORKS_BAD_DATA;
    }
  }
  free(ready);
  m->finished = 1;
  return 0;
}

static inline int ANeuralNetworksCompilation_create(ANeuralNetworksModel *m,
                                                    ANeuralNetworksCompilation **out) {
  if (!m || !out) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  *out = NULL;
  if (m->finished != 1) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  ANeuralNetworksCompilation *c = calloc(1, sizeof(ANeuralNetworksCompilation));
  if (!c) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  c->model = m;
  c->preference = ANEURALNETWORKS_PREFER_FAST_SINGLE_ANSWER;
  *out = c;
  return 0;
}

static inline int
ANeuralNetworksCompilation_setPreference(ANeuralNetworksCompilation *c,
                                         int32_t preference) {
  if (!c) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (c->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  if (preference < 0 || preference > ANEURALNETWORKS_PREFER_SUSTAINED_SPEED) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  c->preference = preference;
  return 0;
}

static inline int ANeuralNetworksCompilation_finish(ANeuralNetworksCompilation *c) {
  if (!c) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (c->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  c->finished = 1;
  return 0;
}

static inline void ANeuralNetworksCompilation_free(ANeuralNetworksCompilation *c) {
  free(c);
}

static inline int ANeuralNetworksExecution_create(ANeuralNetworksCompilation *c,
                                                  ANeuralNetworksExecution **out) {
  if (!c || !out) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  *out = NULL;
  if (!c->finished) {
    return ANEURALNETWORKS_BAD_STATE;
  }
  ANeuralNetworksExecution *e = calloc(1, sizeof(ANeuralNetworksExecution));
  if (!e) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  e->model = c->model;
  e->values = calloc(e->model->count, sizeof(void *));
  if (!e->values) {
    free(e);
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  for (uint32_t i = 0; i < e->model->count; ++i) {
    e->values[i] = e->model->args[i].value;
  }
  *out = e;
  return 0;
}

static inline void ANeuralNetworksExecution_free(ANeuralNetworksExecution *e) {
  if (e) {
    free(e->values);
    free(e);
  }
}

static inline int __nn_bind(ANeuralNetworksExecution *e, int output, int32_t index,
                            const ANeuralNetworksOperandType *type, void *p,
                            size_t bytes) {
  if (!e || (!p && bytes)) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  ANeuralNetworksModel *m = e->model;
  if (index < 0 || (uint32_t)index >= (output ? m->outputs : m->inputs)) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  uint32_t port = m->ports[(output ? m->inputs : 0) + index];
  __nn_operand *arg = m->args + port;
  if (bytes != arg->bytes) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  if (type) {
    if (type->dimensionCount != arg->rank || type->scale || type->zeroPoint ||
        type->type !=
            (arg->rank ? ANEURALNETWORKS_TENSOR_FLOAT32 : ANEURALNETWORKS_INT32)) {
      return ANEURALNETWORKS_BAD_DATA;
    }
    for (uint32_t i = 0; i < arg->rank; ++i) {
      if (!type->dimensions || type->dimensions[i] != arg->dim[4 - arg->rank + i]) {
        return ANEURALNETWORKS_BAD_DATA;
      }
    }
  }
  e->values[port] = p;
  return 0;
}

static inline int
ANeuralNetworksExecution_setInput(ANeuralNetworksExecution *e, int32_t index,
                                  const ANeuralNetworksOperandType *type, const void *p,
                                  size_t bytes) {
  return __nn_bind(e, 0, index, type, (void *)p, bytes);
}

static inline int
ANeuralNetworksExecution_setOutput(ANeuralNetworksExecution *e, int32_t index,
                                   const ANeuralNetworksOperandType *type, void *p,
                                   size_t bytes) {
  return __nn_bind(e, 1, index, type, p, bytes);
}

static inline int __nn_bind_memory(ANeuralNetworksExecution *e, int output,
                                   int32_t index,
                                   const ANeuralNetworksOperandType *type,
                                   const ANeuralNetworksMemory *memory, size_t offset,
                                   size_t bytes) {
  if (!e || !memory) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  if (index < 0 || (uint32_t)index >= (output ? e->model->outputs : e->model->inputs)) {
    return ANEURALNETWORKS_BAD_DATA;
  }
  void *p = NULL;
  int status = __nn_slice(memory, offset, bytes, output ? PROT_WRITE : PROT_READ, &p);
  if (status) {
    return status;
  }
  return __nn_bind(e, output, index, type, p, bytes);
}

static inline int ANeuralNetworksExecution_setInputFromMemory(
    ANeuralNetworksExecution *e, int32_t index, const ANeuralNetworksOperandType *type,
    const ANeuralNetworksMemory *memory, size_t offset, size_t bytes) {
  return __nn_bind_memory(e, 0, index, type, memory, offset, bytes);
}

static inline int ANeuralNetworksExecution_setOutputFromMemory(
    ANeuralNetworksExecution *e, int32_t index, const ANeuralNetworksOperandType *type,
    const ANeuralNetworksMemory *memory, size_t offset, size_t bytes) {
  return __nn_bind_memory(e, 1, index, type, memory, offset, bytes);
}

/* A singleton dimension always reads element zero along that axis. */
static inline size_t __nn_position(const __nn_operand *arg, const __nn_operand *out,
                                   size_t index) {
  size_t stride = 1, pos = 0;
  for (int i = 3; i >= 0; --i) {
    if (arg->dim[i] > 1) {
      pos += stride * (index % out->dim[i]);
    }
    index /= out->dim[i];
    stride *= arg->dim[i];
  }
  return pos;
}

static inline int __nn_compute(ANeuralNetworksExecution *e, void **values) {
  ANeuralNetworksModel *m = e->model;
  for (uint32_t i = 0; i < m->steps; ++i) {
    __nn_op *op = m->ops + i;
    __nn_operand *out = m->args + op->out;
    int32_t activation;
    memcpy(&activation, values[op->activation], sizeof(activation));
    if (activation < 0 || activation > ANEURALNETWORKS_FUSED_RELU6) {
      return ANEURALNETWORKS_BAD_DATA;
    }
    if (!values[op->out]) {
      values[op->out] = malloc(out->bytes);
      if (!values[op->out]) {
        return ANEURALNETWORKS_OUT_OF_MEMORY;
      }
    }
    for (size_t j = 0; j < out->bytes / sizeof(float); ++j) {
      size_t l = __nn_position(m->args + op->left, out, j),
             r = __nn_position(m->args + op->right, out, j);
      float x, y;
      memcpy(&x, (char *)values[op->left] + l * sizeof(float), sizeof(float));
      memcpy(&y, (char *)values[op->right] + r * sizeof(float), sizeof(float));
      float v = op->type == ANEURALNETWORKS_MUL ? x * y : x + y;
      if (activation == ANEURALNETWORKS_FUSED_RELU1) {
        if (v < -1) {
          v = -1;
        }
        if (v > 1) {
          v = 1;
        }
      } else if (activation != ANEURALNETWORKS_FUSED_NONE) {
        if (v < 0) {
          v = 0;
        }
        if (activation == ANEURALNETWORKS_FUSED_RELU6 && v > 6) {
          v = 6;
        }
      }
      memcpy((char *)values[op->out] + j * sizeof(float), &v, sizeof(float));
    }
  }
  return 0;
}

static inline int ANeuralNetworksExecution_startCompute(ANeuralNetworksExecution *e,
                                                        ANeuralNetworksEvent **out) {
  if (!e || !out) {
    return ANEURALNETWORKS_UNEXPECTED_NULL;
  }
  *out = NULL;
  ANeuralNetworksModel *m = e->model;
  for (uint32_t i = 0; i < m->inputs + m->outputs; ++i) {
    if (!e->values[m->ports[i]]) {
      return ANEURALNETWORKS_BAD_DATA;
    }
  }
  ANeuralNetworksEvent *event = malloc(sizeof(ANeuralNetworksEvent));
  if (!event) {
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  void **values = malloc(m->count * sizeof(void *));
  if (!values) {
    free(event);
    return ANEURALNETWORKS_OUT_OF_MEMORY;
  }
  memcpy(values, e->values, m->count * sizeof(void *));
  /* The CPU work has completed when this event is returned. */
  event->status = __nn_compute(e, values);
  for (uint32_t i = 0; i < m->count; ++i) {
    if (!e->values[i]) {
      free(values[i]);
    }
  }
  free(values);
  *out = event;
  return 0;
}

static inline int ANeuralNetworksEvent_wait(ANeuralNetworksEvent *event) {
  return event ? event->status : ANEURALNETWORKS_UNEXPECTED_NULL;
}

static inline void ANeuralNetworksEvent_free(ANeuralNetworksEvent *event) {
  free(event);
}
#endif
