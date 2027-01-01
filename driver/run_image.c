#define _GNU_SOURCE
#include "json.h"
#include "parts.h"
#include "providers.h"
#include "windows_program.h"
#include "packages/packages.h"
#include "../../zx/run_config.h"
#include "../../zx/sha256.h"
#include "../../zx/image.h"
#include "../codegen/native/native_emit.h"

#include "../../platform/files.h"
#include "../../platform/image.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include "../../platform/process.h"
#include "../../platform/windows/providers.h"
#define LIBRARY_SUFFIX ".dll"
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/utsname.h>
#include <unistd.h>
#define LIBRARY_SUFFIX ".so"
#endif

/* A built provider. The digest covers everything it is made from. */
typedef struct {
  const char *path;
  const char *digest;
} ProviderLibrary;

void driver_add_provider(HostProviders *providers, HostProvider provider) {
  if (providers->count == providers->capacity) {
    size_t n = providers->capacity ? providers->capacity * 2 : 8;
    HostProvider *items = realloc(providers->items, n * sizeof *items);
    if (!items) {
      zx_error("out of memory");
    }
    providers->items = items;
    providers->capacity = n;
  }
  providers->items[providers->count++] = provider;
}

static void append(ZxRuntime *r, ZxValue array, ZxValue item) {
  zx_set(r, array, zx_number((double)array.heap->length), item);
}

static void key_text(Driver *d, ZxValue key, const char *value) {
  append(d->runtime, key, zx_utf8(d->runtime, value));
}

/* Stream through EOF even if a file grew since directory traversal. Keep
 * scratch space bounded and reuse the same pages throughout the tree. */
enum { KEY_CHUNK = 65536 };

typedef struct {
  char *data;
} KeyBuffer;

static void key_contents(Driver *d, ZxValue key, const char *path, const char *name,
                         KeyBuffer *buffer) {
  char hash[65];
#ifdef _WIN32
  (void)buffer;
  size_t length;
  const char *text = driver_read(d, path, &length);
  zx_sha256_hex(text, length, hash);
#else
  if (!buffer->data) {
    buffer->data = malloc(KEY_CHUNK);
    if (!buffer->data) {
      zx_error("out of memory reading %s", path);
    }
  }
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    zx_error("cannot read %s", path);
  }
  ZxSha256 contents = zx_sha256_begin();
  for (;;) {
    ssize_t n = read(fd, buffer->data, KEY_CHUNK);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0) {
      zx_error("cannot read %s", path);
    }
    if (!n) {
      break;
    }
    zx_sha256_update(&contents, buffer->data, (size_t)n);
  }
  if (close(fd)) {
    zx_error("cannot close %s", path);
  }
  zx_sha256_finish(contents, hash);
#endif
  key_text(d, key, name);
  key_text(d, key, hash);
}

static void key_file(Driver *d, ZxValue key, const char *path, const char *name) {
  KeyBuffer buffer = {0};
  key_contents(d, key, path, name, &buffer);
  free(buffer.data);
}

static int header(const char *name) {
  const char *ext = strrchr(name, '.');
  return ext && (!strcmp(ext, ".h") || !strcmp(ext, ".inc") || !strcmp(ext, ".def"));
}

static void key_tree(Driver *d, ZxValue key, const char *root, const char *prefix,
                     KeyBuffer *buffer) {
  const char *path = *prefix ? driver_path(d, root, prefix) : root;
  char **entries;
  unsigned char *kinds = NULL;
#if defined(_WIN32) || defined(ZX_PORTABLE)
  int count = host_list(path, &entries);
#else
  int count = host_list_kinds(path, &entries, &kinds);
#endif
  if (count < 0) {
    zx_error("cannot read native include directory %s", path);
  }
  for (int i = 0; i < count; i++) {
    const char *name = entries[i];
    int kind = kinds ? kinds[i] : HOST_OTHER;
    if ((kind == HOST_OTHER || kind == HOST_DIRECTORY || header(name)) &&
        name[0] != '.' && strcmp(name, "build") && strcmp(name, "node_modules")) {
      const char *relative = *prefix ? driver_path(d, prefix, name) : name;
      const char *file = driver_path(d, root, relative);
      if (kind == HOST_OTHER) {
        HostFileInfo status;
        if (host_stat(file, 0, &status)) {
          zx_error("cannot examine native include path %s", file);
        }
        kind = status.kind;
      }
      if (kind == HOST_DIRECTORY) {
        key_tree(d, key, root, relative, buffer);
      } else if ((kind == HOST_FILE || kind == HOST_LINK) && header(name)) {
        key_contents(d, key, file, relative, buffer);
      }
    }
    free(entries[i]);
  }
  free(kinds);
  free(entries);
}

static void key_headers(Driver *d, ZxValue key, const char *root) {
  KeyBuffer buffer = {0};
  key_tree(d, key, root, "", &buffer);
  free(buffer.data);
}

/* The project's installed package tree, or NULL when it installs nothing:
   a project whose dependencies are all local links, or that has none, has no
   snapshot. package_check has already refused a lock whose installs are
   missing, so an absent tree means there are no installed headers. */
static const char *installed_packages(Driver *d) {
  if (!d->sdk_lock) {
    return NULL;
  }
  const char *root = package_modules(&d->arena, d->sdk_lock);
  HostFileInfo status;
  if (host_stat(root, 0, &status)) {
    if (errno == ENOENT) {
      return NULL;
    }
    zx_error("cannot examine installed package tree %s: %s", root, strerror(errno));
  }
  if (status.kind != HOST_DIRECTORY) {
    zx_error("installed package tree %s is not a directory", root);
  }
  return root;
}

static char *key_digest(Driver *d, ZxValue key) {
  ZxValue json = compiler_json_write(d->runtime, key, "compiler driver/run_image.c");
  size_t length;
  char *text = zx_to_utf8_bytes(d->runtime, json, &length);
  char digest[65];
  zx_sha256_hex(text, length, digest);
  free(text);
  return source_text(&d->arena, digest, 64);
}

static const char *build_directory(Driver *d) {
  const char *build = driver_environment(d, "BUILD_DIR");
  return build && *build ? build : "build";
}

static const char *provider_compiler(Driver *d) {
#ifdef _WIN32
  return driver_windows_tool(d, "CC", "w64devkit/bin/gcc.exe", "gcc.exe");
#else
  return driver_cc(d);
#endif
}

#if defined(__linux__) && !defined(ZX_PORTABLE) && !defined(__ANDROID__)
/* Identifies the headers below ROOT by what the file system says of them. A write gives
 * a file another change time, which no program can set back. */
static int stamp_headers(Driver *d, ZxSha256 *sum, const char *root, time_t *newest) {
  char **entries;
  unsigned char *kinds = NULL;
  int count = host_list_kinds(root, &entries, &kinds);
  int complete = count >= 0;
  zx_sha256_update(sum, root, strlen(root) + 1);
  for (int i = 0; i < count; i++) {
    const char *name = entries[i];
    int directory = kinds && kinds[i] == HOST_DIRECTORY;
    int file = kinds && kinds[i] == HOST_FILE;
    if (complete && name[0] != '.' && strcmp(name, "build") &&
        strcmp(name, "node_modules") && (directory || !file || header(name))) {
      const char *path = driver_path(d, root, name);
      struct stat info;
      if (stat(path, &info)) {
        complete = 0;
      } else if (S_ISDIR(info.st_mode)) {
        /* key_tree follows no links to directories either. */
        complete =
            (kinds && kinds[i] == HOST_LINK) || stamp_headers(d, sum, path, newest);
      } else if (header(name)) {
        int64_t stamp[] = {(int64_t)info.st_dev,          (int64_t)info.st_ino,
                           (int64_t)info.st_size,         (int64_t)info.st_mtim.tv_sec,
                           (int64_t)info.st_mtim.tv_nsec, (int64_t)info.st_ctim.tv_sec,
                           (int64_t)info.st_ctim.tv_nsec};
        zx_sha256_update(sum, name, strlen(name) + 1);
        zx_sha256_update(sum, stamp, sizeof stamp);
        if (info.st_ctim.tv_sec > *newest) {
          *newest = info.st_ctim.tv_sec;
        }
      }
    }
    free(entries[i]);
  }
  if (count >= 0) {
    free(entries);
    free(kinds);
  }
  return complete;
}

