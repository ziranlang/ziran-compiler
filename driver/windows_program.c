/* What a Windows program needs around it: the graphics, storage and network
   libraries it links with, and the DLLs that must lie beside its executable. */
#define _GNU_SOURCE
#include "windows_program.h"
#include "packages/packages.h"
#include "../../platform/files.h"
#include "../../zx/sha256.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "../../platform/compat.h"

static const char pins_file[] = "tools/windows/libraries.txt";

static const char *build_file(Driver *d, const char *name) {
  const char *build = driver_environment(d, "BUILD_DIR");
  const char *directory = driver_path(d, d->root, build && *build ? build : "build");
  return driver_path(d, directory, name);
}

static _Noreturn void missing_library(Driver *d, const char *path) {
  zx_error("cannot find %s, which this program needs. Run \"make compiler-windows\" "
           "in %s to download it",
           path, d->root);
}

/* GCC on Windows replaces a long header path with the shorter one that the link
   leads to, and then looks for that header's neighbours in the wrong folder. */
void driver_windows_headers(Driver *d) {
  driver_argument(d, "-iquote");
  driver_argument(d, driver_path(d, d->root, "src/zx"));
}

#ifdef _WIN32
/* The Makefile's WINDOWS_TOOLCHAIN: an absolute XDG_CACHE_HOME, else the .cache
   folder in the user's profile, then ziran/windows-toolchain. */
static const char *toolchain_file(Driver *d, const char *name) {
  const char *cache = driver_environment(d, "XDG_CACHE_HOME");
  if (!cache || !host_absolute(cache)) {
    char *home = host_home();
    if (!home) {
      return NULL;
    }
    cache = driver_path(d, home, ".cache");
    free(home);
  }
  return driver_path(d, driver_path(d, cache, "ziran/windows-toolchain"), name);
}

const char *driver_windows_tool(Driver *d, const char *variable, const char *tool,
                                const char *fallback) {
  const char *configured = driver_environment(d, variable);
  if (configured && *configured) {
    return configured;
  }
  const char *path = toolchain_file(d, tool);
  return path && host_readable(path) ? path : fallback;
}
#endif

/* Select the startup renderer and its matching ANGLE import library together. */
static int windows_renderer(Driver *d) {
  int line = 0;
  const char *renderer = d->project_root
                             ? package_app_detail(d->runtime, &d->arena,
                                                  d->project_root, "renderer", &line)
                             : NULL;
  int cpu = renderer && !strcmp(renderer, "cpu");
  if (renderer && !cpu && strcmp(renderer, "gpu")) {
    zx_error("%s:%d: renderer must be \"gpu\" or \"cpu\", got \"%s\"",
             driver_path(d, d->project_root, PACKAGE_MANIFEST), line, renderer);
  }
  /* Earlier SDKs have only the GPU renderer, with no selector source. */
  const char *raster = driver_path(d, d->root, "src/platform/gpu/raster.c");
  if (!host_readable(raster)) {
    if (cpu) {
      zx_error("%s:%d: CPU rendering requires an SDK with %s",
               driver_path(d, d->project_root, PACKAGE_MANIFEST), line, raster);
    }
    return 0;
  }
  driver_argument(d, raster);
  driver_argument(d, driver_path(d, d->root,
                                 cpu ? "src/platform/windows/renderer_cpu.c"
                                     : "src/platform/windows/renderer_gpu.c"));
  return cpu;
}

void driver_windows_libraries(Driver *d, int data) {
  /* CPU programs import ANGLE only on demand, so the DLL is not bundled. */
  int cpu = windows_renderer(d);
  const char *const files[] = {
      "windows/include/EGL/egl.h",
      cpu ? "windows/lib/libangle_delay.a" : "windows/lib/libangle.a",
      cpu ? NULL : "av_libglesv2.dll", "windows/lib/libsqlite3.a", "sqlite3.dll"};
  size_t count = data ? 5 : 3;
  for (size_t i = 0; i < count; i++) {
    if (!files[i]) {
      continue;
    }
    const char *path = build_file(d, files[i]);
    if (!host_readable(path)) {
      missing_library(d, path);
    }
  }
  driver_argument(d, "-I");
  driver_argument(d, build_file(d, "windows/include"));
  driver_argument(d, "-L");
  driver_argument(d, build_file(d, "windows/lib"));
  const char *const libraries[] = {cpu ? "-langle_delay" : "-langle",
                                   "-lshell32",
                                   "-limm32",
                                   "-lgdi32",
                                   "-ld2d1",
                                   "-lwindowscodecs",
                                   "-lole32",
                                   NULL};
  for (size_t i = 0; libraries[i]; i++) {
    driver_argument(d, libraries[i]);
  }
  if (data) {
    driver_argument(d, "-lsqlite3");
  }
}

