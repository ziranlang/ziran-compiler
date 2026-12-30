/* C for Linux: which macros exist before the first line, and where headers are. Part of
 * preproc.c. */
#ifndef ZIRAN_C99_LINUX_HEADERS_H
#define ZIRAN_C99_LINUX_HEADERS_H

/* The system's folders, after those of -I and Ziran's own few headers. */
static const char *const linux_folders[] = {
    "/usr/local/include", "/usr/include/x86_64-linux-gnu", "/usr/include"};

/* GNU's words that C has under another name are macros here. __GNUC__ is not defined:
 * programs then take their plain C path and need no assembler. */
static const char linux_definitions[] =
    "#define __ZIRAN__ 1\n"
    "#define __STDC__ 1\n"
    "#define __STDC_VERSION__ 201112L\n"
    "#define __STDC_HOSTED__ 1\n"
    "#define __STDC_UTF_16__ 1\n"
    "#define __STDC_UTF_32__ 1\n"
    "#define __STDC_IEC_559__ 1\n"
    "#define __STDC_ISO_10646__ 201706L\n"
    "#define __STDC_NO_COMPLEX__ 1\n"
    "#define __extension__\n"
    "#define __alignof__ _Alignof\n"
    "#define __alignof _Alignof\n"
    "#define __typeof__ typeof\n"
    "#define __typeof typeof\n"
    "#define __asm __asm__\n"
    "#define asm __asm__\n"
    "#define __thread _Thread_local\n"
    "#define __attribute __attribute__\n"
    "#define __inline inline\n"
    "#define __inline__ inline\n"
    "#define __const const\n"
    "#define __const__ const\n"
    "#define __volatile volatile\n"
    "#define __volatile__ volatile\n"
    "#define __signed signed\n"
    "#define __signed__ signed\n"
    "#define __restrict restrict\n"
    "#define __restrict__ restrict\n"
    "#define __has_include __has_include\n"
    "#define __has_include_next __has_include_next\n"
    "#define __has_attribute __has_attribute\n"
    "#define __has_builtin __has_builtin\n"
    "#define __atomic_test_and_set(object, order) "
    "((_Bool)__atomic_exchange_n((volatile unsigned char *)(object), 1, order))\n"
    "#define __atomic_clear(object, order) "
    "__atomic_store_n((volatile unsigned char *)(object), 0, order)\n"
    "#define __x86_64__ 1\n"
    "#define __x86_64 1\n"
    "#define __amd64__ 1\n"
    "#define __amd64 1\n"
    "#define __linux__ 1\n"
    "#define __linux 1\n"
    "#define linux 1\n"
    "#define __gnu_linux__ 1\n"
    "#define __unix__ 1\n"
    "#define __unix 1\n"
    "#define unix 1\n"
    "#define __ELF__ 1\n"
    "#define __LP64__ 1\n"
    "#define _LP64 1\n"
    "#define __OPTIMIZE__ 1\n"
    "#define __CHAR_BIT__ 8\n"
    "#define __BYTE_ORDER__ 1234\n"
    "#define __ORDER_LITTLE_ENDIAN__ 1234\n"
    "#define __ORDER_BIG_ENDIAN__ 4321\n"
    "#define __ORDER_PDP_ENDIAN__ 3412\n"
    "#define __FLOAT_WORD_ORDER__ 1234\n"
    "#define __SIZEOF_SHORT__ 2\n"
    "#define __SIZEOF_INT__ 4\n"
    "#define __SIZEOF_LONG__ 8\n"
    "#define __SIZEOF_LONG_LONG__ 8\n"
    "#define __SIZEOF_POINTER__ 8\n"
    "#define __SIZEOF_SIZE_T__ 8\n"
    "#define __SIZEOF_PTRDIFF_T__ 8\n"
    "#define __SIZEOF_WCHAR_T__ 4\n"
    "#define __SIZEOF_WINT_T__ 4\n"
    "#define __SIZEOF_FLOAT__ 4\n"
    "#define __SIZEOF_DOUBLE__ 8\n"
    "#define __SIZEOF_LONG_DOUBLE__ 16\n"
    "#define __BIGGEST_ALIGNMENT__ 16\n"
    "#define __SIZE_TYPE__ unsigned long\n"
    "#define __PTRDIFF_TYPE__ long\n"
    "#define __WCHAR_TYPE__ int\n"
    "#define __WINT_TYPE__ unsigned int\n"
    "#define __INTPTR_TYPE__ long\n"
    "#define __UINTPTR_TYPE__ unsigned long\n"
    "#define __INTMAX_TYPE__ long\n"
    "#define __UINTMAX_TYPE__ unsigned long\n"
    "#define __INT8_TYPE__ signed char\n"
    "#define __INT16_TYPE__ short\n"
    "#define __INT32_TYPE__ int\n"
    "#define __INT64_TYPE__ long\n"
    "#define __UINT8_TYPE__ unsigned char\n"
    "#define __UINT16_TYPE__ unsigned short\n"
    "#define __UINT32_TYPE__ unsigned int\n"
    "#define __UINT64_TYPE__ unsigned long\n"
    "#define __CHAR16_TYPE__ unsigned short\n"
    "#define __CHAR32_TYPE__ unsigned int\n"
    "#define __SCHAR_MAX__ 127\n"
    "#define __SHRT_MAX__ 32767\n"
    "#define __INT_MAX__ 2147483647\n"
    "#define __LONG_MAX__ 9223372036854775807L\n"
    "#define __LONG_LONG_MAX__ 9223372036854775807LL\n"
    "#define __WCHAR_MAX__ 2147483647\n"
    "#define __WCHAR_MIN__ (-__WCHAR_MAX__ - 1)\n"
    "#define __WINT_MAX__ 4294967295U\n"
    "#define __PTRDIFF_MAX__ 9223372036854775807L\n"
    "#define __SIZE_MAX__ 18446744073709551615UL\n"
    "#define __INTMAX_MAX__ 9223372036854775807L\n"
    "#define __UINTMAX_MAX__ 18446744073709551615UL\n"
    "#define __ATOMIC_RELAXED 0\n"
    "#define __ATOMIC_CONSUME 1\n"
    "#define __ATOMIC_ACQUIRE 2\n"
    "#define __ATOMIC_RELEASE 3\n"
    "#define __ATOMIC_ACQ_REL 4\n"
    "#define __ATOMIC_SEQ_CST 5\n"
    "#define __GCC_ATOMIC_POINTER_LOCK_FREE 2\n"
    "#define __GCC_ATOMIC_INT_LOCK_FREE 2\n"
    "#define __GCC_ATOMIC_LONG_LOCK_FREE 2\n"
    "#define __GCC_ATOMIC_LLONG_LOCK_FREE 2\n";