/* The stamp beside which host_abi's answer stays, or 0 when it cannot. A file from
 * the last seconds can change again without another time, so it is read each time. */
static int host_abi_stamp(Driver *d, const char *installed, char digest[65]) {
  static const char version[] = "ziran-host-abi-1";
  struct utsname host;
  struct stat abi;
  time_t newest = 0;
  const char *source = driver_path(d, d->root, "src/zx/provider_abi.c");
  if (uname(&host) || stat(source, &abi)) {
    return 0;
  }
  ZxSha256 sum = zx_sha256_begin();
  const char *compiler = provider_compiler(d);
  int64_t stamp[] = {(int64_t)abi.st_dev,          (int64_t)abi.st_ino,
                     (int64_t)abi.st_size,         (int64_t)abi.st_mtim.tv_sec,
                     (int64_t)abi.st_mtim.tv_nsec, (int64_t)abi.st_ctim.tv_sec,
                     (int64_t)abi.st_ctim.tv_nsec};
  zx_sha256_update(&sum, version, sizeof version);
  zx_sha256_update(&sum, host.machine, strlen(host.machine) + 1);
  zx_sha256_update(&sum, compiler, strlen(compiler) + 1);
  zx_sha256_update(&sum, stamp, sizeof stamp);
  newest = abi.st_ctim.tv_sec;
  if (!stamp_headers(d, &sum, driver_path(d, d->root, "src"), &newest) ||
      !stamp_headers(d, &sum, driver_path(d, d->root, "modules/host"), &newest) ||
      (installed && !stamp_headers(d, &sum, installed, &newest))) {
    return 0;
  }
  zx_sha256_finish(sum, digest);
  return newest + 2 < time(NULL);
}

/* The file with the last answer: the stamp, then the key. Packages of a project make
 * their own. */
static const char *host_abi_file(Driver *d, const char *installed) {
  const char *build = installed && d->project_root
                          ? driver_path(d, d->project_root, "build")
                          : driver_sdk_build(d);
  const char *parts = package_parts(&d->arena, build, driver_parts_target(d));
  return parts ? driver_path(d, parts, "host-abi") : NULL;
}

static int read_host_abi(const char *path, const char *stamp, char known[129]) {
  FILE *file = path ? host_fopen(path, "rb") : NULL;
  size_t length = file ? fread(known, 1, 129, file) : 0;
  if (file) {
    fclose(file);
  }
  return length == 128 && !memcmp(known, stamp, 64);
}

static void write_host_abi(Driver *d, const char *path, const char *stamp,
                           const char *digest) {
  char *folder = source_text(&d->arena, path, strlen(path));
  host_parent(folder);
  /* The next build removes what a killed one leaves under such a name. */
  char *staged = package_path(&d->arena, folder, ".staged-XXXXXX");
  FILE *file = host_temp_file(staged);
  if (file) {
    int failed = fprintf(file, "%s%s", stamp, digest) < 0;
    if (fclose(file) || failed || host_rename(staged, path)) {
      host_unlink(staged);
    }
  }
}
#endif

static char *host_abi(Driver *d, const char *installed) {
#if defined(__linux__) && !defined(ZX_PORTABLE) && !defined(__ANDROID__)
  char stamp[65], known[129];
  const char *file =
      host_abi_stamp(d, installed, stamp) ? host_abi_file(d, installed) : NULL;
  if (read_host_abi(file, stamp, known)) {
    return source_text(&d->arena, known + 64, 64);
  }
#endif
  ZxValue key = zx_array(d->runtime, NULL, 0);
#ifdef _WIN32
  key_text(d, key, "zx-windows-native-1");
#if defined(__aarch64__) || defined(_M_ARM64)
  key_text(d, key, "aarch64");
#elif defined(__x86_64__) || defined(_M_X64)
  key_text(d, key, "x86_64");
#else
#error Unsupported Windows provider architecture
#endif
#else
  struct utsname host;
  if (uname(&host)) {
    zx_error("cannot identify the native host");
  }
  key_text(d, key, "zx-linux-native-3");
  key_file(d, key, driver_path(d, d->root, "src/zx/provider_abi.c"), "provider ABI");
  key_text(d, key, host.machine);
#endif
  /* Keep explicitly selected toolchains separate from the prepared SDK. */
  key_text(d, key, provider_compiler(d));
  key_headers(d, key, driver_path(d, d->root, "src"));
  key_headers(d, key, driver_path(d, d->root, "modules/host"));
  if (installed) {
    /* App providers can include public headers from their exact package graph.
       Include these bytes in the ABI key so header changes rebuild consumers. */
    key_text(d, key, "locked-package-headers-v1");
    key_headers(d, key, installed);
  }
  char *digest = key_digest(d, key);
#if defined(__linux__) && !defined(ZX_PORTABLE) && !defined(__ANDROID__)
  /* Only when no header changed while they were read. */
  char after[65];
  if (file && host_abi_stamp(d, installed, after) && !strcmp(stamp, after)) {
    write_host_abi(d, file, stamp, digest);
  }
#endif
  return digest;
}

static const char *string(Driver *d, ZxValue value) {
  return package_string(d->runtime, &d->arena, value, "host provider");
}

static size_t dependency(Driver *d, const HostProviders *providers, ZxValue name) {
  const char *wanted = string(d, name);
  for (size_t i = 0; i < providers->count; i++) {
    if (providers->items[i].native && !strcmp(providers->items[i].name, wanted)) {
      return i;
    }
  }
  zx_error("missing native dependency %s", wanted);
}

static void write_bytes(const char *path, const void *bytes, size_t length) {
  FILE *file = host_fopen(path, "wb");
  if (!file || (length && fwrite(bytes, 1, length, file) != length) || fclose(file)) {
    zx_error("cannot write %s", path);
  }
}

static void include_dependencies(Driver *compile, Driver *d,
                                 const HostProviders *providers, size_t index,
                                 unsigned char *included) {
  ZxValue names = providers->items[index].dependencies;
  for (size_t i = 0; names.type == ZX_ARRAY && i < names.heap->length; i++) {
    size_t dep = dependency(d, providers, names.heap->items[i]);
    if (included[dep]) {
      continue;
    }
    included[dep] = 1;
    driver_argument(compile, "-iquote");
    driver_argument(compile, providers->items[dep].directory);
    include_dependencies(compile, d, providers, dep, included);
  }
}

static char *package_flags(Driver *d, ZxValue names, int libraries) {
  if (!names.heap->length) {
    return NULL;
  }
  Driver pkg = {.runtime = d->runtime, .root = d->root};
#ifdef _WIN32
  const char *resolver = driver_environment(d, "ZIRAN_WINDOWS_PKG_CONFIG");
  driver_argument(&pkg, resolver && *resolver ? resolver : "pkg-config.exe");
  driver_argument(&pkg, "--static");
#else
  driver_argument(&pkg, "pkg-config");
#endif
  driver_argument(&pkg, "--cflags");
  if (libraries) {
    driver_argument(&pkg, "--libs");
  }
  for (size_t i = 0; i < names.heap->length; i++) {
    driver_argument(&pkg, string(d, names.heap->items[i]));
  }
  const char *output = driver_capture(&pkg);
  char *flags = source_text(&d->arena, output, strlen(output));
  source_free(&pkg.arena);
  free(pkg.args);
  return flags;
}

