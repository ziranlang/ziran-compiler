#include "parser.h"
#include "../../core/language.h"
#include <string.h>

/* Kotlin scripts execute statements in source order without an explicit main.
 * Preserve header directives at file scope and never execute the shebang. */
static Node *kotlin_script_parse(Frontend *frontend, Source *source) {
  const char *start = source->text;
  if (!strncmp(start, "#!", 2)) {
    start += strcspn(start, "\r\n");
  }
  const char *body = start;
  for (;;) {
    const char *line = body + strspn(body, " \t\r\n");
    if (strncmp(line, "//", 2) && strncmp(line, "@file:", 6) &&
        (strncmp(line, "package", 7) || !strchr(" \t", line[7])) &&
        (strncmp(line, "import", 6) || !strchr(" \t", line[6]))) {
      break;
    }
    body = line + strcspn(line, "\r\n");
  }
  static const char entry[] = "\nfun main() {\n";
  static const char end[] = "\n}\n";
  size_t header = (size_t)(body - start);
  size_t statements = source->length - (size_t)(body - source->text);
  size_t length = header + sizeof entry - 1 + statements + sizeof end - 1;
  char *text = source_alloc(source->arena, length + 1);
  memcpy(text, start, header);
  memcpy(text + header, entry, sizeof entry - 1);
  memcpy(text + header + sizeof entry - 1, body, statements);
  memcpy(text + length - (sizeof end - 1), end, sizeof end);
  Source *program = source_alloc(source->arena, sizeof *program);
  *program = (Source){source->path, text, length, source->arena};
  return kotlin_parse(frontend, program);
}

static Node *parse(Frontend *frontend, Source *source, const char **files, size_t count,
                   int entry) {
  (void)entry;
  size_t length = strlen(source->path);
  return count ? kotlin_package_parse(frontend, source, files, count)
         : length > 4 && !strcmp(source->path + length - 4, ".kts")
             ? kotlin_script_parse(frontend, source)
             : kotlin_parse(frontend, source);
}

const Language kotlin_language = {.parse = parse};
