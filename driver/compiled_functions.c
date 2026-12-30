/* Which functions a web build compiles ahead of time. A package or project
 * names them in compiled-functions.txt; every other function is interpreted.
 * The list only decides speed, never what a program does. */
#include "driver.h"
#include "packages/packages.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COMPILED_FUNCTIONS "compiled-functions.txt"
static const char header[] = "# ziran-compiled-functions-v1";
static const char scheme[] = "package://";

typedef struct FunctionList {
  /* The package that owns the list, or NULL for the project itself. */
  const char *package, *directory;
  struct FunctionList *next;
} FunctionList;

static char *program_text(Driver *d, const ZxProgram *p, uint32_t id) {
  char *bytes = zx_to_utf8(d->runtime, p->strings[id]);
  char *text = source_text(&d->arena, bytes, strlen(bytes));
  free(bytes);
  return text;
}

/* The folder the program's sources of package NAME come from. */
static const char *package_folder(Driver *d, const char *name) {
  if (d->project_root) {
    const char *link =
        package_link_path(d->runtime, &d->arena, d->project_root,
                          package_links(d->runtime, &d->arena, d->project_root), name);
    if (link) {
      return link;
    }
  }
  if (d->sdk_lock) {
    const char *installed = package_directory(&d->arena, d->sdk_lock, name);
    if (host_exists(installed)) {
      return installed;
    }
  }
  /* The compiler links some packages from the SDK without a lock entry. */
  return strncmp(name, "ziran/", 6)
             ? NULL
             : driver_path(d, driver_path(d, d->root, "modules"), package_slug(name));
}

/* Splits a module ID into its package, NULL for the project's own modules, and
 * its path inside that package or project. */
static const char *module_path(Driver *d, const char *id, const char **package) {
  *package = NULL;
  if (!strncmp(id, scheme, sizeof scheme - 1)) {
    const char *name = id + sizeof scheme - 1, *slash = strchr(name, '/');
    slash = slash ? strchr(slash + 1, '/') : NULL;
    if (slash) {
      *package = source_text(&d->arena, name, (size_t)(slash - name));
      return slash + 1;
    }
  }
  if (!d->app_root || !d->project_root) {
    return NULL;
  }
  const char *path = driver_path(d, d->app_root, id);
  size_t length = strlen(d->project_root);
  return !strncmp(path, d->project_root, length) && path[length] == '/'
             ? path + length + 1
             : NULL;
}

/* The entry module's ID has no extension. */
static int same_path(const char *listed, const char *module) {
  size_t length = strlen(module);
  const char *base = strrchr(module, '/'), *rest = listed + length;
  if (strncmp(listed, module, length)) {
    return 0;
  }
  return !*rest ||
         (!strchr(base ? base : module, '.') && *rest == '.' && !strchr(rest, '/'));
}

static int word_byte(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '_' || c == '$' || (unsigned char)c >= 128;
}

/* Looks for WORD in FILE and in the C files it includes from beside it. */
static int source_has(Driver *d, const char *file, const char *word, int depth) {
  if (!host_exists(file)) {
    return 0;
  }
  const char *text = driver_read(d, file, NULL);
  size_t length = strlen(word);
  for (const char *at = text; (at = strstr(at, word)); at++) {
    if ((at == text || !word_byte(at[-1])) && !word_byte(at[length])) {
      return 1;
    }
  }
  /* A C macro can put the name together, as in math_##name. */
  char *paste = source_alloc(&d->arena, length + 3);
  for (size_t part = 1; strstr(text, "##") && part < length; part++) {
    memcpy(paste, word, part);
    strcpy(paste + part, "##");
    if (strstr(text, paste)) {
      return 1;
    }
  }
  static const char include[] = "#include \"";
  const char *slash = strrchr(file, '/');
  const char *folder = source_text(&d->arena, file, (size_t)(slash - file));
  for (const char *at = text; depth && (at = strstr(at, include));) {
    at += sizeof include - 1;
    const char *name = source_text(&d->arena, at, strcspn(at, "\"\n"));
    if (source_has(d, driver_path(d, folder, name), word, depth - 1)) {
      return 1;
    }
  }
  return 0;
}