#ifndef _WIN32
static ZxValue arguments(Driver *command) {
  ZxValue args = zx_array(command->runtime, NULL, 0);
  for (size_t i = 0; i < command->count; i++) {
    key_text(command, args, command->args[i]);
  }
  free(command->args);
  return args;
}

#endif

/* The SDK packs the provider key, little-endian length and native bytes for each
   library. Check the whole archive once, and only for a library that must be built. */
typedef struct {
  const char *data;
  size_t length;
  int checked;
} NativePack;

static void open_pack(Driver *d, NativePack *pack, const char *name) {
  pack->checked = 1;
  const char *file = driver_path(d, driver_sdk_build(d), name);
  if (driver_environment(d, "ZIRAN_PREPARE_NATIVE") || !package_exists(file)) {
    return;
  }
  static const char magic[] = "ZIRAN-NATIVE-1\n";
  size_t length;
  const char *data = driver_read(d, file, &length);
  if (length <= sizeof magic - 1 + 64 || memcmp(data, magic, sizeof magic - 1)) {
    zx_error("invalid native SDK archive %s", file);
  }
  pack->data = data + sizeof magic - 1;
  pack->length = length - (sizeof magic - 1) - 64;
  char hash[65];
  zx_sha256_hex(pack->data, pack->length, hash);
  if (memcmp(hash, pack->data + pack->length, 64)) {
    zx_error("native SDK checksum mismatch: %s", file);
  }
}

static void install_provider(Driver *d, const char *path, const char *data,
                             size_t length, const char *digest) {
  char *folder = source_text(&d->arena, path, strlen(path));
  host_parent(folder);
  const char *note = driver_part_note(d, path);
  HostLock *lock = driver_parts_lock(folder);
  if (!driver_part_current(d, path, note, digest)) {
    size_t size = strlen(path) + sizeof ".XXXXXX";
    char *temporary = source_alloc(&d->arena, size);
    snprintf(temporary, size, "%s.XXXXXX", path);
    FILE *output = host_temp_file(temporary);
    if (!output) {
      zx_error("cannot stage native library %s", path);
    }
    int failed = fwrite(data, 1, length, output) != length;
    if (fclose(output) || failed) {
      host_unlink(temporary);
      zx_error("cannot install native library %s", path);
    }
    driver_part_replace(d, temporary, path, note, digest);
  }
  host_unlock(lock);
}

static int restore_provider(Driver *d, NativePack *pack, const char *name,
                            const char *digest, const char *path) {
  if (!pack->checked) {
    open_pack(d, pack, name);
  }
  const char *entry = pack->data;
  for (size_t left = pack->length; left;) {
    if (left < 68) {
      zx_error("truncated native SDK entry");
    }
    const unsigned char *p = (const unsigned char *)entry + 64;
    size_t size = p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
    if (!size || size > left - 68) {
      zx_error("invalid native SDK entry size");
    }
    if (!memcmp(entry, digest, 64)) {
      install_provider(d, path, entry + 68, size, digest);
      return 1;
    }
    entry += 68 + size;
    left -= 68 + size;
  }
  return 0;
}

#ifdef _WIN32
static int builtin_provider(Driver *d, const HostProvider *provider) {
  if (!provider->native) {
    return 0;
  }
  for (size_t i = 0; i < WINDOWS_BUILTIN_COUNT; i++) {
    if (!strcmp(provider->entry, windows_builtins[i].entry)) {
      const char *sdk = driver_path(d, d->root, windows_builtins[i].directory);
      return host_same_file(sdk, provider->directory) == 1;
    }
  }
  return 0;
}

/* Libraries that a program still used when a build replaced them. */
static void remove_old_libraries(Driver *d, const char *folder) {
  char **names;
  int count = host_list(folder, &names);
  for (int i = 0; i < count; i++) {
    if (strstr(names[i], LIBRARY_SUFFIX ".old-")) {
      host_unlink(driver_path(d, folder, names[i]));
    }
    free(names[i]);
  }
  if (count >= 0) {
    free(names);
  }
}

/* MinGW links the runner's exported runtime through its import library.
 * Stage with the final basename so dependent DLLs import that exact name. */
static void build_dll(Driver *d, const char *path, const char *digest, Driver *compile,
                      Driver *sources, Driver *link) {
  char *folder = source_text(&d->arena, path, strlen(path));
  host_parent(folder);
  const char *note = driver_part_note(d, path);
  HostLock *lock = driver_parts_lock(folder);
  if (driver_part_current(d, path, note, digest)) {
    host_unlock(lock);
    return;
  }
  remove_old_libraries(d, folder);
  driver_argument(link, driver_path(d, driver_sdk_build(d), "libziran-run.a"));
  driver_argument(link, "-lbcrypt");
  ZxValue libraries = d->windows_libraries;
  for (size_t i = 0; libraries.type == ZX_ARRAY && i < libraries.heap->length; i++) {
    const char *name = string(d, libraries.heap->items[i]);
    size_t size = strlen(name) + sizeof "-l";
    char *flag = source_alloc(&d->arena, size);
    snprintf(flag, size, "-l%s", name);
    driver_argument(link, flag);
  }
  for (size_t i = 0; i < sources->count; i++) {
    driver_argument(compile, sources->args[i]);
  }
  for (size_t i = 0; i < link->count; i++) {
    driver_argument(compile, link->args[i]);
  }
  /* The name must be the final one, so stage in a folder on the same disk. */
  const char *scratch = driver_path(d, folder, ".staged");
  const char *output = driver_path(d, scratch, strrchr(path, '/') + 1);
  driver_directory(output);
  driver_argument(compile, "-o");
  driver_argument(compile, output);
  ZiranProcess process = {.argv = (const char *const *)compile->args};
  ZiranProcessResult result;
  int failed = ziran_process_run(&process, &result);
  int error = errno;
  if (!failed && !result.status) {
    driver_part_replace(d, output, path, note, digest);
  }
  driver_remove_build(scratch);
  host_unlock(lock);
  if (failed) {
    zx_error("cannot start %s: %s", compile->args[0], strerror(error));
  }
  if (result.status) {
    zx_error("Windows provider build exited with status %d", result.status);
  }
}
#endif

/* The path from folder FROM to folder TO. */
static const char *relative_path(Driver *d, const char *from, const char *to) {
  size_t shared = 0, i = 0;
  while (from[i] && from[i] == to[i]) {
    i++;
    if ((!from[i] || from[i] == '/') && (!to[i] || to[i] == '/')) {
      shared = i;
    }
  }
  size_t ups = 0;
  for (const char *p = from + shared; *p; p++) {
    ups += *p == '/';
  }
  const char *rest = to + shared + (to[shared] == '/');
  char *path = source_alloc(&d->arena, ups * 3 + strlen(rest) + 1), *out = path;
  for (; ups; ups--) {
    memcpy(out, "../", 3);
    out += 3;
  }
  strcpy(out, rest);
  return path;
}

/* Where the system finds the libraries that this provider needs: in its own folder when
 * packaged, in the folders of their modules otherwise. */
static const char *library_folders(Driver *d, const HostProviders *providers,
                                   const ProviderLibrary *libraries, size_t index,
                                   const char *folder) {
  const char *flag = "-Wl,-rpath,$ORIGIN";
  ZxValue names = providers->items[index].dependencies;
  for (size_t i = 0; names.type == ZX_ARRAY && i < names.heap->length; i++) {
    const char *path = libraries[dependency(d, providers, names.heap->items[i])].path;
    if (!path) {
      continue;
    }
    char *other = source_text(&d->arena, path, strlen(path));
    host_parent(other);
    if (strcmp(other, folder)) {
      const char *way = relative_path(d, folder, other);
      size_t size = strlen(flag) + strlen(way) + sizeof ":$ORIGIN/";
      char *longer = source_alloc(&d->arena, size);
      snprintf(longer, size, "%s:$ORIGIN/%s", flag, way);
      if (!strstr(flag, longer + strlen(flag))) {
        flag = longer;
      }
    }
  }
  return flag;
}

