#ifndef ZIRAN_GETOPT_H
#define ZIRAN_GETOPT_H
#include <stdio.h>
#include <string.h>

#define no_argument 0
#define required_argument 1
#define optional_argument 2

struct option {
  const char *name;
  int has_arg;
  int *flag;
  int val;
};

/* Keep both the public values and a partially consumed option group in one
 * image-wide state, including when the next call is in a different C unit. */
struct __c_option_state {
  int initialized, index, errors, option, first, last;
  char *cursor;
};
struct __c_option_state __c_option_values;

static inline struct __c_option_state *__c_option_state_get(void) {
  struct __c_option_state *state = &__c_option_values;
  if (!state->initialized) {
    state->index = state->errors = 1;
    state->option = '?';
    state->first = state->last = -1;
    state->initialized = 1;
  }
  return state;
}

char *optarg;
int optreset;
#define optind (__c_option_state_get()->index)
#define opterr (__c_option_state_get()->errors)
#define optopt (__c_option_state_get()->option)

/* Keep a pending group of non-options ahead of the next option. Rotate it
 * behind that option only once any following argument has been consumed. */
static inline void __c_reverse_args(char **args, int begin, int end) {
  while (begin < --end) {
    char *p = args[begin];
    args[begin++] = args[end];
    args[end] = p;
  }
}

static inline void __c_group_args(char **args, int first, int last, int end) {
  __c_reverse_args(args, first, last);
  __c_reverse_args(args, last, end);
  __c_reverse_args(args, first, end);
}

static inline int __c_option_error(char *const *argv, int silent, int missing, int code,
                                   const char *text) {
  optopt = code;
  if (opterr && !silent) {
    fprintf(stderr, "%s: %s -- %s\n", argv[0],
            missing ? "option requires an argument" : "unknown option", text);
  }
  return missing && silent ? ':' : '?';
}

static inline int __c_options(int argc, char *const *argv, const char *spec,
                              const struct option *table, int *index, int only,
                              int permute) {
  struct __c_option_state *state = __c_option_state_get();
  optarg = NULL;
  if (!state->index || optreset) {
    state->cursor = NULL;
    state->first = state->last = -1;
    optreset = 0;
    if (!state->index) {
      state->index = 1;
    }
  }
  int mode = *spec;
  if (mode == '+' || mode == '-') {
    spec++;
    permute = 0;
  }
  int silent = *spec == ':';
  if (silent) {
    spec++;
  }
  if (!state->cursor || !*state->cursor) {
    if (permute && state->first >= 0 && state->last >= 0 &&
        state->index > state->last) {
      __c_group_args((char **)argv, state->first, state->last, state->index);
      state->first += state->index - state->last;
      state->last = state->index;
    }
    while (state->index < argc &&
           (argv[state->index][0] != '-' || !argv[state->index][1])) {
      if (mode == '-') {
        optarg = argv[state->index++];
        return 1;
      }
      if (!permute) {
        return -1;
      }
      if (state->first < 0) {
        state->first = state->index;
      }
      state->last = ++state->index;
    }
    if (state->index >= argc || !strcmp(argv[state->index], "--")) {
      if (state->index < argc) {
        state->index++;
        if (state->first >= 0) {
          __c_group_args((char **)argv, state->first, state->last, state->index);
          state->first++;
        }
      }
      if (state->first >= 0) {
        state->index = state->first;
      }
      state->first = state->last = -1;
      return -1;
    }
    state->cursor = argv[state->index] + 1;
    int two = *state->cursor == '-';
    if (table &&
        (two || (only && (state->cursor[1] || !strchr(spec, *state->cursor))))) {
      char *word = state->cursor + two;
      size_t n = strcspn(word, "=");
      int chosen = -1;
      for (int i = 0; table[i].name; i++) {
        if (strncmp(table[i].name, word, n)) {
          continue;
        }
        if (!table[i].name[n]) {
          chosen = i;
          break;
        }
        chosen = chosen == -1 ? i : -2;
      }
      if (chosen != -1 || two || !strchr(spec, *state->cursor)) {
        state->index++;
        state->cursor = NULL;
        if (chosen < 0) {
          return __c_option_error(argv, silent, 0, 0, word);
        }
        const struct option *o = table + chosen;
        if (word[n]) {
          if (!o->has_arg) {
            return __c_option_error(argv, silent, 0, o->flag ? 0 : o->val, word);
          }
          optarg = word + n + 1;
        } else if (o->has_arg == required_argument) {
          if (state->index >= argc) {
            return __c_option_error(argv, silent, 1, o->flag ? 0 : o->val, word);
          }
          optarg = argv[state->index++];
        }
        if (index) {
          *index = chosen;
        }
        if (o->flag) {
          *o->flag = o->val;
          return 0;
        }
        return o->val;
      }
    }
  }
  int key = (unsigned char)*state->cursor++;
  const char *item = strchr(spec, key);
  char option[2] = {(char)key, 0};
  if (!*state->cursor) {
    state->index++;
    state->cursor = NULL;
  }
  if (!item || key == ':') {
    return __c_option_error(argv, silent, 0, key, option);
  }
  if (item[1] == ':') {
    if (state->cursor) {
      optarg = state->cursor;
      state->cursor = NULL;
      state->index++;
    } else if (item[2] != ':') {
      if (state->index >= argc) {
        return __c_option_error(argv, silent, 1, key, option);
      }
      optarg = argv[state->index++];
    }
  }
  return key;
}

static inline int getopt(int argc, char *const *argv, const char *spec) {
  return __c_options(argc, argv, spec, NULL, NULL, 0, 0);
}

static inline int getopt_long(int argc, char *const *argv, const char *spec,
                              const struct option *table, int *index) {
  return __c_options(argc, argv, spec, table, index, 0, 1);
}

static inline int getopt_long_only(int argc, char *const *argv, const char *spec,
                                   const struct option *table, int *index) {
  return __c_options(argc, argv, spec, table, index, 1, 1);
}
#endif
