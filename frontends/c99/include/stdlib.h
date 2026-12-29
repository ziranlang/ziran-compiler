#ifndef ZIRAN_STDLIB_H
#define ZIRAN_STDLIB_H

#include <stddef.h>

void *__c_malloc(size_t);
void *__c_calloc(size_t, size_t);
void *__c_realloc(void *, size_t);
void __c_free(void *);

static inline void *malloc(size_t size) {
  return __c_malloc(size);
}

static inline void *calloc(size_t count, size_t size) {
  return __c_calloc(count, size);
}

#include <__aligned.h>
#if defined(_GNU_SOURCE) || defined(_DEFAULT_SOURCE) || _POSIX_C_SOURCE >= 202405L ||  \
    _XOPEN_SOURCE >= 800
#include <__reallocarray.h>
#endif

#include <__host_info.h>

static inline int getloadavg(double values[], int count) {
  if (count < 0) {
    return -1;
  }
  zx_value data;
  if (__c_machine(1, 0, &data) < 0) {
    return -1;
  }
  if (count > 3) {
    count = 3;
  }
  for (int i = 0; i < count; i++) {
    values[i] = __c_info_field(data, 2 + i) / 65536.0;
  }
  return count;
}

static inline int abs(int value) {
  return value < 0 ? -value : value;
}

static inline long labs(long value) {
  return value < 0 ? -value : value;
}

#include <__multibyte.h>
#if defined(_GNU_SOURCE) || defined(_POSIX_C_SOURCE)
#include <__locale.h>

static inline size_t __ctype_get_mb_cur_max(void) {
  return __c_ascii_locale() ? 1 : 4;
}

#define MB_CUR_MAX __ctype_get_mb_cur_max()
#else
#define MB_CUR_MAX 4
#endif
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

static inline int mbtowc(wchar_t *out, const char *s, size_t n) {
  if (!s) {
    return 0;
  }
  mbstate_t state = {0};
  size_t k = mbrtowc(out, s, n, &state);
  return k > 4 ? -1 : (int)k;
}

static inline int mblen(const char *s, size_t n) {
  return mbtowc(NULL, s, n);
}

static inline int wctomb(char *s, wchar_t c) {
  return s ? (int)wcrtomb(s, c, NULL) : 0;
}

static inline size_t mbstowcs(wchar_t *dst, const char *s, size_t n) {
  mbstate_t state = {0};
  return mbsrtowcs(dst, &s, n, &state);
}

static inline size_t wcstombs(char *dst, const wchar_t *s, size_t n) {
  return wcsrtombs(dst, &s, n, NULL);
}

#include <__random.h>

#ifdef _GNU_SOURCE
#include <__rand48.h>

static inline int rand_r(unsigned *seed) {
  return __c_rand_next(seed);
}
#endif

typedef struct {
  int quot, rem;
} div_t;

typedef struct {
  long quot, rem;
} ldiv_t;

static inline div_t div(int a, int b) {
  div_t result = {a / b, a % b};
  return result;
}

static inline ldiv_t ldiv(long a, long b) {
  ldiv_t result = {a / b, a % b};
  return result;
}

static inline void *bsearch(const void *key, const void *base, size_t count,
                            size_t size, int (*compare)(const void *, const void *)) {
  const unsigned char *start = base;
  while (count) {
    size_t middle = count / 2;
    const unsigned char *p = start + middle * size;
    int order = compare(key, p);
    if (!order) {
      return (void *)p;
    }
    if (order < 0) {
      count = middle;
    } else {
      start = p + size;
      count -= middle + 1;
    }
  }
  return NULL;
}

static inline void __swap(unsigned char *a, unsigned char *b, size_t size) {
  for (; size >= sizeof(int); size -= sizeof(int)) {
    int x = *(int *)a, y = *(int *)b;
    *(int *)a = y;
    *(int *)b = x;
    a += sizeof(int);
    b += sizeof(int);
  }
  for (; size; size--) {
    unsigned char x = *a;
    *a++ = *b;
    *b++ = x;
  }
}

/* Shell sort uses no extra allocation or recursive stack. A gap that shrinks by
   2.2 needs fewer comparisons than halving, which keeps odd and even apart. */
static inline void qsort(void *base, size_t count, size_t size,
                         int (*compare)(const void *, const void *)) {
  unsigned char *data = base;
  for (size_t gap = count / 2; gap; gap = gap == 2 ? 1 : (size_t)(gap / 2.2)) {
    for (size_t i = gap; i < count; i++) {
      for (size_t j = i; j >= gap; j -= gap) {
        unsigned char *a = data + (j - gap) * size, *b = data + j * size;
        if (compare(a, b) <= 0) {
          break;
        }
        __swap(a, b, size);
      }
    }
  }
}

#define __unit char
#define __convert(name) str##name
#include <__strto.h>

static inline double atof(const char *s) {
  return strtod(s, NULL);
}

static inline int atoi(const char *s) {
  return (int)strtol(s, NULL, 10);
}

static inline long atol(const char *s) {
  return strtol(s, NULL, 10);
}

static inline long long atoll(const char *s) {
  return strtoll(s, NULL, 10);
}

static inline long long llabs(long long x) {
  return x < 0 ? -x : x;
}

