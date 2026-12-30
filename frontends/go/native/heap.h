/* The Go heap on ZX: objects of one size share a span of pages, and a mark and sweep
 * collection finds the free ones. Words that a function still holds come from the ZX
 * runtime, which cannot tell an address from a number that looks like one. Such words
 * and those inside objects only keep memory; nothing ever moves. */

enum {
  GO_PAGE_BITS = 15,
  GO_PAGE = 1 << GO_PAGE_BITS,
  GO_SMALL = 512,   /* Up to here each multiple of 8 bytes is a size of its own. */
  GO_MEDIUM = 8192, /* From here on an object has pages of its own. */
  GO_CLASSES = GO_SMALL / 8 + 13,
  GO_RUN = 4096, /* How much memory is cleared at once. */
  GO_ARENA = 128 /* Pages that the heap grows by, at least. */
};

#ifndef GO_HEAP_MINIMUM
#define GO_HEAP_MINIMUM (4 << 20) /* Allocated bytes before the first collection. */
#endif

typedef struct GoSpan {
  struct GoSpan *next; /* The next one of this class, or a spare record. */
  uint32_t start, size, reciprocal;
  int32_t count, pages;
  int32_t swept; /* Objects below this one are taken. */
  uint8_t class, plain;
  bool fresh; /* No object of it was ever used. */
  uint32_t marks[GO_PAGE / 8 / 32];
} GoSpan;

/* The free objects that come next for each class, first of objects with pointers. */
typedef struct {
  uint32_t next, end;
} GoRun;

typedef struct {
  uint32_t at, size;
} GoPiece;

static GoRun go_runs[2][GO_CLASSES];
static GoSpan *go_spans[2][GO_CLASSES]; /* Those not swept completely. */
static GoSpan *go_spare_spans;
static GoSpan **go_pages; /* The span of each page of memory, if any. */
static uint8_t *go_page_state;
static uint32_t go_low_page = UINT32_MAX, go_high_page;
static int64_t go_allocated, go_heap_limit = GO_HEAP_MINIMUM, go_live;
static int64_t go_total, go_reserved, go_collections;
static int go_heap_percent = 100;
static bool go_heap_fixed; /* This host cannot tell what is in use. */
static GoPiece *go_marking;
static int32_t go_marking_count, go_marking_room;

enum { GO_PAGE_NONE, GO_PAGE_FRESH, GO_PAGE_FREE, GO_PAGE_USED };

static _Noreturn void go_no_memory(void) {
  fputs("fatal error: out of memory\n", stderr);
  exit(2);
}

static void *go_table(size_t count, size_t size) {
  void *p = calloc(count, size);
  if (!p) {
    go_no_memory();
  }
  return p;
}

static const uint16_t go_medium[] = {640,  768,  1024, 1280, 1536, 2048,
                                     2728, 3272, 4096, 5456, 6552, 8192};

static int32_t go_class(int64_t size) {
  if (size <= GO_SMALL) {
    return size ? (int32_t)(size + 7) >> 3 : 1;
  }
  int32_t i = 0;
  while (go_medium[i] < size) {
    i++;
  }
  return GO_SMALL / 8 + 1 + i;
}

static void go_grow_heap(int32_t pages) {
  int64_t room = pages > GO_ARENA ? pages : GO_ARENA;
  if (room < go_reserved / 4) {
    room = go_reserved / 4;
  }
  uint32_t block = 0;
  if (room < 65536) {
    block = (uint32_t)(uintptr_t)calloc(1, (size_t)(room + 1) * GO_PAGE);
  }
  if (!block && pages < 65536) {
    room = pages;
    block = (uint32_t)(uintptr_t)calloc(1, (size_t)(room + 1) * GO_PAGE);
  }
  if (!block) {
    go_no_memory();
  }
  if (!go_pages) {
    go_pages = go_table(1u << (32 - GO_PAGE_BITS), sizeof *go_pages);
    go_page_state = go_table(1u << (32 - GO_PAGE_BITS), 1);
  }
  uint32_t first = (block + GO_PAGE - 1) >> GO_PAGE_BITS;
  memset(go_page_state + first, GO_PAGE_FRESH, (size_t)room);
  go_reserved += room;
  if (first < go_low_page) {
    go_low_page = first;
  }
  if (first + room > go_high_page) {
    go_high_page = first + (uint32_t)room;
  }
}