/* Only libraries that must be built enter the plan. Compile independent C files
   together and link libraries in the dependency order established by the driver. */
static void plan_library(Driver *d, const HostProviders *providers,
                         const ProviderLibrary *libraries, size_t index,
                         ProviderLibrary library, const char *folders,
                         const char *installed, char *flags_from_packages,
                         ZxValue plan) {
  const HostProvider *provider = &providers->items[index];
  Driver compile = {.runtime = d->runtime, .root = d->root, .windows = d->windows};
  driver_argument(&compile, provider_compiler(d));
  const char *flags[] = {"-std=gnu11",
                         "-O2",
                         "-Wall",
                         "-Wextra",
                         "-DZIRAN_NATIVE",
#ifdef _WIN32
                         "-DWIN32_LEAN_AND_MEAN",
#else
                         "-fPIC",
#endif
                         "-I"};
  for (size_t i = 0; i < sizeof flags / sizeof *flags; i++) {
    driver_argument(&compile, flags[i]);
  }
  driver_argument(&compile, driver_path(d, d->root, "src"));
  driver_argument(&compile, "-I");
  driver_argument(&compile, driver_path(d, d->root, "modules/host"));
#ifdef _WIN32
  driver_windows_headers(&compile);
#endif
  if (installed) {
    driver_argument(&compile, "-I");
    driver_argument(&compile, installed);
  }
  driver_argument(&compile, "-iquote");
  driver_argument(&compile, provider->directory);
  ZxValue dependencies = provider->dependencies;
  if (dependencies.type == ZX_ARRAY && dependencies.heap->length) {
    unsigned char *included = calloc(providers->count, 1);
    if (!included) {
      zx_error("out of memory");
    }
    include_dependencies(&compile, d, providers, index, included);
    free(included);
  }
  Driver sources = {.runtime = d->runtime, .root = d->root};
  Driver link = {.runtime = d->runtime, .root = d->root, .windows = d->windows};
  driver_argument(&link, "-shared");
#ifdef __linux__
  driver_argument(&sources, driver_path(d, d->root, "src/zx/provider_abi.c"));
#endif
  for (size_t i = 0; i < provider->sources.heap->length; i++) {
    driver_argument(&sources, string(d, provider->sources.heap->items[i]));
  }
#ifdef _WIN32
  /* The runner exports the Windows host API through libziran-run.a,
   * including clipboard operations shared by providers and the window. */
  driver_argument(&link, "-Wl,--export-all-symbols");
  driver_argument(&link, "-static");
#else
  if (provider->ui) {
    driver_ui_sources(&sources, 1);
    driver_ui_libraries(&compile, &link);
  }
#endif
  for (size_t j = 0; dependencies.type == ZX_ARRAY && j < dependencies.heap->length;
       j++) {
    size_t dep = dependency(d, providers, dependencies.heap->items[j]);
    if (libraries[dep].path) {
      driver_argument(&link, libraries[dep].path);
    }
  }
  if (flags_from_packages) {
    driver_package_flags(&compile, package_flags(d, provider->packages, 0));
    driver_package_flags(&link, flags_from_packages);
  }
  driver_search_paths(d, &compile, &link);
#ifdef _WIN32
  (void)plan;
  (void)folders;
  build_dll(d, library.path, library.digest, &compile, &sources, &link);
  free(compile.args);
  free(sources.args);
  free(link.args);
#else
  const char *name = strrchr(library.path, '/') + 1;
  size_t size = strlen(name) + sizeof "-Wl,-soname,";
  char *soname = source_alloc(&d->arena, size);
  snprintf(soname, size, "-Wl,-soname,%s", name);
  driver_argument(&link, soname);
  driver_argument(&link, folders);
  driver_argument(&link, "-lm");
  ZxValue job[] = {zx_utf8(d->runtime, library.path), arguments(&compile),
                   arguments(&sources), arguments(&link),
                   zx_utf8(d->runtime, library.digest)};
  append(d->runtime, plan, zx_array(d->runtime, job, 5));
#endif
  source_free(&compile.arena);
  source_free(&sources.arena);
  source_free(&link.arena);
}

#ifndef _WIN32
static void build_libraries(Driver *d, ZxValue plan) {
  if (!plan.heap->length) {
    return;
  }
  const char *scratch = driver_build_scratch(d);
  const char *file = driver_path(d, scratch, "providers.json");
  size_t length;
  char *bytes = zx_to_utf8_bytes(
      d->runtime, compiler_json_write(d->runtime, plan, "compiler driver/run_image.c"),
      &length);
  write_bytes(file, bytes, length);
  free(bytes);
  driver_argument(d, "python3");
  driver_argument(d, driver_path(d, d->root, "tools/compiler-cache.py"));
  driver_argument(d, "--providers");
  driver_argument(d, file);
  int status = driver_run_status(d);
  driver_remove_build(scratch);
  if (status) {
    zx_error("native provider build exited with status %d", status);
  }
}

#endif

/* One fixed file name for each provider. A service can have the name of a module. */
static const char *library_path(Driver *d, const HostProvider *provider) {
  const char *descriptor = driver_path(
      d, provider->directory, provider->native ? "native.json" : "service.json");
  const char *folder = driver_parts(d, descriptor, driver_parts_target(d));
  if (!folder) {
    zx_error("native provider %s belongs to no project: %s", provider->name,
             provider->directory);
  }
  size_t size = strlen(provider->name) + sizeof "-service" LIBRARY_SUFFIX;
  char *name = source_alloc(&d->arena, size);
  snprintf(name, size, "%s%s" LIBRARY_SUFFIX, provider->name,
           provider->native ? "" : "-service");
  for (char *p = name; *p; p++) {
    if (strchr("/\\:*?\"<>|$", *p)) {
      *p = '-';
    }
  }
  return driver_path(d, folder, name);
}

/* What every provider depends on: those of the SDK, and those of an app, which can also
 * include the headers of its installed packages. */
typedef struct {
  const char *installed;
  char *sdk, *app;
} HostAbi;

