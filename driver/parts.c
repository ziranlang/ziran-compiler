#define _GNU_SOURCE
#include "parts.h"
#include "packages/packages.h"
#include "../../platform/image.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static char *joined(Driver *d, const char *start, const char *end) {
  size_t size = strlen(start) + strlen(end) + 1;
  char *text = source_alloc(&d->arena, size);
  snprintf(text, size, "%s%s", start, end);
  return text;
}

/* The part of PATH below DIRECTORY, or NULL. */
static const char *below(const char *path, const char *directory) {
  size_t length = strlen(directory);
  return !strncmp(path, directory, length) && path[length] == '/' ? path + length + 1
                                                                  : NULL;
}

/* A path as one file name. */
static char *flat(Driver *d, const char *path) {
  char *name = source_text(&d->arena, path, strlen(path));
  for (char *p = name; *p; p++) {
    if (*p == '/') {
      *p = '.';
    }
  }
  return name;
}

const char *driver_sdk_build(Driver *d) {
  return package_sdk_build(&d->arena, d->root);
}

int driver_in_sdk(const Driver *d, const char *path) {
  return below(path, d->root) != NULL;
}

/* The folder of the module that owns PATH, and its build folder in BUILD. A single
 * program with its own C sources is its own module. */
static const char *module_folder(Driver *d, const char *path, const char **build) {
  char *own = NULL;
  const char *module = package_module(&d->arena, d->root, d->project_root, path, &own);
  *build = own;
  return module;
}

static const char *parts_folder(Driver *d, const char *build, const char *target) {
  const char *parts = package_parts(&d->arena, build, target);
  if (!parts) {
    zx_error("cannot write into build folder %s: %s", build, strerror(errno));
  }
  return parts;
}

const char *driver_parts_target(const Driver *d) {
  return d->windows ? "windows" : "linux";
}

const char *driver_parts(Driver *d, const char *path, const char *target) {
  const char *build;
  return module_folder(d, path, &build) ? parts_folder(d, build, target) : NULL;
}

/* Programs of files that are gone leave nothing behind. */
static void remove_old_programs(Driver *d, const char *parts) {
  char **names;
  int count = host_list(parts, &names);
  for (int i = 0; i < count; i++) {
    const char *directory = driver_path(d, parts, names[i]);
    const char *entry = driver_path(d, directory, "entry");
    if (host_readable(entry) && !host_exists(driver_read(d, entry, NULL))) {
      host_remove_tree(directory);
    }
    free(names[i]);
  }
  if (count >= 0) {
    free(names);
  }
}

/* The folder for program SOURCE of MODULE in PARTS. */
static const char *program_folder(Driver *d, const char *parts, const char *module,
                                  const char *source) {
  const char *name = below(source, module);
  const char *directory = driver_path(d, parts, flat(d, name ? name : source));
  const char *entry = driver_path(d, directory, "entry");
  if (!host_exists(entry)) {
    remove_old_programs(d, parts);
    driver_directory(entry);
    FILE *file = host_fopen(entry, "wb");
    if (!file || fputs(source, file) < 0 || fclose(file)) {
      zx_error("cannot write into build folder %s", directory);
    }
  }
  return directory;
}

static const char *project_build(Driver *d) {
  return !strcmp(d->project_root, d->root) ? driver_sdk_build(d)
                                           : driver_path(d, d->project_root, "build");
}

const char *driver_program_parts(Driver *d, const char *output, const char *target) {
  if (!d->project_root || !d->entry) {
    return NULL;
  }
  const char *build = project_build(d);
  return !output || below(output, build)
             ? program_folder(d, parts_folder(d, build, target), d->project_root,
                              d->entry)
             : NULL;
}