static CTok *header_tokens(C99 *c, const char *path, char *text, size_t length,
                           size_t *count, const char **guard);

static void linux_macros(C99 *c, CPreproc *p) {
  size_t count, kept = c->count;
  CTok *tokens = c->tokens;
  c->tokens = header_tokens(c, "<built in>", (char *)linux_definitions,
                            sizeof linux_definitions - 1, &count, NULL);
  for (size_t i = 0; i < count;) {
    size_t end = i + 1;
    while (end < count && c->tokens[end].line == c->tokens[i].line) {
      end++;
    }
    i += 2;
    define_macro(c, p, &i, end);
    i = end;
  }
  c->tokens = tokens;
  c->count = kept;
}

/* Ziran's own folder of headers that belong to a compiler, like stdarg.h. */
static const char *linux_own_folder(C99 *c) {
  return package_path(&c->frontend->arena, c->frontend->compiler_root,
                      "src/compiler/frontends/c99/linux");
}

/* The text of an included file, or NULL. With `next`, only from the folders after the
 * one that holds the file FROM. */
static char *linux_include(C99 *c, const char *spelling, const char *from, int angle,
                           int next, const char **resolved) {
  Arena *arena = &c->frontend->arena;
  if (spelling[0] == '/') {
    *resolved = spelling;
    return read_file(c, spelling);
  }
  if (!angle && !next) {
    const char *path = collapse_include(arena, directory_of(c, from), spelling);
    char *text = read_file(c, path);
    if (text) {
      *resolved = path;
      return text;
    }
  }
  int waiting = next;
  const char *const *arg = c->frontend->c_defines;
  for (size_t system = 0; system <= sizeof linux_folders / sizeof *linux_folders;) {
    const char *folder;
    if (arg && *arg) {
      const char *option = *arg++;
      if (!strcmp(option, "-include") || !strcmp(option, "-U")) {
        arg++;
        continue;
      }
      if (strcmp(option, "-I")) {
        continue;
      }
      folder = *arg++;
    } else {
      folder = system ? linux_folders[system - 1] : linux_own_folder(c);
      system++;
    }
    const char *path = package_path(arena, folder, spelling);
    if (waiting) {
      waiting = strcmp(path, from) != 0;
      continue;
    }
    char *text = read_file(c, path);
    if (text) {
      *resolved = path;
      return text;
    }
  }
  return NULL;
}

/* __has_include and the like in a condition. *AT is the token before the bracket and
 * becomes the one that closes it. */