static ProviderLibrary build_provider(Driver *d, const HostProviders *providers,
                                      const ProviderLibrary *libraries, size_t index,
                                      HostAbi *abi, NativePack *pack, ZxValue plan) {
  const HostProvider *provider = &providers->items[index];
#ifdef _WIN32
  if (builtin_provider(d, provider)) {
    return (ProviderLibrary){NULL, provider->entry};
  }
#endif
  ZxValue key = zx_array(d->runtime, NULL, 0);
  const char *installed = driver_in_sdk(d, provider->directory) ? NULL : abi->installed;
  char **base = installed ? &abi->app : &abi->sdk;
  if (!*base) {
    *base = host_abi(d, installed);
  }
  key_text(d, key, *base);
  key_text(d, key, provider->name);
  key_text(d, key, provider->entry);
  append(d->runtime, key, provider->packages);
  char *flags_from_packages = package_flags(d, provider->packages, 1);
  if (flags_from_packages) {
    key_text(d, key, "pkg-config-runtime-paths");
    key_text(d, key, flags_from_packages);
  }
  ZxValue searched[] = {d->include_paths, d->library_paths};
  for (size_t i = 0; i < 2; i++) {
    if (searched[i].type == ZX_ARRAY) {
      key_text(d, key, i ? "library-paths" : "include-paths");
      append(d->runtime, key, searched[i]);
    }
  }
  if (provider->identity) {
    key_text(d, key, provider->identity);
  } else {
    key_text(d, key, provider->directory);
    key_file(d, key,
             driver_path(d, provider->directory,
                         provider->native ? "native.json" : "service.json"),
             "descriptor");
    key_headers(d, key, provider->directory);
  }
  for (size_t i = 0; i < provider->sources.heap->length; i++) {
    const char *file = string(d, provider->sources.heap->items[i]);
    const char *leaf = strrchr(file, '/');
    if (provider->identity) {
      size_t base = strlen(provider->directory);
      key_text(d, key,
               !strncmp(file, provider->directory, base) && file[base] == '/'
                   ? file + base + 1
               : leaf ? leaf + 1
                      : file);
    } else {
      key_file(d, key, file, leaf ? leaf + 1 : file);
    }
  }
#ifndef _WIN32
  if (provider->ui) {
    key_text(d, key, "custom-ui");
    Driver ui = {.runtime = d->runtime, .root = d->root};
    driver_ui_sources(&ui, 1);
    for (size_t i = 0; i < ui.count; i++) {
      key_file(d, key, ui.args[i], ui.args[i] + strlen(d->root));
    }
    source_free(&ui.arena);
    free(ui.args);
  }
#endif
  ZxValue dependencies = provider->dependencies;
  for (size_t i = 0; dependencies.type == ZX_ARRAY && i < dependencies.heap->length;
       i++) {
    size_t dep = dependency(d, providers, dependencies.heap->items[i]);
    key_text(d, key, libraries[dep].digest);
  }
  const char *path = library_path(d, provider);
  char *folder = source_text(&d->arena, path, strlen(path));
  host_parent(folder);
  const char *folders = library_folders(d, providers, libraries, index, folder);
  key_text(d, key, folders);
  ProviderLibrary library = {path, key_digest(d, key)};
  if (!driver_part_current(d, path, driver_part_note(d, path), library.digest) &&
      !restore_provider(d, pack, "ziran-compiler.pack", library.digest, path) &&
      !restore_provider(d, pack + 1, "ziran-native.pack", library.digest, path)) {
    plan_library(d, providers, libraries, index, library, folders, installed,
                 flags_from_packages, plan);
  }
  return library;
}

/* Native modules are collected in dependency order. Build them before services
   that link against them, while preserving the runner's registration order. */
static ProviderLibrary *build_providers(Driver *d, const HostProviders *providers) {
  ProviderLibrary *libraries = calloc(providers->count, sizeof *libraries);
  if (!libraries) {
    zx_error("out of memory");
  }
  NativePack packs[2] = {0};
  HostAbi abi = {.installed = installed_packages(d)};
  ZxValue plan = zx_array(d->runtime, NULL, 0);
  for (size_t i = 0; i < providers->count; i++) {
    if (providers->items[i].native) {
      libraries[i] = build_provider(d, providers, libraries, i, &abi, packs, plan);
    }
  }
  for (size_t i = 0; i < providers->count; i++) {
    if (!providers->items[i].native) {
      libraries[i] = build_provider(d, providers, libraries, i, &abi, packs, plan);
    }
  }
#ifndef _WIN32
  build_libraries(d, plan);
#endif
  return libraries;
}

#ifndef _WIN32
static int memory_file(const char *name, const void *data, size_t length) {
  unsigned flags = 0;
#ifdef __linux__
  if (!strcmp(name, "ziran-image")) {
    flags = MFD_ALLOW_SEALING;
  }
#endif
  int fd = memfd_create(name, flags);
  if (fd < 0) {
    zx_error("cannot allocate %s", name);
  }
  if (fd <= STDERR_FILENO) {
    int moved = fcntl(fd, F_DUPFD, STDERR_FILENO + 1);
    if (moved < 0) {
      zx_error("cannot retain %s descriptor", name);
    }
    close(fd);
    fd = moved;
  }
  const unsigned char *bytes = data;
  while (length) {
    ssize_t n = write(fd, bytes, length);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      zx_error("cannot write %s", name);
    }
    bytes += n;
    length -= (size_t)n;
  }
  if (lseek(fd, 0, SEEK_SET) < 0) {
    zx_error("cannot rewind %s", name);
  }
  return fd;
}

#ifdef __linux__
#ifndef __ANDROID__

/* Large regular files can go straight into the runner's immutable memory
 * file. Map those same bytes for validation and provider discovery. Keep the
 * descriptor private while Make and native provider tools are running. */
int driver_snapshot(const char *path, CompilerImage *image, char digest[65]) {
  int input = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  if (input < 0) {
    return -1;
  }
  struct stat info;
  if (fstat(input, &info) || !S_ISREG(info.st_mode) || info.st_size < 256 * 1024 ||
      (uintmax_t)info.st_size > SIZE_MAX) {
    close(input);
    return -1;
  }
  int fd = memory_file("ziran-image", NULL, 0);
  size_t length = (size_t)info.st_size, left = length;
  /* Hash each part while the processor still has it in its cache. Writing whole pages
     spares the kernel from clearing them and from a page fault for each. */
  size_t most = 256 * 1024;
  unsigned char *part = fcntl(fd, F_SETFD, FD_CLOEXEC) ? NULL : malloc(most);
  ZxSha256 sum = zx_sha256_begin();
  while (part && left) {
    ssize_t n = read(input, part, left < most ? left : most);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      break;
    }
    zx_sha256_update(&sum, part, (size_t)n);
    ssize_t done = 0;
    while (done < n) {
      ssize_t wrote = write(fd, part + done, (size_t)(n - done));
      if (wrote < 0 && errno == EINTR) {
        continue;
      }
      if (wrote <= 0) {
        break;
      }
      done += wrote;
    }
    if (done < n) {
      break;
    }
    left -= (size_t)n;
  }
  free(part);
  close(input);
  if (!left && !fcntl(fd, F_ADD_SEALS,
                      F_SEAL_WRITE | F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL)) {
    void *data = mmap(NULL, length, PROT_READ, MAP_PRIVATE, fd, 0);
    if (data != MAP_FAILED) {
      image->data = data;
      image->length = length;
      zx_sha256_finish(sum, digest);
      return fd;
    }
  }
  close(fd);
  return -1;
}
#endif

/* A parallel build can replace the driver after exec. Linux then reports
 * a deleted pathname, or the path can already refer to a different inode.
 * Only advertise a compiler that still names this process's executable. */
static int current_compiler(const char *path) {
  return path && host_same_file("/proc/self/exe", path) == 1;
}

static void hot_code_file(Driver *d, ZxValue key, const char *path) {
  HostFileInfo st;
  if (host_stat(path, 1, &st)) {
    zx_error("cannot read %s: %s", path, strerror(errno));
  }
  char stamp[96];
  snprintf(stamp, sizeof stamp, "%llu %lld %llu", (unsigned long long)st.size,
           (long long)st.changed_ns, (unsigned long long)st.inode);
  key_text(d, key, path);
  key_text(d, key, stamp);
}

/* Lets the runner compile the busiest functions of a program that keeps computing,
 * and start with them the next time. */
