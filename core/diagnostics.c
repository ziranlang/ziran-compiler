#include "source.h"
#include <stdlib.h>
#include <string.h>

typedef struct SourceDiagnostic {
  struct SourceDiagnostic *next;
  Source *source;
  size_t at, end;
  int syntax;
  size_t order;
  unsigned long code;
  char message[];
} SourceDiagnostic;

typedef struct {
  Source *source;
  size_t offset, line, column;
} DiagnosticCursor;

static void print_position_from(Source *s, size_t at, DiagnosticCursor *cursor) {
  for (SourcePosition *p = s->arena ? s->arena->positions : NULL; p; p = p->previous) {
    if (p->generated != s) {
      continue;
    }
    for (size_t i = source_point_count(p); i;) {
      SourcePoint point = source_point(p, --i);
      if (point.offset <= at) {
        s = p->original;
        at = point.origin;
        goto mapped;
      }
    }
  }
mapped:
  /* Diagnostics normally arrive in source order. Generated locations can
   * map to a different file or an earlier byte in the same source. */
  if (cursor->source != s || at < cursor->offset) {
    *cursor = (DiagnosticCursor){.source = s, .line = 1, .column = 1};
  }
  size_t line = cursor->line, column = cursor->column;
  size_t i = cursor->offset;
  for (; i < at && i < s->length; i++) {
    const unsigned char *text = (const unsigned char *)s->text;
    unsigned char ch = text[i];
    if (ch == '\r' || ch == '\n') {
      if (ch != '\n' || !i || text[i - 1] != '\r') {
        line++;
      }
      column = 1;
    } else if (ch == 0xe2 && i + 2 < s->length && text[i + 1] == 0x80 &&
               (text[i + 2] == 0xa8 || text[i + 2] == 0xa9)) {
      line++;
      column = 1;
      i += 2;
    } else if ((ch & 0xc0) != 0x80) {
      /* Offsets in the parser are bytes. TypeScript reports UTF-16 columns. */
      column += ch >= 0xf0 ? 2 : 1;
    }
  }
  cursor->offset = i;
  cursor->line = line;
  cursor->column = column;
  fprintf(stderr, "%s:%zu:%zu: ", s->path, line, column);
}

static void print_position(Source *s, size_t at) {
  print_position_from(s, at, &(DiagnosticCursor){0});
}

int source_ignored_line(const Source *s, size_t at) {
  for (SourceIgnoredLine *line = s->ignored_lines; line; line = line->next) {
    if (at >= line->start && at < line->end) {
      return 1;
    }
  }
  return 0;
}

static void record_diagnostic(Source *s, size_t at, size_t end, int syntax,
                              const char *format, va_list input) {
  /* Independently checked roots still need imported declarations and types.
   * Recoverable diagnostics belong to the file that owns the source span. */
  if (s->arena->diagnostic_root && s->path &&
      strcmp(s->arena->diagnostic_root, s->path)) {
    s->arena->dependency_diagnostics = 1;
    return;
  }
  /* Comment directives suppress semantic diagnostics on the following
   * source line. Parse errors must still be reported. */
  if (!syntax && source_ignored_line(s, at)) {
    return;
  }
  va_list args;
  va_copy(args, input);
  int length = vsnprintf(NULL, 0, format, args);
  va_end(args);
  if (length < 0) {
    source_error(s, at, "cannot format source diagnostic");
  }
  Arena *arena = s->arena;
  SourceDiagnostic *item = source_alloc(arena, sizeof *item + (size_t)length + 1);
  item->source = s;
  item->at = at;
  item->end = end > at ? end : at;
  item->syntax = syntax;
  va_copy(args, input);
  vsnprintf(item->message, (size_t)length + 1, format, args);
  va_end(args);
  if (!strncmp(item->message, "TS", 2)) {
    item->code = strtoul(item->message + 2, NULL, 10);
  }
  /* Checking a class or a forward reference can visit later declarations
   * first. Keep a reverse list so sequential diagnostics prepend cheaply. */
  SourceDiagnostic **slot = &arena->diagnostics;
  while (*slot && (*slot)->source == s && (*slot)->at >= at) {
    SourceDiagnostic *p = *slot;
    if (p->at == at) {
      /* A failed scan can also leave the parser expecting a token at the
       * same offset. Preserve the first syntax error at that position. */
      if (syntax && p->syntax) {
        return;
      }
      if (p->end == item->end && !strcmp(p->message, item->message)) {
        p->syntax |= syntax;
        return;
      }
      if (p->end < item->end || (p->end == item->end && p->code < item->code)) {
        break;
      }
    }
    slot = &p->next;
  }
  item->next = *slot;
  *slot = item;
  item->order = ++arena->diagnostic_count;
}

void source_diagnostic(Source *s, size_t at, const char *format, ...) {
  va_list args;
  va_start(args, format);
  record_diagnostic(s, at, at, 0, format, args);
  va_end(args);
}

/* Two nested expressions can start at the same token. TypeScript orders
 * the shorter span first and de-duplicates only identical spans. */
void source_range_diagnostic(Source *s, size_t at, size_t end, const char *format,
                             ...) {
  va_list args;
  va_start(args, format);
  record_diagnostic(s, at, end, 0, format, args);
  va_end(args);
}

static _Noreturn void refuse_module(Source *s, size_t at, const char *format,
                                    va_list args) {
  char text[512];
  vsnprintf(text, sizeof text, format, args);
  source_warning(s, at, text);
  s->arena->module_error = source_text(s->arena, text, strlen(text));
  longjmp(*s->arena->module_syntax, 1);
}

