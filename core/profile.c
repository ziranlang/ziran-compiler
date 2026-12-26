#define _POSIX_C_SOURCE 200809L
#include "profile.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

typedef struct ProfileRecord {
  struct ProfileRecord *next, *collision;
  uint32_t hash;
  char *phase, *module;
  uint64_t calls, inclusive, self, count;
} ProfileRecord;

static int enabled = -1;
static uint64_t started;

typedef struct ProfileScope {
  struct ProfileScope *parent;
  ProfileRecord *record;
  uint64_t start, children, token;
} ProfileScope;

static ProfileScope *active;
static uint64_t next_token, abandoned;
static ProfileRecord *records, **last = &records;
static ProfileRecord **buckets;
static size_t bucket_count, record_count;

static uint64_t now(void) {
#ifdef _WIN32
  LARGE_INTEGER ticks, frequency;
  if (!QueryPerformanceCounter(&ticks) || !QueryPerformanceFrequency(&frequency)) {
    fputs("ziran: cannot read compiler profile clock\n", stderr);
    exit(1);
  }
  return (uint64_t)(ticks.QuadPart / frequency.QuadPart) * 1000000000 +
         (uint64_t)(ticks.QuadPart % frequency.QuadPart) * 1000000000 /
             (uint64_t)frequency.QuadPart;
#else
  struct timespec time;
  if (clock_gettime(CLOCK_MONOTONIC, &time)) {
    fputs("ziran: cannot read compiler profile clock\n", stderr);
    exit(1);
  }
  return (uint64_t)time.tv_sec * 1000000000 + (uint64_t)time.tv_nsec;
#endif
}

static void text(const char *value) {
  fputc('"', stderr);
  for (const unsigned char *p = (const unsigned char *)value; *p; p++) {
    if (*p == '"' || *p == '\\') {
      fputc('\\', stderr);
      fputc(*p, stderr);
    } else if (*p < 32 || *p >= 127) {
      /* File names are bytes; this also keeps arbitrary POSIX paths valid JSON. */
      fprintf(stderr, "\\u%04x", *p);
    } else {
      fputc(*p, stderr);
    }
  }
  fputc('"', stderr);
}

static void close_scope(uint64_t end) {
  ProfileScope *scope = active;
  uint64_t elapsed = end - scope->start;
  ProfileRecord *r = scope->record;
  r->calls++;
  r->inclusive += elapsed;
  r->self += elapsed - scope->children;
  active = scope->parent;
  if (active) {
    active->children += elapsed;
  }
  free(scope);
}

static void report(void) {
  int incomplete = active != NULL || abandoned != 0;
  uint64_t end = now();
  uint64_t elapsed = end - started;
  while (active) {
    abandoned++;
    close_scope(end);
  }
  uint64_t measured = 0;
  for (ProfileRecord *r = records; r; r = r->next) {
    measured += r->self;
  }
  fprintf(stderr,
          "{\"compiler_profile\":1,\"elapsed_ns\":%llu,\"incomplete\":%s,\"abandoned_"
          "scopes\":%llu,"
          "\"unscoped_ns\":%llu,\"records\":[",
          (unsigned long long)elapsed, incomplete ? "true" : "false",
          (unsigned long long)abandoned, (unsigned long long)(elapsed - measured));
  for (ProfileRecord *r = records; r;) {
    fputs("{\"phase\":", stderr);
    text(r->phase);
    fputs(",\"module\":", stderr);
    text(r->module);
    fprintf(stderr,
            ",\"calls\":%llu,\"inclusive_ns\":%llu,\"self_ns\":%llu,\"count\":%llu}",
            (unsigned long long)r->calls, (unsigned long long)r->inclusive,
            (unsigned long long)r->self, (unsigned long long)r->count);
    ProfileRecord *next = r->next;
    if (next) {
      fputc(',', stderr);
    }
    free(r->phase);
    free(r->module);
    free(r);
    r = next;
  }
  free(buckets);
  fputs("]}\n", stderr);
}

static int profiling(void) {
  if (enabled < 0) {
    const char *value = getenv("ZIRAN_COMPILER_PROFILE");
    enabled = value && !strcmp(value, "1");
    if (enabled) {
      started = now();
      if (atexit(report)) {
        fputs("ziran: cannot register compiler profile report\n", stderr);
        exit(1);
      }
    }
  }
  return enabled;
}

static char *copy(const char *value) {
  size_t length = strlen(value) + 1;
  char *result = malloc(length);
  if (!result) {
    fputs("ziran: out of memory recording compiler profile\n", stderr);
    exit(1);
  }
  memcpy(result, value, length);
  return result;
}

/* Hash the phase including its terminator to separate the two byte strings. */
static uint32_t record_hash(const char *phase, const char *module) {
  uint32_t hash = 2166136261u;
  do {
    hash = (hash ^ (unsigned char)*phase) * 16777619u;
  } while (*phase++);
  while (*module) {
    hash = (hash ^ (unsigned char)*module++) * 16777619u;
  }
  return hash;
}

/* Scopes hold record pointers. Rebuild only the bucket chains, leaving both
 * those addresses and the first-seen order used by report() unchanged. */
static void grow_index(void) {
  size_t size = bucket_count ? bucket_count * 2 : 64;
  ProfileRecord **table = size > bucket_count && size <= SIZE_MAX / sizeof *table
                              ? calloc(size, sizeof *table)
                              : NULL;
  if (!table) {
    fputs("ziran: out of memory recording compiler profile\n", stderr);
    exit(1);
  }
  for (ProfileRecord *r = records; r; r = r->next) {
    size_t slot = r->hash & (size - 1);
    r->collision = table[slot];
    table[slot] = r;
  }
  free(buckets);
  buckets = table;
  bucket_count = size;
}

static ProfileRecord *record(const char *phase, const char *module) {
  if (!module) {
    module = "";
  }
  uint32_t hash = record_hash(phase, module);
  if (bucket_count) {
    for (ProfileRecord *r = buckets[hash & (bucket_count - 1)]; r; r = r->collision) {
      if (r->hash == hash && !strcmp(phase, r->phase) && !strcmp(module, r->module)) {
        return r;
      }
    }
  }
  if (record_count == bucket_count) {
    grow_index();
  }
  ProfileRecord *r = calloc(1, sizeof *r);
  if (!r) {
    fputs("ziran: out of memory recording compiler profile\n", stderr);
    exit(1);
  }
  r->phase = copy(phase);
  r->module = copy(module);
  size_t slot = hash & (bucket_count - 1);
  r->hash = hash;
  r->collision = buckets[slot];
  buckets[slot] = r;
  record_count++;
  *last = r;
  last = &r->next;
  return r;
}

void compiler_profile_enter(CompilerProfile *scope, const char *phase,
                            const char *module) {
  scope->token = 0;
  if (!profiling()) {
    return;
  }
  ProfileScope *state = calloc(1, sizeof *state);
  if (!state) {
    fputs("ziran: out of memory recording compiler profile\n", stderr);
    exit(1);
  }
  state->record = record(phase, module);
  state->parent = active;
  state->token = scope->token = ++next_token;
  active = state;
  state->start = now();
}

void compiler_profile_leave(CompilerProfile *scope) {
  if (!scope->token) {
    return;
  }
  uint64_t end = now();
  while (active && active->token != scope->token) {
    abandoned++;
    close_scope(end);
  }
  if (active) {
    close_scope(end);
  }
  scope->token = 0;
}

void compiler_profile_count(const char *name, uint64_t count) {
  if (profiling()) {
    record(name, NULL)->count += count;
  }
}

int compiler_profile_enabled(void) {
  return profiling();
}