static long long linux_question(C99 *c, CTok *tokens, size_t *at, size_t end) {
  static const char *const attributes[] = {
      "aligned", "packed",        "weak",  "visibility", "noinline",
      "cold",    "always_inline", "used",  "unused",     "noreturn",
      "format",  "vector_size",   "const", "pure",       "fallthrough"};
  static const char *const builtins[] = {
      "__builtin_bswap16",       "__builtin_bswap32",      "__builtin_bswap64",
      "__builtin_clz",           "__builtin_clzll",        "__builtin_ctz",
      "__builtin_ctzll",         "__builtin_popcount",     "__builtin_popcountll",
      "__builtin_expect",        "__builtin_unreachable",  "__builtin_add_overflow",
      "__builtin_sub_overflow",  "__builtin_mul_overflow", "__builtin_trap",
      "__builtin_frame_address", "__builtin_constant_p",   "__builtin_switch_stack",
      "__builtin_choose_expr",   "__atomic_load_n",        "__builtin_saved_registers"};
  const CTok *question = tokens + *at;
  size_t i = *at + 1;
  if (i >= end || tokens[i].kind != '(') {
    c99_error(c, question->line, question->file, "%s needs an argument in brackets",
              question->text);
  }
  size_t close = ++i;
  for (int depth = 1; close < end; close++) {
    depth += (tokens[close].kind == '(') - (tokens[close].kind == ')');
    if (!depth) {
      break;
    }
  }
  if (close >= end || close == i) {
    c99_error(c, question->line, question->file, "%s needs an argument in brackets",
              question->text);
  }
  *at = close;
  if (!strncmp(question->text, "__has_include", 13)) {
    int angle = tokens[i].kind == '<';
    char spelling[512];
    size_t used = 0;
    for (size_t k = i + (size_t)angle; k < close - (size_t)angle; k++) {
      if (used + tokens[k].length >= sizeof spelling) {
        return 0;
      }
      memcpy(spelling + used, tokens[k].text, tokens[k].length);
      used += tokens[k].length;
    }
    spelling[used] = 0;
    const char *resolved;
    return linux_include(c, spelling, question->file, angle, question->text[13] == '_',
                         &resolved) != NULL;
  }
  const char *name = tokens[i].text;
  size_t length = strlen(name);
  if (!strcmp(question->text, "__has_attribute")) {
    if (length > 4 && !strncmp(name, "__", 2) && !strcmp(name + length - 2, "__")) {
      name += 2;
      length -= 4;
    }
    for (size_t k = 0; k < sizeof attributes / sizeof *attributes; k++) {
      if (strlen(attributes[k]) == length && !strncmp(attributes[k], name, length)) {
        return 1;
      }
    }
  } else if (!strcmp(question->text, "__has_builtin")) {
    for (size_t k = 0; k < sizeof builtins / sizeof *builtins; k++) {
      if (!strcmp(builtins[k], name)) {
        return 1;
      }
    }
  }
  return 0;
}

/* Most pragmas only give advice. These would change what the program means. */
static void linux_pragma(C99 *c, CPreproc *p, const CTok *at, const CTok *tokens,
                         size_t count) {
  static const char *const refused[] = {"pack", "weak", "redefine_extname"};
  if (!count || !parameter_token(tokens->kind)) {
    return;
  }
  const char *word = tokens->text;
  if (!strcmp(word, "once")) {
    /* A macro with the name of the file, which no other macro can have. */
    CMacro *m = source_alloc(p->scratch, sizeof *m);
    m->name = at->file;
    m->hash = macro_hash(m->name);
    if (!macro_find(p, m->name)) {
      macro_insert(p, m);
    }
    return;
  }
  int push = !strcmp(word, "push_macro");
  if (push || !strcmp(word, "pop_macro")) {
    if (count != 4 || tokens[2].kind != C_TOK_STRING) {
      c99_error(c, at->line, at->file, "#pragma %s needs the name of a macro", word);
    }
    save_macro(p, tokens + 2, push);
    return;
  }
  for (size_t k = 0; k < sizeof refused / sizeof *refused; k++) {
    if (!strcmp(word, refused[k])) {
      c99_error(c, at->line, at->file, "#pragma %s is not supported", refused[k]);
    }
  }
}

/* _Pragma("TEXT") */
static void linux_pragma_text(C99 *c, CPreproc *p, const CTok *text) {
  C99 reader = {.frontend = c->frontend, .linux_c = 1};
  c99_lex(&reader, text->file, source_text(p->scratch, text->text, text->length),
          text->length);
  linux_pragma(c, p, text, reader.tokens, reader.count);
  free(reader.tokens);
}

#endif