static ZxValue hot_code(Driver *d, const char *runner, CompilerImage image,
                        char digest[65]) {
  static const char *const measured[] = {
      "ZIRAN_ZX01_JIT",       "ZIRAN_EXECUTION_PROFILE", "ZIRAN_ZX01_TRAIN",
      "ZIRAN_MODULE_PROFILE", "ZIRAN_NATIVE_PROFILE",    "ZIRAN_CPU_PROFILE",
      "ZIRAN_HEAP_PROFILE"};
  ZxRuntime *r = d->runtime;
  const char *setting = driver_environment(d, "ZIRAN_HOT_CODE");
  if (setting && !strcmp(setting, "0")) {
    return zx_void();
  }
  for (size_t i = 0; i < sizeof measured / sizeof *measured; i++) {
    if (getenv(measured[i])) {
      return zx_void();
    }
  }
  const char *configured = driver_environment(d, "ZIRAN_CLANG");
  char *clang = host_find_program(configured && *configured ? configured : "clang");
  char *compiler = host_realpath("/proc/self/exe");
  if (!clang || !current_compiler(compiler)) {
    free(clang);
    free(compiler);
    return zx_void();
  }
  /* Saved images may already have been hashed for provider discovery. */
  if (!digest[0]) {
    zx_sha256_hex((const char *)image.data, image.length, digest);
  }
  ZxValue key = zx_array(r, NULL, 0);
  key_text(d, key, "zx-hot-code-1");
  key_text(d, key, digest);
  hot_code_file(d, key, runner);
  hot_code_file(d, key, compiler);
  hot_code_file(d, key, clang);
  ZxValue keys[] = {zx_utf8(r, "digest"), zx_utf8(r, "key"), zx_utf8(r, "compiler")};
  ZxValue values[] = {zx_utf8(r, digest), zx_utf8(r, key_digest(d, key)),
                      zx_utf8(r, compiler)};
  free(clang);
  free(compiler);
  return zx_object(r, keys, values, 3);
}
#endif

static void pass_descriptors(Driver *d, int image_fd, const char *digest,
                             const char *place, ZxValue modules, ZxValue hot) {
  ZxRuntime *r = d->runtime;
  ZxValue keys[] = {zx_utf8(r, "root"),    zx_utf8(r, "libraries"),
                    zx_utf8(r, "imageFd"), zx_utf8(r, "imageDigest"),
                    zx_utf8(r, "kept"),    zx_utf8(r, "hotCode")};
  ZxValue values[] = {zx_utf8(r, d->app_root ? d->app_root : "."),
                      modules,
                      zx_number(image_fd),
                      zx_utf8(r, digest),
                      place ? zx_utf8(r, place) : zx_null(),
                      hot};
  ZxValue config =
      compiler_json_write(r, zx_object(r, keys, values, hot.type == ZX_VOID ? 5 : 6),
                          "compiler driver/run_image.c");
  size_t length;
  char *bytes = zx_to_utf8_bytes(r, config, &length);
  int fd = memory_file("ziran-launch", bytes, length);
  free(bytes);
  char number[32];
  snprintf(number, sizeof number, "%d", fd);
  if (unsetenv(ZIRAN_RUN_CONFIG) || setenv(ZIRAN_RUN_CONFIG_FD, number, 1)) {
    zx_error("cannot pass ZX launch configuration");
  }
}

#endif

#ifndef _WIN32
/* The source launcher defers host library discovery until a runner needs
 * rebuilding or a provider actually queries pkg-config. */
static void native_environment(Driver *d) {
  driver_argument(d, "sh");
  driver_argument(d, driver_path(d, d->root, "tools/native-env"));
  driver_argument(d, "--print-pkg-config-path");
  const char *path = driver_capture(d);
  if (setenv("PKG_CONFIG_PATH", path, 1)) {
    zx_error("cannot set the host package search path");
  }
}

static int make_runner(Driver *d, const char *name, const char *flags) {
  driver_argument(d, "make");
  driver_argument(d, flags);
  driver_argument(d, "-C");
  driver_argument(d, d->root);
  /* A standalone make of either runner also prepares its optional HTML host.
   * The driver checks that host separately when the image or a provider uses
   * it. Keep the runner query, build and final package check on the same graph. */
  if (!strcmp(name, "ziran-run") || !strcmp(name, "ziran-ui")) {
    driver_argument(d, "-o");
    driver_argument(d, driver_path(d, build_directory(d), "zx-html.so"));
  }
  driver_argument(d, driver_path(d, build_directory(d), name));
  return driver_run_status(d);
}

static void prepare_host_file(Driver *d, const char *name, int current, int *discover) {
  int status = current ? 0 : *discover ? make_runner(d, name, "-srq") : 1;
  if (status == 1) {
    if (*discover) {
      native_environment(d);
      *discover = 0;
    }
    status = make_runner(d, name, "-sr");
  }
  if (status) {
    zx_error("make exited with status %d", status);
  }
}

/* A windowless program loads its data store from beside the runner. */
static const char *prepare_data(Driver *d, int *discover) {
  const ZxProgram *program = &d->runtime->program;
  if (program->view >= 0 || !driver_scalar_data(program)) {
    return NULL;
  }
  const char *name = "zx-data.so";
  prepare_host_file(d, name, 0, discover);
  return driver_path(d, driver_path(d, d->root, build_directory(d)), name);
}

/* A program or provider that uses the HTML document loads it from beside the
 * runner. */
static const char *prepare_html(Driver *d, int *discover, int provider) {
  if (!provider && !driver_uses_html(&d->runtime->program)) {
    return NULL;
  }
  const char *name = "zx-html.so";
  prepare_host_file(d, name, 0, discover);
  return driver_path(d, driver_path(d, d->root, build_directory(d)), name);
}
#endif

static const char *prepare_runner(Driver *d, int *discover, HostProviders *providers) {
  (void)discover;
#ifdef _WIN32
  d->windows = 1;
  driver_host_providers(d, providers);
  const char *name = "ziran-run.exe";
#else
  int needs_view = driver_host_providers(d, providers);
  const char *name =
      d->runtime->program.view >= 0 || needs_view ? "ziran-ui" : "ziran-run";
  /* The checkout launcher execs us after checking both binaries.
     A subprocess, an independent compiler invocation or a graphical runner
     still needs its own dependency check. */
  const char *checked = getenv("ZIRAN_RUNNER_CHECKED");
  char pid[32];
  snprintf(pid, sizeof pid, "%ld", (long)getpid());
  int current = checked && !strcmp(checked, pid) && !strcmp(name, "ziran-run");
  if (checked && unsetenv("ZIRAN_RUNNER_CHECKED")) {
    zx_error("cannot clear runner build status");
  }
  if (!current && *discover && !strcmp(name, "ziran-run")) {
    current =
        driver_runner_current(d->root, driver_path(d, d->root, build_directory(d)));
  }
  prepare_host_file(d, name, current, discover);
#endif
  const char *directory = driver_path(d, d->root, build_directory(d));
  const char *runner = driver_path(d, directory, name);
  if (!host_readable(runner)) {
    zx_error("cannot read ZX runner %s", runner);
  }
  return runner;
}

/* A package receives its own copies of the exact same providers used by run.
 * Only package paths are relative to the launch configuration. */
/* An installed app may still have this inode mapped. Truncating it, even
 * to replace a library with identical bytes, can crash the running process. */
static int package_copy(Driver *d, const char *from, const char *to, int executable) {
  size_t size = strlen(to) + sizeof ".XXXXXX";
  char *stage = source_alloc(&d->arena, size);
  snprintf(stage, size, "%s.XXXXXX", to);
  FILE *file = host_temp_file(stage);
  if (!file) {
    return -1;
  }
  if (fclose(file) || host_copy(from, stage, 0) ||
      (executable && host_executable(stage)) || host_rename(stage, to)) {
    int saved = errno;
    host_unlink(stage);
    errno = saved;
    return -1;
  }
  return 0;
}

