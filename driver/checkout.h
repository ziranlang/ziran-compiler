#ifndef ZIRAN_COMPILER_CHECKOUT_H
#define ZIRAN_COMPILER_CHECKOUT_H
#include "driver.h"
#ifndef _WIN32
#include <stdlib.h>
#include <unistd.h>
#endif

#if defined(__linux__) && defined(ZIRAN_COMPILER_INPUTS) && defined(ZIRAN_RUNNER_INPUTS)
#include <fcntl.h>
#include <glob.h>
#include <string.h>
#include <sys/stat.h>

static int checkout_input(const char *path, struct timespec built) {
  struct stat info;
  if (stat(path, &info) || !S_ISREG(info.st_mode)) {
    return 0;
  }
  return info.st_mtim.tv_sec < built.tv_sec ||
         (info.st_mtim.tv_sec == built.tv_sec && info.st_mtim.tv_nsec <= built.tv_nsec);
}

static int checkout_inputs(char *inputs, struct timespec built) {
  char *state;
  for (char *file = strtok_r(inputs, " ", &state); file;
       file = strtok_r(NULL, " ", &state)) {
    if (!strchr(file, '*')) {
      if (!checkout_input(file, built)) {
        return 0;
      }
      continue;
    }
    glob_t matches = {0};
    int current = glob(file, GLOB_ERR | GLOB_NOSORT, NULL, &matches) == 0;
    for (size_t i = 0; current && i < matches.gl_pathc; i++) {
      current = checkout_input(matches.gl_pathv[i], built);
    }
    globfree(&matches);
    if (!current) {
      return 0;
    }
  }
  return 1;
}

static int checkout_files(const char *root, const char *build, int need_runner,
                          int check_compiler) {
  if (!root || !build) {
    return 0;
  }
  /* Glob patterns are relative to the source tree. Save the caller's
     directory by descriptor so relative script paths survive the query. */
  int cwd = open(".", O_PATH | O_DIRECTORY | O_CLOEXEC);
  if (cwd < 0) {
    return 0;
  }
  int dir = open(build, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
  if (dir < 0 || chdir(root)) {
    if (dir >= 0) {
      close(dir);
    }
    close(cwd);
    return 0;
  }
  /* A concurrent Make may have replaced the driver since exec. Never
     validate the running code against the replacement's timestamp. */
  struct stat running, target;
  int same = !stat("/proc/self/exe", &running) &&
             !fstatat(dir, "ziran-compile", &target, 0) &&
             running.st_dev == target.st_dev && running.st_ino == target.st_ino;
  /* Lua includes Text outside the SDK's compiler header patterns. */
  char compiler[] =
      ZIRAN_COMPILER_INPUTS " modules/text/ziran_text.h src/compiler/frontends/*/*.inc";
  char runner[] = ZIRAN_RUNNER_INPUTS " src/zx/*.h";
  /* A direct run needs the runner dependencies. The embedded list is only
     valid while its defining makefiles predate the running driver. */
  char rules[] = "Makefile zx-runtime/portable.mk zx-runner/desktop.mk";
  int current =
      same && checkout_inputs(check_compiler ? compiler : rules, running.st_mtim);
  if (current && need_runner) {
    current = !fstatat(dir, "ziran-run", &target, 0) && S_ISREG(target.st_mode) &&
              checkout_inputs(runner, target.st_mtim);
  }
  close(dir);
  if (fchdir(cwd)) {
    zx_error("cannot restore working directory after checking build inputs");
  }
  close(cwd);
  return current;
}

static int checkout_current(int need_runner) {
  return checkout_files(getenv("ZIRAN_ROOT"), getenv("BUILD_DIR"), need_runner, 1);
}

int driver_runner_current(const char *root, const char *build) {
  return checkout_files(root, build, 1, 0);
}
#else
int driver_runner_current(const char *root, const char *build) {
  (void)root;
  (void)build;
  return 0;
}

static int checkout_current(int need_runner) {
  (void)need_runner;
  return 0;
}
#endif

#ifndef _WIN32
/* The launcher has passed the normal command line and an absolute driver
   path. A stale compiler must never handle the source. Let Make update it
   and restart with the original arguments and normal runner check. */
static void checkout_run(char **argv, int need_runner) {
  const char *root = getenv("ZIRAN_ROOT");
  if (!root || !*root || !getenv("BUILD_DIR") || argv[0][0] != '/') {
    zx_error("invalid checkout invocation");
  }
  if (!checkout_current(need_runner)) {
    Driver d = {0};
    driver_argument(&d, "make");
    driver_argument(&d, "-sr");
    driver_argument(&d, "-C");
    driver_argument(&d, root);
    driver_argument(&d, argv[0]);
    int status = driver_run_status(&d);
    free(d.args);
    if (status) {
      exit(status);
    }
    execv(argv[0], argv);
    zx_error("cannot restart %s", argv[0]);
  }
  if (!need_runner) {
    return;
  }
  char pid[32];
  snprintf(pid, sizeof pid, "%ld", (long)getpid());
  if (setenv("ZIRAN_RUNNER_CHECKED", pid, 1)) {
    zx_error("cannot record runner build status");
  }
}
#endif
#endif