/* The first of COUNT free pages in a row, or zero. */
static uint32_t go_find_pages(int32_t count) {
  int32_t found = 0;
  for (uint32_t page = go_low_page; page < go_high_page; page++) {
    int state = go_page_state[page];
    found = state == GO_PAGE_FREE || state == GO_PAGE_FRESH ? found + 1 : 0;
    if (found == count) {
      return page + 1 - (uint32_t)count;
    }
  }
  return 0;
}

static GoSpan *go_new_span(int32_t class, int64_t size, int32_t pages, bool plain) {
  uint32_t page = go_find_pages(pages);
  if (!page) {
    go_grow_heap(pages);
    page = go_find_pages(pages);
  }
  GoSpan *span = go_spare_spans;
  if (span) {
    go_spare_spans = span->next;
  } else {
    span = go_table(1, sizeof *span);
  }
  span->next = 0;
  span->start = page << GO_PAGE_BITS;
  span->size = (uint32_t)size;
  span->pages = pages;
  span->count = class ? GO_PAGE / (int32_t)size : 1;
  span->reciprocal = class ? UINT32_MAX / (uint32_t)size + 1 : 0;
  span->swept = 0;
  span->class = (uint8_t)class;
  span->plain = plain;
  span->fresh = true;
  memset(span->marks, 0, sizeof span->marks);
  for (int32_t i = 0; i < pages; i++) {
    span->fresh = span->fresh && go_page_state[page + (uint32_t)i] == GO_PAGE_FRESH;
    go_page_state[page + (uint32_t)i] = GO_PAGE_USED;
    go_pages[page + (uint32_t)i] = span;
  }
  return span;
}

static inline bool go_marked(const GoSpan *span, int32_t i) {
  return span->marks[i >> 5] >> (i & 31) & 1;
}

/* Generated: marks what the variables of packages hold. */
static void go_mark_globals(void);

/* Marks the object that AT points into. */
static void go_mark(uint32_t at) {
  GoSpan *span = go_pages[at >> GO_PAGE_BITS];
  if (!span) {
    return;
  }
  uint32_t i = 0;
  if (span->reciprocal) {
    i = (uint32_t)((uint64_t)(at - span->start) * span->reciprocal >> 32);
    if (i >= (uint32_t)span->count) {
      return;
    }
  }
  uint32_t bit = 1u << (i & 31), marks = span->marks[i >> 5];
  if (marks & bit) {
    return;
  }
  span->marks[i >> 5] = marks | bit;
  if (span->plain) {
    return;
  }
  if (go_marking_count == go_marking_room) {
    go_marking_room = go_marking_room ? go_marking_room * 2 : 1024;
    go_marking = realloc(go_marking, (size_t)go_marking_room * sizeof *go_marking);
    if (!go_marking) {
      go_no_memory();
    }
  }
  go_marking[go_marking_count++] = (GoPiece){span->start + i * span->size, span->size};
}

static void go_mark_range(uint32_t at, uint32_t size) {
  const uint32_t *words = (const uint32_t *)(uintptr_t)at;
  uint32_t low = go_low_page << GO_PAGE_BITS;
  uint32_t room = (go_high_page - go_low_page) << GO_PAGE_BITS;
  for (uint32_t i = 0; i < size / 4; i++) {
    if (words[i] - low < room) {
      go_mark(words[i]);
    }
  }
}

/* Marks what the program can still reach. False when the host does not know. */
static bool go_mark_live(void) {
  static uint32_t *roots;
  static int32_t room;
  uint32_t bounds[2] = {go_low_page << GO_PAGE_BITS, go_high_page << GO_PAGE_BITS};
  int32_t count;
  while ((count = __c_live_words(bounds, roots, (unsigned)room)) > room) {
    free(roots);
    room = count + 256;
    roots = go_table((size_t)room, 4);
  }
  if (count < 0) {
    return false;
  }
  for (int32_t i = 0; i < count; i++) {
    /* An optimizer can keep an address just outside of the object that it steps
       through. */
    go_mark(roots[i]);
    go_mark(roots[i] - 16);
    go_mark(roots[i] + 16);
  }
  go_mark_globals();
  while (go_marking_count) {
    GoPiece piece = go_marking[--go_marking_count];
    go_mark_range(piece.at, piece.size);
  }
  return true;
}