#if defined(__linux__) && !defined(__ANDROID__) && !defined(ZX_PORTABLE)
const char *driver_run_place(Driver *d, const char *input) {
  size_t length = strlen(input);
  char *path = strcmp(input, "-") ? host_realpath(input) : NULL;
  if (!path) {
    return NULL;
  }
  char *source = source_text(&d->arena, path, strlen(path)), *build;
  free(path);
  if (length > 3 && !strcmp(input + length - 3, ".zx")) {
    char place[PATH_MAX];
    return below(source, driver_sdk_build(d)) ||
                   zx_kept_image_place(source, place, sizeof place)
               ? source
               : NULL;
  }
  const char *module = package_module(&d->arena, d->root, NULL, source, &build);
  if (!module) {
    char *folder = source_text(&d->arena, source, strlen(source));
    if (!host_parent(folder)) {
      return NULL;
    }
    module = folder;
    build = package_path(&d->arena, folder, "build");
    const char *parts = driver_path(d, build, "parts/run");
    if (!host_exists(parts)) {
      /* A single file gets a build folder only when a launch has something to keep. */
      return !host_exists(build) || host_private_directory(build)
                 ? driver_path(
                       d, parts,
                       driver_path(d, flat(d, source + strlen(folder) + 1), "program"))
                 : NULL;
    }
  }
  /* A program starts also where nothing can be kept. */
  const char *parts = package_parts(&d->arena, build, "run");
  return parts && host_writable_directory(parts)
             ? driver_path(d, program_folder(d, parts, module, source), "program")
             : NULL;
}
#endif

#if defined(__linux__) && !defined(ZX_PORTABLE)
void driver_list_parts(Driver *d, const char *target, FILE *sources) {
  const char *program = program_folder(d, parts_folder(d, project_build(d), target),
                                       d->project_root, d->entry);
  printf("%s\n", program);
  char *line = NULL;
  size_t size = 0;
  for (ssize_t length; (length = getline(&line, &size, sources)) > 0;) {
    line[length - (line[length - 1] == '\n')] = '\0';
    printf("%s\n", driver_part_object(d, line, target, program, program));
  }
  free(line);
}
#endif

const char *driver_part_object(Driver *d, const char *source, const char *target,
                               const char *scratch, const char *program) {
  const char *build, *folder = program, *name = strrchr(source, '/');
  name = name ? name + 1 : source;
  if (!below(source, scratch)) {
    const char *module = module_folder(d, source, &build);
    if (module) {
      folder = parts_folder(d, build, target);
      name = flat(d, below(source, module));
    }
  }
  return driver_path(d, folder,
                     joined(d, source_text(&d->arena, name, strlen(name) - 2), ".o"));
}

HostLock *driver_parts_lock(const char *directory) {
  HostLock *lock = host_lock(directory, 1, 1);
  if (!lock) {
    zx_error("cannot lock build folder %s: %s", directory, strerror(errno));
  }
  return lock;
}

/* Everything that tells one version of a file from another. */
static int note_text(const char *path, const char *key, char *text, size_t size) {
  HostFileInfo info;
  if (host_stat(path, 0, &info) || info.kind != HOST_FILE || !info.size) {
    return 0;
  }
  int length = snprintf(text, size, "%s %llu %lld\n", key,
                        (unsigned long long)info.size, (long long)info.changed_ns);
  return length > 0 && (size_t)length < size;
}

const char *driver_part_note(Driver *d, const char *path) {
  return joined(d, path, ".from");
}

int driver_part_current(Driver *d, const char *path, const char *note,
                        const char *key) {
  (void)d;
  char wanted[160], text[160];
  FILE *file;
  if (!note_text(path, key, wanted, sizeof wanted) ||
      !(file = host_fopen(note, "rb"))) {
    return 0;
  }
  size_t length = fread(text, 1, sizeof text, file);
  fclose(file);
  return length == strlen(wanted) && !memcmp(text, wanted, length);
}

void driver_part_record(Driver *d, const char *path, const char *note,
                        const char *key) {
  char *staged = joined(d, note, ".XXXXXX"), text[160];
  FILE *file = note_text(path, key, text, sizeof text) ? host_temp_file(staged) : NULL;
  if (!file) {
    zx_error("cannot note what %s was made from", path);
  }
  int failed = fputs(text, file) < 0;
  failed |= fclose(file) != 0;
  if (failed || host_rename(staged, note)) {
    host_unlink(staged);
    zx_error("cannot write %s", note);
  }
}

void driver_part_replace(Driver *d, const char *staged, const char *path,
                         const char *note, const char *key) {
  int failed = host_rename(staged, path);
#ifdef _WIN32
  if (failed) {
    /* A program that runs keeps its libraries, under another name. */
    char *aside = joined(d, path, ".old-XXXXXX");
    FILE *file = host_temp_file(aside);
    failed = !file || fclose(file) || host_unlink(aside) || host_rename(path, aside) ||
             host_rename(staged, path);
  }
#endif
  if (failed) {
    int error = errno;
    host_unlink(staged);
    zx_error("cannot replace %s: %s", path, strerror(error));
  }
  driver_part_record(d, path, note, key);
}
