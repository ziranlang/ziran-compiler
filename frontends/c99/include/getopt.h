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

char *optarg;
int optind = 1, opterr = 1, optopt = '?', optreset;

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
  static char *cursor;
  static int first = -1, last = -1;
  optarg = NULL;
  if (!optind || optreset) {
    cursor = NULL;
    first = last = -1;
    optreset = 0;
    if (!optind) {
      optind = 1;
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
  if (!cursor || !*cursor) {
    if (permute && first >= 0 && last >= 0 && optind > last) {
      __c_group_args((char **)argv, first, last, optind);
      first += optind - last;
      last = optind;
    }
    while (optind < argc && (argv[optind][0] != '-' || !argv[optind][1])) {
      if (mode == '-') {
        optarg = argv[optind++];
        return 1;
      }
      if (!permute) {
        return -1;
      }
      if (first < 0) {
        first = optind;
      }
      last = ++optind;
    }
    if (optind >= argc || !strcmp(argv[optind], "--")) {
      if (optind < argc) {
        optind++;
        if (first >= 0) {
          __c_group_args((char **)argv, first, last, optind);
          first++;
        }
      }
      if (first >= 0) {
        optind = first;
      }
      first = last = -1;
      return -1;
    }
    cursor = argv[optind] + 1;
    int two = *cursor == '-';
    if (table && (two || (only && (cursor[1] || !strchr(spec, *cursor))))) {
      char *word = cursor + two;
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
      if (chosen != -1 || two || !strchr(spec, *cursor)) {
        optind++;
        cursor = NULL;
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
          if (optind >= argc) {
            return __c_option_error(argv, silent, 1, o->flag ? 0 : o->val, word);
          }
          optarg = argv[optind++];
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
  int key = (unsigned char)*cursor++;
  const char *item = strchr(spec, key);
  char option[2] = {(char)key, 0};
  if (!*cursor) {
    optind++;
    cursor = NULL;
  }
  if (!item || key == ':') {
    return __c_option_error(argv, silent, 0, key, option);
  }
  if (item[1] == ':') {
    if (cursor) {
      optarg = cursor;
      cursor = NULL;
      optind++;
    } else if (item[2] != ':') {
      if (optind >= argc) {
        return __c_option_error(argv, silent, 1, key, option);
      }
      optarg = argv[optind++];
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
