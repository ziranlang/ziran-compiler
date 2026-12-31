#ifndef ZIRAN_VIEW_INTERNAL_H
#define ZIRAN_VIEW_INTERNAL_H
#include "../../driver/json.h"
#include "type_views.h"
#include "type_records.h"
#include "../../core/source.h"
#include "../../../zx/descriptors.h"
#include <stdlib.h>
#include <string.h>

#define TYPE_RECORD_TAG_MASK 0xffffu

/* One named record in the collected set: the entry offset it was captured
 * from, its interned name and its tag (an interface or a type alias).
 * NAMED edges register names without records, which only the TypeScript
 * and Python views alias to unknown. */
typedef struct {
  char *name;
  uint32_t at;
  uint32_t tag;
} NamedRecord;

typedef struct {
  ZxRuntime *runtime;
  ZxProgram *p;
  unsigned char *seen; /* first visit by word offset, root or nested */
  NamedRecord *records;
  uint32_t *found; /* for each string, its place in records + 1 */
  uint32_t *refs;  /* names that NAMED records mention */
  uint32_t ref_count, ref_capacity;
  uint32_t count, capacity;
  uint32_t *parameters, parameter_count;
  /* The record each string names, as offset + 1. A name leads to its record
     through the queue, or a long chain of names would nest that deep. */
  const uint32_t *names;
  uint32_t *owned_names, *queue, queued, queue_capacity;
  /* What may still be printed, in bytes. A few records can mention one another so
     often that their text has no useful end. */
  size_t *left, owned_left;
  int projecting; /* One generic type for the compiler: nothing is collected. */
} Views;

enum { VIEW_ROOT = 1, VIEW_NESTED };

int view_construct_member(Views *v, uint32_t name, uint32_t member);
uint32_t view_function_properties(ZxProgram *p, uint32_t at);
void *view_grow(void *data, size_t count, size_t width);
void view_spend(Views *v, size_t bytes);
char *view_text(Views *v, uint32_t index);
int view_identifier(const char *text);
void view_check_type_name(const char *text);
void view_quoted_text(Views *v, uint32_t index, FILE *out);
int view_find_record(const Views *v, uint32_t name);
void view_collect_all(Views *v, uint32_t at, int nested);
void view_open(Views *v, ZxRuntime *runtime, const uint32_t *names, const uint32_t *own,
               uint32_t count);
int view_start(Views *v, ZxRuntime *runtime, const uint32_t *roots,
               uint32_t root_count);
void view_finish(Views *v);
#endif