static void go_collect(void) {
  if (go_heap_fixed || !go_pages) {
    return;
  }
  memset(go_runs, 0, sizeof go_runs);
  for (uint32_t page = go_low_page; page < go_high_page; page++) {
    GoSpan *span = go_pages[page];
    if (span) {
      memset(span->marks, 0, sizeof span->marks);
      page += (uint32_t)span->pages - 1;
    }
  }
  if (!go_mark_live()) {
    go_heap_fixed = true;
    memset(go_spans, 0, sizeof go_spans); /* What is not swept stays taken. */
    return;
  }
  memset(go_spans, 0, sizeof go_spans);
  go_live = 0;
  go_collections++;
  for (uint32_t page = go_high_page; page-- > go_low_page;) {
    GoSpan *span = go_pages[page];
    if (!span) {
      continue;
    }
    page = span->start >> GO_PAGE_BITS;
    int32_t used = 0;
    for (int32_t i = 0; i < (span->count + 31) >> 5; i++) {
      for (uint32_t marks = span->marks[i]; marks; marks &= marks - 1) {
        used++;
      }
    }
    go_live += used * (int64_t)span->size;
    if (used) {
      span->swept = span->class ? 0 : 1;
      span->fresh = false;
      if (used < span->count) {
        span->next = go_spans[span->plain][span->class];
        go_spans[span->plain][span->class] = span;
      }
      continue;
    }
    for (int32_t i = 0; i < span->pages; i++) {
      go_pages[page + (uint32_t)i] = 0;
      go_page_state[page + (uint32_t)i] = GO_PAGE_FREE;
    }
    span->next = go_spare_spans;
    go_spare_spans = span;
  }
  go_allocated = 0;
  int64_t more = go_heap_percent < 0 ? INT64_MAX : go_live / 100 * go_heap_percent;
  go_heap_limit = more > GO_HEAP_MINIMUM ? more : GO_HEAP_MINIMUM;
}

/* The next objects in a row that nothing uses. */
static bool go_sweep(GoSpan *span, GoRun *run) {
  int32_t i = span->swept;
  while (i < span->count && go_marked(span, i)) {
    i++;
  }
  if (i == span->count) {
    span->swept = i;
    return false;
  }
  int32_t first = i, most = first + GO_RUN / (int32_t)span->size;
  do {
    i++;
  } while (i < span->count && i < most && !go_marked(span, i));
  span->swept = i;
  run->next = span->start + (uint32_t)first * span->size;
  run->end = span->start + (uint32_t)i * span->size;
  if (!span->fresh) {
    memset((void *)(uintptr_t)run->next, 0, run->end - run->next);
  }
  go_allocated += run->end - run->next;
  go_total += run->end - run->next;
  return true;
}

static void *go_refill(int64_t size, bool plain) {
  if (go_allocated >= go_heap_limit) {
    go_collect();
  }
  if (size > GO_MEDIUM) {
    if (size > INT32_MAX) {
      go_no_memory();
    }
    int32_t pages = (int32_t)((size + GO_PAGE - 1) >> GO_PAGE_BITS);
    GoSpan *span = go_new_span(0, (size + 7) & ~(int64_t)7, pages, plain);
    if (!span->fresh) {
      memset((void *)(uintptr_t)span->start, 0, span->size);
    }
    go_allocated += span->size;
    go_total += span->size;
    return (void *)(uintptr_t)span->start;
  }
  int32_t class = go_class(size);
  uint32_t rounded =
      class > GO_SMALL / 8 ? go_medium[class - GO_SMALL / 8 - 1] : (uint32_t)class * 8;
  GoRun *run = &go_runs[plain][class];
  if (run->next + rounded > run->end) {
    GoSpan **spans = &go_spans[plain][class];
    while (*spans && !go_sweep(*spans, run)) {
      *spans = (*spans)->next;
    }
    if (!*spans) {
      *spans = go_new_span(class, rounded, 1, plain);
      go_sweep(*spans, run);
    }
  }
  uint32_t at = run->next;
  run->next = at + rounded;
  return (void *)(uintptr_t)at;
}

/* SIZE cleared bytes. PLAIN memory never holds a pointer. */
static inline void *go_take(int64_t size, bool plain) {
  if ((uint64_t)size - 1 < GO_SMALL) {
    uint32_t class = (uint32_t)(size + 7) >> 3;
    GoRun *run = &go_runs[plain][class];
    uint32_t at = run->next, next = at + class * 8;
    if (next <= run->end) {
      run->next = next;
      return (void *)(uintptr_t)at;
    }
  }
  return go_refill(size, plain);
}