void driver_windows_store(Driver *d) {
  if (host_readable(build_file(d, "windows/lib/libsqlite3.a"))) {
    driver_argument(d, "-L");
    driver_argument(d, build_file(d, "windows/lib"));
  }
  driver_argument(d, "-lsqlite3");
}

void driver_windows_package(Driver *d, const char *package) {
  static const struct {
    const char *name, *flag, *files[3];
  } supplied[] = {
      {"libcurl",
       "-lcurl",
       {"windows/include/curl/curl.h", "windows/lib/libcurl.a", "libcurl-x64.dll"}}};

  size_t length = strcspn(package, " <>="), i = 0;
  while (i < sizeof supplied / sizeof *supplied &&
         (strlen(supplied[i].name) != length ||
          strncmp(supplied[i].name, package, length))) {
    i++;
  }
  if (i == sizeof supplied / sizeof *supplied) {
    zx_error("this program needs %s, which Ziran does not supply for Windows. Set "
             "ZIRAN_WINDOWS_PKG_CONFIG to a pkg-config that finds it",
             package);
  }
  for (size_t k = 0; k < 3; k++) {
    const char *path = build_file(d, supplied[i].files[k]);
    if (!host_readable(path)) {
      missing_library(d, path);
    }
  }
  driver_argument(d, "-I");
  driver_argument(d, build_file(d, "windows/include"));
  driver_argument(d, "-L");
  driver_argument(d, build_file(d, "windows/lib"));
  driver_argument(d, supplied[i].flag);
}

/* The checksum that libraries.txt records for a DLL, or NULL for other names. */
static const char *pinned_checksum(Driver *d, const char *name) {
  char *line = driver_read(d, driver_path(d, d->root, pins_file), NULL), *next;
  for (; *line; line = next) {
    size_t length = strcspn(line, "\r\n");
    next = line + length;
    next += strspn(next, "\r\n");
    line[length] = 0;
    char *space = strchr(line, ' ');
    if (*line != '#' && space && !strcasecmp(space + 1, name)) {
      *space = 0;
      return line;
    }
  }
  return NULL;
}

static uint32_t little(const unsigned char *bytes, size_t size) {
  uint32_t value = 0;
  while (size--) {
    value = value << 8 | bytes[size];
  }
  return value;
}

typedef struct {
  const unsigned char *bytes, *sections;
  size_t length, section_count;
  const char *path;
} Program;

/* Bytes of the file from a loaded address to the end of its section. */
static const unsigned char *loaded(const Program *p, uint32_t address, size_t *left) {
  for (size_t i = 0; i < p->section_count; i++) {
    const unsigned char *section = p->sections + 40 * i;
    uint32_t start = little(section + 12, 4), size = little(section + 16, 4),
             offset = little(section + 20, 4);
    if (address >= start && address - start < size && offset <= p->length &&
        size <= p->length - offset) {
      *left = size - (address - start);
      return p->bytes + offset + (address - start);
    }
  }
  zx_error("invalid Windows program %s", p->path);
}

/* The import table of a 64-bit program, or NULL when it imports nothing. */
static const unsigned char *import_table(Program *p, size_t *left) {
  size_t header = p->length >= 64 ? little(p->bytes + 60, 4) : p->length;
  if (header > p->length || p->length - header < 24 ||
      memcmp(p->bytes + header, "PE\0\0", 4)) {
    zx_error("invalid Windows program %s", p->path);
  }
  const unsigned char *file = p->bytes + header + 4, *optional = file + 20;
  size_t optional_size = little(file + 16, 2);
  p->section_count = little(file + 2, 2);
  if (optional_size < 128 || p->length - header - 24 < optional_size ||
      p->length - header - 24 - optional_size < p->section_count * 40 ||
      little(optional, 2) != 0x20b) {
    zx_error("invalid Windows program %s", p->path);
  }
  p->sections = optional + optional_size;
  uint32_t address = little(optional + 120, 4);
  return address ? loaded(p, address, left) : NULL;
}