typedef struct {
  long long quot, rem;
} lldiv_t;

static inline lldiv_t lldiv(long long a, long long b) {
  lldiv_t result = {a / b, a % b};
  return result;
}

#include <ziran_value.h>
void __zxv_c_terminate(int, int);
zx_value __zxv_c_environment(zx_value);
int __zxv_c_system(zx_value);

/* The registration stack is shared across all C units in this image. */
typedef void (*__c_exit_callback)(void);

struct __c_exit_handler {
  __c_exit_callback plain;
  void (*destructor)(void *);
  void *argument, *dso;
  struct __c_exit_handler *next;
};
struct __c_exit_handler *__c_exit_handlers;
/* The image's initial thread owns a separate destructor stack. DSO
 * finalization only selects process handlers. */
struct __c_exit_handler *__c_thread_destructors;

static inline int __c_register_exit(struct __c_exit_handler **head,
                                    __c_exit_callback plain, void (*destructor)(void *),
                                    void *argument, void *dso) {
  if (!plain && !destructor) {
    return -1;
  }
  struct __c_exit_handler *entry = malloc(sizeof *entry);
  if (!entry) {
    return -1;
  }
  entry->plain = plain;
  entry->destructor = destructor;
  entry->argument = argument;
  entry->dso = dso;
  entry->next = *head;
  *head = entry;
  return 0;
}

static inline int atexit(__c_exit_callback f) {
  return __c_register_exit(&__c_exit_handlers, f, NULL, NULL, NULL);
}

static inline int __cxa_atexit(void (*f)(void *), void *argument, void *dso) {
  return __c_register_exit(&__c_exit_handlers, NULL, f, argument, dso);
}

static inline int __cxa_thread_atexit_impl(void (*f)(void *), void *argument,
                                           void *dso) {
  return __c_register_exit(&__c_thread_destructors, NULL, f, argument, dso);
}

/* A destructor may register a new callback, invoke another DSO's finalizers,
 * or reenter this one. Unlink it first and restart at the new head. */
static inline void __c_drain_exit(struct __c_exit_handler **head, void *dso) {
  for (;;) {
    struct __c_exit_handler **p = head;
    while (*p && dso && (*p)->dso != dso) {
      p = &(*p)->next;
    }
    struct __c_exit_handler *entry = *p;
    if (!entry) {
      return;
    }
    *p = entry->next;
    __c_exit_callback plain = entry->plain;
    void (*destructor)(void *) = entry->destructor;
    void *argument = entry->argument;
    free(entry);
    if (plain) {
      plain();
    } else {
      destructor(argument);
    }
  }
}

static inline void __cxa_finalize(void *dso) {
  __c_drain_exit(&__c_exit_handlers, dso);
}

static inline void __c_run_exit_handlers(void) {
  __c_drain_exit(&__c_thread_destructors, NULL);
  __cxa_finalize(NULL);
}

static inline void exit(int status) {
  __c_run_exit_handlers();
  __zxv_c_terminate(status, 0);
}

static inline void _Exit(int status) {
  __zxv_c_terminate(status, 1);
}

/* quick_exit runs its own stack, without normal exit handlers or automatic
 * stream flushing. Remove each node before invoking the callback. */
struct __c_quick_handler {
  __c_exit_callback call;
  struct __c_quick_handler *next;
};
struct __c_quick_handler *__c_quick_handlers;

static inline int at_quick_exit(__c_exit_callback call) {
  if (!call) {
    return -1;
  }
  struct __c_quick_handler *entry = malloc(sizeof *entry);
  if (!entry) {
    return -1;
  }
  entry->call = call;
  entry->next = __c_quick_handlers;
  __c_quick_handlers = entry;
  return 0;
}

static inline void quick_exit(int status) {
  while (__c_quick_handlers) {
    struct __c_quick_handler *entry = __c_quick_handlers;
    __c_exit_callback call = entry->call;
    __c_quick_handlers = entry->next;
    free(entry);
    call();
  }
  _Exit(status);
}

static inline void abort(void) {
  __zxv_c_terminate(EXIT_FAILURE, 2);
}

static inline int system(const char *command) {
  return __zxv_c_system(command ? zxv_string(command) : zxv_null());
}

#include <__entropy.h>
#include <__environment.h>

#ifdef _GNU_SOURCE
static inline int getsubopt(char **options, char *const *tokens, char **value) {
  char *p = *options;
  *value = NULL;
  while (*p == ',' || *p == ' ' || *p == '\t') {
    p++;
  }
  char *name = p;
  while (*p && *p != ',' && *p != ' ' && *p != '\t') {
    if (*p == '=' && !*value) {
      *p = 0;
      *value = p + 1;
    }
    p++;
  }
  if (*p) {
    *p++ = 0;
  }
  while (*p == ',' || *p == ' ' || *p == '\t') {
    p++;
  }
  *options = p;
  for (int i = 0; tokens[i]; i++) {
    const char *a = name, *b = tokens[i];
    while (*a && *a == *b) {
      a++;
      b++;
    }
    if (*a == *b) {
      return i;
    }
  }
  return -1;
}
#endif

#if defined(_GNU_SOURCE) && !defined(ZIRAN_STDIO_H)
#include <fcntl.h>
#endif
#endif
