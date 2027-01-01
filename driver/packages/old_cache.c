/* Up to version 0.14 Ziran kept what it built in one cache for all projects, under
   names made of its contents, so that it only grew. Such a version may still run beside
   this one. It builds again what is missing, so whatever it has not used lately can go.
 */
#define _GNU_SOURCE
#include "old_cache.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif
#include "../../../platform/compat.h"

enum { DAY = 24 * 60 * 60, RESULT_AGE = 2 * DAY, KEPT_AGE = 14 * DAY, LEVELS = 4 };

/* Folders with a file or folder for each result. */
static const char *const results[] = {"native",     "objects",      "artifacts",
                                      "frontend",   "web-hosts",    "web-engines",
                                      "web-fitted", "web-typed",    "web-typed-bodies",
                                      "compilers",  "web-compilers"};

/* Downloads, tools and test folders. Other programs keep files beside them. */
static const char *const kept[] = {
    "android",      "android-heif", "android-ocr",       "android-openssl",
    "android-png",  "cohort",       "converters",        "first",
    "format-tools", "glslang",      "image-locks",       "sdk",
    "tcc",          "tests",        "web-avif",          "web-cairo",
    "web-openssl",  "web-theora",   "windows-libraries", "windows-toolchain"};

static int64_t last_use(const char *path) {
#ifdef _WIN32
  HostFileInfo info;
  return host_stat(path, 0, &info) ? 0 : info.changed_ns / 1000000000;
#else
  struct stat info;
  if (lstat(path, &info)) {
    return 0;
  }
  /* Looking for old files reads the folders too. */
  return S_ISDIR(info.st_mode) || info.st_atime < info.st_mtime ? info.st_mtime
                                                                : info.st_atime;
#endif
}

/* Whether PATH or something in it was read or written during the last AGE seconds. */
static int in_use(const char *path, int64_t age, int levels) {
  if (time(NULL) - last_use(path) < age) {
    return 1;
  }
  char **names;
  int count = levels ? host_list(path, &names) : 0;
  int used = 0;
  for (int i = 0; i < count; i++) {
    Arena arena = {0};
    used = used || in_use(package_path(&arena, path, names[i]), age, levels - 1);
    source_free(&arena);
    free(names[i]);
  }
  if (count > 0) {
    free(names);
  }
  return used;
}

static void remove_old(const char *path) {
  static int told;
  HostFileInfo info;
  if (host_stat(path, 0, &info)) {
    return;
  }
  if (!told++) {
    fputs("Removing what older Ziran versions built and no longer use\n", stderr);
  }
  if (host_remove_tree(path)) {
    fprintf(stderr, "cannot remove %s: %s\n", path, strerror(errno));
  }
}

static void clean_folder(const char *folder, int64_t age) {
  char **names;
  int count = host_list(folder, &names);
  for (int i = 0; i < count; i++) {
    Arena arena = {0};
    const char *path = package_path(&arena, folder, names[i]);
    if (!in_use(path, age, LEVELS)) {
      remove_old(path);
    }
    source_free(&arena);
    free(names[i]);
  }
  if (count > 0) {
    free(names);
  }
}

static char *old_cache(Arena *arena) {
  char *home = host_cache_home();
  if (!home) {
    zx_error("cannot determine the user cache directory");
  }
  char *cache = package_path(arena, home, "ziran");
  free(home);
  return cache;
}

void old_cache_remove_project(Arena *arena, const char *root) {
  char digest[65];
  zx_sha256_hex(root, strlen(root), digest);
  const char *projects = package_path(arena, old_cache(arena), "projects");
  remove_old(package_path(arena, projects, digest));
}

/* A project had a copy of its packages for every version of its lock. Only the latest
   is linked, unless the project went back to an earlier one and uses that. */
static void clean_copies(Arena *arena, const char *project) {
  const char *folder = package_path(arena, project, "packages");
  char **names;
  int count = host_list(folder, &names), latest = 0;
  int64_t newest = -1;
  for (int i = 0; i < count; i++) {
    HostFileInfo info;
    if (!host_stat(package_path(arena, folder, names[i]), 0, &info) &&
        info.changed_ns > newest) {
      newest = info.changed_ns;
      latest = i;
    }
  }
  for (int i = 0; i < count; i++) {
    const char *copy = package_path(arena, folder, names[i]);
    if (i != latest && !in_use(copy, RESULT_AGE, LEVELS)) {
      remove_old(copy);
    }
  }
  for (int i = 0; i < count; i++) {
    free(names[i]);
  }
  if (count > 0) {
    free(names);
  }
}

#ifndef _WIN32
/* The launcher marked each image that it had checked. */
static void clean_marks(Arena *arena) {
  const char *data = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
  if (!data || *data != '/') {
    if (!home || *home != '/') {
      return;
    }
    data = package_path(arena, home, ".local/share");
  }
  clean_folder(package_path(arena, data, "ziran/apps/verified"), RESULT_AGE);
}
#endif

/* When nothing is left, its own files go too. Programs may have others there. */
static void remove_empty(Arena *arena, const char *cache) {
  static const char *const notes[] = {".cleaned",         ".retention-next",
                                      ".retention-scan",  ".retention-scanner.lock",
                                      ".retention-state", ".retention.lock"};
  int left = 0;
  for (size_t i = 0; i < sizeof results / sizeof *results; i++) {
    const char *folder = package_path(arena, cache, results[i]);
    left += host_rmdir(folder) && package_exists(folder);
  }
  const char *projects = package_path(arena, cache, "projects");
  if ((host_rmdir(projects) && package_exists(projects)) || left) {
    return;
  }
  for (size_t i = 0; i < sizeof notes / sizeof *notes; i++) {
    host_unlink(package_path(arena, cache, notes[i]));
  }
  host_rmdir(cache);
}

void old_cache_clean(Arena *arena) {
  const char *cache = old_cache(arena);
  const char *projects = package_path(arena, cache, "projects");
  const char *note = package_path(arena, cache, ".cleaned");
  if (!package_exists(projects) || in_use(note, DAY, 0)) {
    return;
  }
  FILE *file = host_fopen(note, "wb");
  if (!file || fputs("today\n", file) < 0 || fclose(file)) {
    fprintf(stderr, "cannot write %s: %s\n", note, strerror(errno));
    return;
  }
  for (size_t i = 0; i < sizeof results / sizeof *results; i++) {
    clean_folder(package_path(arena, cache, results[i]), RESULT_AGE);
  }
  for (size_t i = 0; i < sizeof kept / sizeof *kept; i++) {
    const char *path = package_path(arena, cache, kept[i]);
    if (package_exists(path) && !in_use(path, KEPT_AGE, LEVELS)) {
      remove_old(path);
    }
  }
  clean_folder(projects, KEPT_AGE);
  char **names;
  int count = host_list(projects, &names);
  for (int i = 0; i < count; i++) {
    clean_copies(arena, package_path(arena, projects, names[i]));
    free(names[i]);
  }
  if (count > 0) {
    free(names);
  }
#ifndef _WIN32
  clean_marks(arena);
#endif
  remove_empty(arena, cache);
}