void source_syntax_diagnostic(Source *s, size_t at, const char *format, ...) {
  /* A constant eval or Function body must raise its own SyntaxError, even
   * when the scanner can recover and read the rest of the outer file. */
  if (s->arena->script_syntax) {
    longjmp(*s->arena->script_syntax, 1);
  }
  va_list args;
  va_start(args, format);
  if (s->arena->module_syntax) {
    refuse_module(s, at, format, args);
  }
  record_diagnostic(s, at, at, 1, format, args);
  va_end(args);
}

/* Forget the diagnostics after the first COUNT, which came from checking something with
 * types that turned out too narrow. */
void source_discard_diagnostics(Arena *arena, size_t count) {
  for (SourceDiagnostic **slot = &arena->diagnostics; *slot;) {
    if ((*slot)->order > count) {
      *slot = (*slot)->next;
    } else {
      slot = &(*slot)->next;
    }
  }
  arena->diagnostic_count = count;
}

static void print_diagnostics(Arena *arena) {
  SourceDiagnostic *ordered = NULL;
  while (arena && arena->diagnostics) {
    SourceDiagnostic *item = arena->diagnostics;
    arena->diagnostics = item->next;
    item->next = ordered;
    ordered = item;
  }
  /* A malformed source has no reliable semantic result. Preserve all its
   * parser errors, and keep diagnostics for other files independent. */
  Source *source = NULL;
  DiagnosticCursor cursor = {0};
  int malformed = 0;
  for (SourceDiagnostic *p = ordered; p; p = p->next) {
    if (source != p->source) {
      source = p->source;
      malformed = 0;
      for (SourceDiagnostic *q = ordered; q && !malformed; q = q->next) {
        malformed = q->source == source && q->syntax;
      }
    }
    if (!p->syntax && malformed) {
      continue;
    }
    print_position_from(p->source, p->at, &cursor);
    fprintf(stderr, "%s\n", p->message);
  }
}

void source_finish_diagnostics(Arena *arena) {
  if (arena->diagnostics) {
    print_diagnostics(arena);
    exit(1);
  }
}

static _Noreturn void fatal_diagnostic(Source *s, size_t at, int syntax,
                                       const char *format, va_list args) {
  if (s->arena && s->arena->trial) {
    if (!s->arena->trial_silent) {
      print_position(s, at);
      vfprintf(stderr, format, args);
      fputc('\n', stderr);
    }
    longjmp(*s->arena->trial, 1);
  }
  /* Only a parser diagnostic inside a constant script belongs to the runtime
   * call. Unsupported compiler operations and binding failures remain fatal. */
  if (s->arena && s->arena->script_syntax &&
      (syntax || (!strncmp(format, "TS1", 3) && strspn(format + 3, "0123456789") == 3 &&
                  format[6] == ':'))) {
    longjmp(*s->arena->script_syntax, 1);
  }
  if (s->arena && s->arena->module_syntax &&
      (syntax || !strncmp(format, "TS1", 3) || !strncmp(format, "TS2300", 6) ||
       !strncmp(format, "TS2451", 6))) {
    refuse_module(s, at, format, args);
  }
  if (s->arena && s->arena->diagnostics && !strncmp(format, "TS", 2)) {
    record_diagnostic(s, at, at, syntax, format, args);
    print_diagnostics(s->arena);
  } else {
    print_diagnostics(s->arena);
    print_position(s, at);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
  }
  exit(1);
}

void source_warning(Source *s, size_t at, const char *message) {
  if (s->arena && s->arena->trial && s->arena->trial_silent) {
    return;
  }
  print_position(s, at);
  fprintf(stderr, "warning: %s\n", message);
}

_Noreturn void source_error(Source *s, size_t at, const char *format, ...) {
  va_list args;
  va_start(args, format);
  fatal_diagnostic(s, at, 0, format, args);
}

_Noreturn void source_syntax_error(Source *s, size_t at, const char *format, ...) {
  va_list args;
  va_start(args, format);
  fatal_diagnostic(s, at, 1, format, args);
}

Node *source_node(Source *s, int kind, size_t start) {
  Node *n = source_alloc(s->arena, sizeof *n);
  n->kind = kind;
  n->source = s;
  n->start = start;
  return n;
}

/* Share one import across the calls while retaining their source positions. */
void source_append_print(PrintProgram *program, Source *source, size_t at,
                         const char *text, size_t length) {
  if (!program->root) {
    Source *s = source_alloc(source->arena, sizeof *s);
    *s = (Source){.path = source->path, .text = "", .arena = source->arena};
    Node *root = program->root = source_node(s, N_BLOCK, 0);
    root->neutral_output = 1;
    root->literal_print = 1;
    Node *import = program->last = root->items = source_node(s, N_IMPORT, 0);
    import->text = "ziran";
    Node *binding = import->items = source_node(s, N_BIND, 0);
    binding->text = "print";
    binding->a = source_node(s, N_NAME, 0);
    binding->a->text = "print";
  }
  Source *s = program->root->source;
  Node *statement = program->last->next = source_node(s, N_EXPR, 0);
  program->last = statement;
  Node *call = statement->a = source_node(source, N_CALL, at);
  call->end = at + 1;
  call->a = source_node(s, N_NAME, 0);
  call->a->text = "print";
  Node *literal = call->items = source_node(s, N_STRING, 0);
  literal->text = text;
  literal->text_length = length;
}

Node *source_print_line(Source *source, size_t at, const char *text, size_t length) {
  PrintProgram program = {0};
  source_append_print(&program, source, at, text, length);
  return program.root;
}