static ZxValue prepare_providers(Driver *d, const char *output, int discover,
                                 HostProviders providers) {
  ZxRuntime *r = d->runtime;
  ZxValue modules = providers.external_services.type == ZX_ARRAY
                        ? providers.external_services
                        : zx_array(r, NULL, 0);
  if (!providers.count) {
    free(providers.items);
    return modules;
  }
#ifndef _WIN32
  for (size_t i = 0; discover && i < providers.count; i++) {
    if (providers.items[i].packages.heap->length) {
      native_environment(d);
      break;
    }
  }
#else
  (void)discover;
  int dynamic = 0;
  for (size_t i = 0; i < providers.count; i++) {
    if (providers.items[i].ui) {
      zx_error("the Windows runner has no graphical host for %s",
               providers.items[i].name);
    }
    dynamic |= !builtin_provider(d, &providers.items[i]);
  }
  if (!dynamic) {
    free(providers.items);
    return modules;
  }
#endif
  ProviderLibrary *libraries = build_providers(d, &providers);
  int preparing = output && driver_environment(d, "ZIRAN_PREPARE_NATIVE");
  ZxValue keys[] = {zx_utf8(r, "path"),  zx_utf8(r, "name"),
                    zx_utf8(r, "entry"), zx_utf8(r, "stringService"),
                    zx_utf8(r, "ui"),    zx_utf8(r, "html")};
  for (size_t i = 0; i < providers.count; i++) {
    HostProvider *provider = &providers.items[i];
    const char *path = libraries[i].path;
    if (!path) {
      continue;
    }
    if (output) {
      /* The archives of the SDK name a library by its digest. */
      const char *name = strrchr(path, '/') + 1;
      if (preparing) {
        size_t size = strlen(libraries[i].digest) + sizeof LIBRARY_SUFFIX;
        char *digest = source_alloc(&d->arena, size);
        snprintf(digest, size, "%s" LIBRARY_SUFFIX, libraries[i].digest);
        name = digest;
      }
      const char *relative = driver_path(d, "providers", name);
      if (package_copy(d, path, driver_path(d, output, relative), 0)) {
        zx_error("cannot package native provider %s: %s", path, strerror(errno));
      }
      path = relative;
    }
    ZxValue values[] = {zx_utf8(r, path),
                        zx_utf8(r, provider->name),
                        zx_utf8(r, provider->entry),
                        zx_boolean(provider->string_service),
                        zx_boolean(provider->ui),
                        zx_boolean(provider->html)};
    append(r, modules, zx_object(r, keys, values, 6));
  }
  free(libraries);
  free(providers.items);
  return modules;
}

#ifdef _WIN32
/* Windows finds the libraries that another one needs through PATH. */
static const char *library_search(Driver *d, ZxValue modules) {
  const char *search = driver_environment(d, "PATH");
  char *setting = source_text(&d->arena, "PATH=", 5);
  for (size_t i = 0; i <= modules.heap->length; i++) {
    const char *folder = search ? search : "";
    if (i < modules.heap->length) {
      ZxValue path =
          zx_get(d->runtime, modules.heap->items[i], zx_utf8(d->runtime, "path"));
      if (path.type != ZX_STRING) {
        continue;
      }
      char *parent = zx_to_utf8(d->runtime, path);
      folder =
          host_parent(parent) ? source_text(&d->arena, parent, strlen(parent)) : "";
      free(parent);
      if (strstr(setting, folder)) {
        continue;
      }
    }
    size_t size = strlen(setting) + strlen(folder) + 2;
    char *longer = source_alloc(&d->arena, size);
    snprintf(longer, size, "%s%s%s", setting, folder,
             i < modules.heap->length ? ";" : "");
    setting = longer;
  }
  return setting;
}
#endif

static const char *image_filename(Driver *d, const char *input) {
  char *path = source_text(&d->arena, input, strlen(input));
  host_normalize(path);
  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  const char *dot = strrchr(base, '.');
  size_t length = dot ? (size_t)(dot - base) : strlen(base);
  char *name = source_alloc(&d->arena, length + sizeof ".zx");
  memcpy(name, base, length);
  strcpy(name + length, ".zx");
  return name;
}

static const char *write_launch(Driver *d, const char *directory, const char *root,
                                const char *image, ZxValue libraries, int aot) {
  ZxRuntime *r = d->runtime;
  ZxValue keys[] = {zx_utf8(r, "root"), zx_utf8(r, "image"), zx_utf8(r, "libraries"),
                    zx_utf8(r, "aot")};
  ZxValue values[] = {zx_utf8(r, root), zx_utf8(r, image), libraries,
                      zx_utf8(r, "program.so")};
  ZxValue json = compiler_json_write(r, zx_object(r, keys, values, aot ? 4 : 3),
                                     "compiler driver/run_image.c");
  size_t length;
  char *bytes = zx_to_utf8_bytes(r, json, &length);
  const char *file = driver_path(d, directory, "launch.json");
  write_bytes(file, bytes, length);
  free(bytes);
  return file;
}

#ifndef _WIN32
/* The window of `ziran run` shows the name and the icon of the app. The runner keeps
 * this PID, and a program that the app starts has another one. */
static void name_app(Driver *d) {
  const char *root = d->project_root ? d->project_root : d->app_root;
  const char *id = root ? package_app_id(d->runtime, &d->arena, root) : NULL;
  if (!id || !*id) {
    unsetenv("ZIRAN_RUN_APP");
    return;
  }
  int line;
  const char *icon = package_detail(d->runtime, &d->arena, root, "icon", &line);
  const char *source = icon && !package_subpath(icon)
                           ? NULL
                           : driver_path(d, root, icon ? icon : "assets/icon.png");
  if (!source || !host_readable(source)) {
    source = "";
  }
  size_t size = strlen(id) + strlen(source) + 32;
  char *text = source_alloc(&d->arena, size);
  snprintf(text, size, "%ld\n%s\n%s", (long)getpid(), id, source);
  if (setenv("ZIRAN_RUN_APP", text, 1)) {
    zx_error("cannot name the app");
  }
}
#endif

_Noreturn void driver_run_image(Driver *d, const char *input, const char *place,
                                CompilerImage image, int image_fd, char digest[65],
                                char **args, HostLock *package_lock) {
  (void)image_fd;
  (void)digest;
  (void)place;
  int discover = 1;
  HostProviders providers = {0};
  const char *runner = prepare_runner(d, &discover, &providers);
#ifndef _WIN32
  prepare_data(d, &discover);
  prepare_html(d, &discover, providers.html);
#endif
  ZxValue modules = prepare_providers(d, NULL, discover, providers);

#ifdef _WIN32
  /* The Windows child opens its own files. Keep the configuration out of
   * the app's arguments, and remove both files after it has finished. */
  const char *scratch = driver_build_scratch(d);
  const char *name = image_filename(d, input);
  const char *file = driver_path(d, scratch, name);
  write_bytes(file, image.data, image.length);
  char *cwd = d->app_root ? NULL : host_realpath(".");
  if (!d->app_root && !cwd) {
    zx_error("cannot resolve application root");
  }
  const char *config =
      write_launch(d, scratch, d->app_root ? d->app_root : cwd, name, modules, 0);
  free(cwd);
  size_t size = sizeof(ZIRAN_RUN_CONFIG "=") + strlen(config);
  char *setting = source_alloc(&d->arena, size);
  snprintf(setting, size, ZIRAN_RUN_CONFIG "=%s", config);
  const char *environment[] = {setting, library_search(d, modules), NULL};
  driver_argument(d, runner);
  driver_argument(d, file);
#else
  if (image_fd < 0) {
    image_fd = memory_file("ziran-image", image.data, image.length);
#ifdef __linux__
    /* Only immutable snapshots qualify for reuse by the runner. */
    (void)fcntl(image_fd, F_ADD_SEALS,
                F_SEAL_WRITE | F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL);
#endif
  } else if (fcntl(image_fd, F_SETFD, 0)) {
    zx_error("cannot pass ZX image descriptor");
  }
  ZxValue hot = zx_void();
#ifdef __linux__
  hot = hot_code(d, runner, image, digest);
#endif
  pass_descriptors(d, image_fd, digest, place, modules, hot);
  name_app(d);
  driver_argument(d, input);
#endif
  for (size_t i = 0; args[i]; i++) {
    driver_argument(d, args[i]);
  }
  host_unlock(package_lock);
#ifdef _WIN32
  ZiranProcess process = {.argv = (const char *const *)d->args,
                          .environment = environment};
  ZiranProcessResult result;
  int failed = ziran_process_run(&process, &result);
  int error = errno;
  driver_remove_build(scratch);
  if (failed) {
    zx_error("cannot start %s: %s", runner, strerror(error));
  }
  exit(result.status);
#else
  execv(runner, d->args);
  zx_error("cannot start %s: %s", runner, strerror(errno));
#endif
}