/* An image leaves out functions a program doesn't use. Only a name that is also
 * gone from the source is out of date. Generated names appear in no source. */
static int function_exists(Driver *d, const char *directory, const char *path,
                           const char *name) {
  const char *file = driver_path(d, directory, path);
  const char *word = name + strlen(name);
  while (word > name && word_byte(word[-1])) {
    word--;
  }
  if (!*word || strchr(name, ' ') || !strncmp(name, "__c_", 4) ||
      !strcmp(name, "anonymous")) {
    return host_exists(file);
  }
  return source_has(d, file, word, 4);
}

/* A NULL path accepts any file of the package or project. */
static int select_function(Driver *d, const ZxProgram *p, const FunctionList *list,
                           const char *path, const char *name,
                           unsigned char *selected) {
  int found = 0;
  ZxHeap *wanted = zx_utf8(d->runtime, name).heap;
  for (uint32_t i = 0; i < p->function_count; i++) {
    ZxHeap *own = p->strings[p->functions[i].name].heap;
    if (own->length != wanted->length ||
        memcmp(own->text, wanted->text, wanted->length * 2)) {
      continue;
    }
    const char *package;
    const char *id = program_text(d, p, p->modules[p->functions[i].module].id);
    const char *module = module_path(d, id, &package);
    if (module && !package == !list->package &&
        (!package || !strcmp(package, list->package)) &&
        (!path || same_path(path, module))) {
      selected[i] = found = 1;
    }
  }
  return found;
}

static int read_list(Driver *d, const ZxProgram *p, const FunctionList *list,
                     unsigned char *selected) {
  const char *file = driver_path(d, list->directory, COMPILED_FUNCTIONS);
  if (!host_exists(file)) {
    return 0;
  }
  int found = 0, line = 0;
  for (char *row = driver_read(d, file, NULL), *next; row; row = next) {
    next = strchr(row, '\n');
    if (next) {
      *next++ = 0;
    }
    if (!line++) {
      if (strcmp(row, header)) {
        zx_error("%s must start with \"%s\"", file, header);
      }
      continue;
    }
    if (!*row || *row == '#') {
      continue;
    }
    char *name = strchr(row, '\t');
    if (!name || !name[1]) {
      zx_error("%s:%d: expected a source file, a tab and a function name", file, line);
    }
    *name++ = 0;
    if (!package_subpath(row)) {
      zx_error("%s:%d: invalid source file %s", file, line, row);
    }
    /* The linker keeps one of several equal functions, such as a helper from a
     * shared header, under the file it met first. */
    if (select_function(d, p, list, row, name, selected) ||
        (list->package && select_function(d, p, list, NULL, name, selected))) {
      found = 1;
    } else if (!function_exists(d, list->directory, row, name)) {
      fprintf(stderr, "ziran: %s:%d: %s has no function %s; record the list again\n",
              file, line, row, name);
    }
  }
  return found;
}

/* One byte for each function of PROGRAM, or NULL when no list names one. OWN tells
 * whether the project's own list does. */
unsigned char *driver_compiled_functions(Driver *d, const ZxProgram *program,
                                         int *own) {
  FunctionList project = {.directory = d->project_root}, *lists = NULL;
  if (d->project_root) {
    lists = &project;
  }
  for (uint32_t i = 0; i < program->module_count; i++) {
    const char *package;
    module_path(d, program_text(d, program, program->modules[i].id), &package);
    FunctionList *known = lists;
    while (package && known && (!known->package || strcmp(known->package, package))) {
      known = known->next;
    }
    const char *directory = package && !known ? package_folder(d, package) : NULL;
    if (directory) {
      FunctionList *list = source_alloc(&d->arena, sizeof *list);
      *list = (FunctionList){package, directory, lists};
      lists = list;
    }
  }
  unsigned char *selected =
      calloc(program->function_count ? program->function_count : 1, 1);
  if (!selected) {
    zx_error("out of memory");
  }
  int found = *own = 0;
  for (FunctionList *list = lists; list; list = list->next) {
    int named = read_list(d, program, list, selected);
    found |= named;
    if (list == &project) {
      *own = named;
    }
  }
  if (!found) {
    free(selected);
    return NULL;
  }
  return selected;
}