/* Leave an identical file alone, so a rebuild works while another program from the
   same folder still uses the DLL. */
static void place(Driver *d, const char *source, const char *target) {
  if (host_exists(target)) {
    size_t length, existing_length;
    const char *bytes = driver_read(d, source, &length);
    const char *existing = driver_read(d, target, &existing_length);
    if (length == existing_length && !memcmp(bytes, existing, length)) {
      return;
    }
  }
  driver_directory(target);
  if (host_copy(source, target, 0)) {
    zx_error("cannot write %s: %s. Close programs that use it and build again", target,
             strerror(errno));
  }
}

static void place_pinned(Driver *d, const char *name, const char *checksum,
                         const char *directory) {
  const char *source = build_file(d, name);
  if (!host_readable(source)) {
    missing_library(d, source);
  }
  size_t length;
  const char *bytes = driver_read(d, source, &length);
  char digest[65];
  zx_sha256_hex(bytes, length, digest);
  if (strcmp(digest, checksum)) {
    zx_error("%s does not match its checksum in %s. Delete it and run "
             "\"make compiler-windows\" in %s",
             source, pins_file, d->root);
  }
  place(d, source, driver_path(d, directory, name));
  char *license = source_text(&d->arena, name, strlen(name));
  strcpy(strrchr(license, '.'), ".txt");
  license = driver_path(d, "licenses", license);
  source = build_file(d, license);
  if (!host_readable(source)) {
    missing_library(d, source);
  }
  place(d, source, driver_path(d, directory, license));
}

#ifdef _WIN32
/* The DLL that Windows would load, or NULL when it belongs to Windows itself. */
static const char *outside_windows(Driver *d, const char *program, const char *name) {
  if (!strncasecmp(name, "api-ms-win-", 11) || !strncasecmp(name, "ext-ms-", 7)) {
    return NULL;
  }
  char *found = host_find_program(name);
  if (!found) {
    zx_error("%s needs %s, which is not part of Windows. Put its folder on PATH, or "
             "name it in libraryPaths of the native.json that links it",
             program, name);
  }
  const char *path = source_text(&d->arena, found, strlen(found));
  free(found);
  const char *root = driver_environment(d, "SystemRoot");
  char *windows = root ? host_realpath(root) : NULL;
  size_t length = windows ? strlen(windows) : 0;
  int system = length && !strncasecmp(path, windows, length) && path[length] == '/';
  free(windows);
  return system ? NULL : path;
}
#endif

static const char *provider_library(Driver *d, const char *name) {
  ZxValue folders = d->library_paths;
  for (size_t i = 0; folders.type == ZX_ARRAY && i < folders.heap->length; i++) {
    char *folder = zx_to_utf8(d->runtime, folders.heap->items[i]);
    const char *path = driver_path(d, folder, name);
    free(folder);
    if (host_readable(path)) {
      return path;
    }
  }
  return NULL;
}

typedef struct Placed {
  const struct Placed *next;
  const char *name;
} Placed;

static void place_imports(Driver *d, const char *program, const char *directory,
                          const Placed *placed) {
  Program p = {.path = program};
  p.bytes = (const unsigned char *)driver_read(d, program, &p.length);
  size_t left;
  const unsigned char *import = import_table(&p, &left);
  for (; import && left >= 20 && little(import + 12, 4); import += 20, left -= 20) {
    size_t limit;
    const char *name = (const char *)loaded(&p, little(import + 12, 4), &limit);
    if (!memchr(name, 0, limit) || strpbrk(name, "/\\:") || !strchr(name, '.')) {
      zx_error("invalid Windows program %s", program);
    }
    const char *checksum = pinned_checksum(d, name);
    if (checksum) {
      place_pinned(d, name, checksum, directory);
      continue;
    }
    const char *source = provider_library(d, name);
#ifdef _WIN32
    if (!source) {
      source = outside_windows(d, program, name);
    }
#endif
    /* Two DLLs can import each other. */
    const Placed *known = placed;
    while (known && strcasecmp(known->name, name)) {
      known = known->next;
    }
    if (source && !known) {
      const Placed item = {placed, name};
      place(d, source, driver_path(d, directory, name));
      place_imports(d, source, directory, &item);
    }
  }
}

void driver_windows_dlls(Driver *d, const char *program, const char *directory) {
  place_imports(d, program, directory, NULL);
}