#ifdef __linux__
#include "../gpu/x86.h"
#include "aot_library.h"
#endif

void driver_aot(Driver *d, const char *output, CompilerImage image) {
#ifdef __linux__
  if (!zx_image_is_current(image.data, image.length)) {
    zx_error("AOT requires a linked ZX01 image");
  }
  driver_directory(output);
  const ZxProgram *program = &d->runtime->program;
  const char *scratch = driver_build_scratch(d);
  const char *input;
  char digest[65];
  zx_sha256_hex((const char *)image.data, image.length, digest);
#ifdef ZIRAN_GPU
  if (d->gpu) {
    input = driver_path(d, scratch, "program.o");
  } else
#endif
  {
    char profile_digest[65];
    signed char *heat = compiler_aot_profile(program, digest, profile_digest);
    input = driver_path(d, scratch, "program.ll");
    FILE *out = zx_open_output(NULL, input);
    compiler_llvm(out, program, image, 1, NULL, heat, profile_digest);
    zx_finish_output(out);
    free(heat);
  }
  Driver cc = {0};
  const char *clang = driver_environment(d, "ZIRAN_CLANG");
  driver_argument(&cc, clang && *clang ? clang : "clang");
  driver_argument(&cc, "-Wno-override-module");
  driver_argument(&cc, "-O2");
  driver_argument(&cc, "-fPIC");
  driver_argument(&cc, "-fvisibility=hidden");
  driver_argument(&cc, "-shared");
  driver_argument(&cc, "-DZIRAN_AOT");
  driver_argument(&cc, "-I");
  driver_argument(&cc, driver_path(d, d->root, "src"));
  driver_argument(&cc, driver_path(d, d->root, "src/zx/compiled.c"));
  driver_argument(&cc, input);
  driver_argument(&cc, "-lm");
  int status = aot_compile(d, &cc, scratch, output, image, input, digest);
  free(cc.args);
  driver_remove_build(scratch);
  if (status) {
    zx_error("AOT compilation failed with status %d", status);
  }
#else
  (void)d;
  (void)output;
  (void)image;
  zx_error("ZX01 AOT packaging requires Linux");
#endif
}

#ifndef _WIN32
/* The host files and program.so are compiled one after the other from the same
 * headers. An edit in between would give them different layouts. */
static void check_host_file(Driver *d, const char *file, const char *output) {
  if (!file) {
    return;
  }
  const char *name = strrchr(file, '/') + 1;
  if (make_runner(d, name, "-srq")) {
    zx_error("SDK dependencies of %s changed during the build, run it again", file);
  }
#ifdef __linux__
  /* Another build can replace the host after package_copy. Make then sees a
   * current target even if the package still contains the old bytes. */
  char current[65], packaged[65];
  if (!aot_checksum(file, current) ||
      !aot_checksum(driver_path(d, output, name), packaged) ||
      strcmp(current, packaged)) {
    zx_error("cannot verify packaged %s against the current SDK, run the build again",
             name);
  }
#else
  (void)output;
#endif
}
#endif

#ifdef __linux__
static void package_desktop(Driver *d, const char *output, const char *image) {
  const char *root = d->project_root ? d->project_root : d->app_root;
  const char *id = root ? package_app_id(d->runtime, &d->arena, root) : NULL;
  if (!id || !*id) {
    id = source_text(&d->arena, image, strlen(image) - 3);
  }
  write_bytes(driver_path(d, output, "ziran-app-id"), id, strlen(id));
  int line;
  const char *icon =
      root ? package_detail(d->runtime, &d->arena, root, "icon", &line) : NULL;
  if (icon && !package_subpath(icon)) {
    zx_error("invalid package icon path: %s", icon);
  }
  const char *source =
      root ? driver_path(d, root, icon ? icon : "assets/icon.png") : NULL;
  const char *target = driver_path(d, output, "ziran-icon.png");
  if (icon || (source && host_readable(source))) {
    if (package_copy(d, source, target, 0)) {
      zx_error("cannot package icon %s: %s", source, strerror(errno));
    }
  } else if (host_unlink(target) && errno != ENOENT) {
    zx_error("cannot remove stale icon %s: %s", target, strerror(errno));
  }
}
#endif

/* Remove the libraries of an earlier package in OUTPUT that this one does not use. */
static void remove_unused(Driver *d, const char *output, ZxValue libraries,
                          const char *data, const char *html) {
  const char *folder = driver_path(d, output, "providers");
  char **names;
  int count = host_list(folder, &names);
  for (int i = 0; i < count; i++) {
    ZxValue path = zx_utf8(d->runtime, driver_path(d, "providers", names[i]));
    size_t j = 0;
    while (j < libraries.heap->length &&
           !zx_same_value(zx_get(d->runtime, libraries.heap->items[j],
                                 zx_utf8(d->runtime, "path")),
                          path)) {
      j++;
    }
    const char *file = driver_path(d, folder, names[i]);
    if (j == libraries.heap->length && host_unlink(file)) {
      zx_error("cannot remove old library %s: %s", file, strerror(errno));
    }
    free(names[i]);
  }
  if (count >= 0) {
    free(names);
  }
  if (!data) {
    host_unlink(driver_path(d, output, "zx-data.so"));
  }
  if (!html) {
    host_unlink(driver_path(d, output, "zx-html.so"));
  }
}

void driver_package_host(Driver *d, const char *input, const char *output,
                         CompilerImage image) {
  int discover = 0;
  HostProviders providers = {0};
  const char *runner = prepare_runner(d, &discover, &providers);
  int again = host_readable(driver_path(d, output, "launch.json"));
  if (host_mkdirs(driver_path(d, output, "providers"))) {
    zx_error("cannot create package directory %s: %s", output, strerror(errno));
  }
  ZxValue libraries = prepare_providers(d, output, discover, providers);
  const char *copy = driver_path(d, output, strrchr(runner, '/') + 1);
  if (package_copy(d, runner, copy, 1)) {
    zx_error("cannot package runner %s: %s", runner, strerror(errno));
  }
  const char *data = NULL, *html = NULL;
#ifdef _WIN32
  driver_windows_dlls(d, runner, output);
#else
  data = prepare_data(d, &discover);
  if (data && package_copy(d, data, driver_path(d, output, "zx-data.so"), 0)) {
    zx_error("cannot package data provider %s: %s", data, strerror(errno));
  }
  html = prepare_html(d, &discover, providers.html);
  if (html && package_copy(d, html, driver_path(d, output, "zx-html.so"), 0)) {
    zx_error("cannot package the HTML document %s: %s", html, strerror(errno));
  }
#endif
  const char *name = image_filename(d, input);
  const char *file = driver_path(d, output, name);
  write_bytes(file, image.data, image.length);
#ifdef __linux__
  driver_aot(d, driver_path(d, output, "program.so"), image);
  if (!strcmp(strrchr(runner, '/') + 1, "ziran-ui")) {
    package_desktop(d, output, name);
  }
  write_launch(d, output, ".", name, libraries, 1);
#else
  write_launch(d, output, ".", name, libraries, 0);
#endif
#ifndef _WIN32
  check_host_file(d, runner, output);
  check_host_file(d, data, output);
  check_host_file(d, html, output);
#endif
  if (again) {
    remove_unused(d, output, libraries, data, html);
  }
  puts(output);
}
