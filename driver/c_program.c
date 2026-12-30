/* ziran cc: C files and objects become a Linux program or objects.
 *
 * It takes the options that GCC and Clang have for this, so that a Makefile can call
 * either. Nothing else runs: no assembler, no linker and no other compiler. */
#include "c_program.h"

#if defined(__linux__) && defined(__x86_64__) && !defined(ZIRAN_WITHOUT_C99)
#include "../../../modules/elf/ziran_elf_link.h"
#include "../../../modules/elf/ziran_elf_read.h"
#include "../../platform/environment.h"
#include "../frontends/c99/machine.h"
#include "../gpu/build.h"
#include "../machine/machine.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
  const char **items;
  size_t count;
} Texts;

typedef struct {
  const char *path;
  MachineUnit *unit; /* of a C file, NULL for an object */
  ziran_elf_object object;
} Unit;

typedef struct {
  Driver d;
  const char *root;
  Texts inputs, options, folders, libraries;
  const char *output;
  int objects_only, fixed, stripped;
  int level; /* of optimization, 0 to 3 */
  size_t jobs;
  int uses_gpu;
  MachineGpu *gpu;
  Unit *units;
  size_t next; /* the unit that a thread reads next */
  pthread_mutex_t lock;
  ziran_elf_library *files;
  size_t file_count;
} Build;

static void add(Build *b, Texts *list, const char *text) {
  if (!(list->count & (list->count + 1))) {
    const char **items =
        source_alloc(&b->d.arena, 2 * (list->count + 1) * sizeof *items);
    if (list->count) {
      memcpy(items, list->items, list->count * sizeof *items);
    }
    list->items = items;
  }
  list->items[list->count++] = text;
}

static int ends(const char *text, const char *end) {
  size_t length = strlen(text), size = strlen(end);
  return length > size && !strcmp(text + length - size, end);
}

static int starts(const char *text, const char *start) {
  return !strncmp(text, start, strlen(start));
}

/* The value of an option with one letter, in the same argument or in the next one. */
static const char *value(int argc, char **argv, int *i) {
  const char *option = argv[*i];
  if (option[2]) {
    return option + 2;
  }
  if (*i + 1 >= argc) {
    zx_error("%s needs a value", option);
  }
  return argv[++*i];
}

static void add_folders(Build *b, const char *variable, Texts *list,
                        const char *option) {
  char *text = host_environment(variable);
  char *copy = text ? source_text(&b->d.arena, text, strlen(text)) : NULL;
  free(text);
  for (char *rest = copy; rest;) {
    char *folder = rest;
    rest = strchr(folder, ':');
    if (rest) {
      *rest++ = 0;
    }
    if (option) {
      add(b, list, option);
    }
    add(b, list, *folder ? folder : ".");
  }
}

/* Options that change nothing here: warnings, debugging data and what always holds. */
static int needless(const char *option) {
  static const char *const known[] = {
      "-w",        "-pipe",         "-pthread",
      "-pedantic", "-march=x86-64", "-fPIC",
      "-fpic",     "-fPIE",         "-fno-strict-aliasing",
      "-fwrapv",   "-fno-common"};
  for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
    if (!strcmp(option, known[i])) {
      return 1;
    }
  }
  return option[1] == 'g' || (option[1] == 'W' && !strchr(option, ','));
}

static void read_options(Build *b, int argc, char **argv) {
  static const char *const standards[] = {"c99",   "c11",   "c17",
                                          "gnu99", "gnu11", "gnu17"};
  static const char *const versions[] = {"__STDC_VERSION__=199901L",
                                         "__STDC_VERSION__=201112L",
                                         "__STDC_VERSION__=201710L"};
  for (int i = 2; i < argc; i++) {
    const char *option = argv[i];
    if (option[0] != '-') {
      add(b, &b->inputs, option);
    } else if (!strcmp(option, "-c")) {
      b->objects_only = 1;
    } else if (!strcmp(option, "-s")) {
      b->stripped = 1;
    } else if (!strcmp(option, "--gpu")) {
      b->uses_gpu = 1;
    } else if (!strcmp(option, "-pie") || !strcmp(option, "-no-pie")) {
      b->fixed = option[1] == 'n';
    } else if (!strcmp(option, "-include")) {
      if (++i == argc) {
        zx_error("-include needs a value");
      }
      add(b, &b->options, option);
      add(b, &b->options, argv[i]);
    } else if (starts(option, "-std=")) {
      size_t k = 0, count = sizeof standards / sizeof *standards;
      while (k < count && strcmp(option + 5, standards[k])) {
        k++;
      }
      if (k == count) {
        zx_error("%s: Ziran compiles C99, C11 and C17", option);
      }
      /* Each standard with "gnu" is three places after the one with "c". */
      add(b, &b->options, "-U");
      add(b, &b->options, "__STDC_VERSION__");
      add(b, &b->options, "-D");
      add(b, &b->options, versions[k % 3]);
      if (option[5] == 'c') {
        /* System headers then only declare what a file asks for. */
        add(b, &b->options, "-D");
        add(b, &b->options, "__STRICT_ANSI__=1");
      }
    } else if (option[1] && strchr("DUI", option[1])) {
      static const char *const names[] = {"-D", "-U", "-I"};
      add(b, &b->options, names[strchr("DUI", option[1]) - "DUI"]);
      add(b, &b->options, value(argc, argv, &i));
    } else if (option[1] == 'O') {
      /* -O means 1, and -Os, -Oz, -Og and -Ofast are near 2. */
      b->level = !option[2] ? 1 : strchr("0123", option[2]) ? option[2] - '0' : 2;
    } else if (option[1] == 'j') {
      const char *text = value(argc, argv, &i);
      char *end;
      b->jobs = strtoul(text, &end, 10);
      if (*end || !b->jobs) {
        zx_error("-j %s: expected the number of files to compile at once", text);
      }
    } else if (option[1] == 'o') {
      b->output = value(argc, argv, &i);
    } else if (option[1] == 'L') {
      add(b, &b->folders, value(argc, argv, &i));
    } else if (option[1] == 'l') {
      add(b, &b->libraries, value(argc, argv, &i));
    } else if (!needless(option)) {
      zx_error("ziran cc does not know the option %s", option);
    }
  }
  if (!b->inputs.count) {
    zx_error("usage: ziran cc [--gpu] [OPTION...] FILE.c|FILE.o ... [-lNAME ...] [-o "
             "OUTPUT]");
  }
  if (b->objects_only && b->output && b->inputs.count > 1) {
    zx_error("-c with -o takes one C file");
  }
  if (!b->level) {
    add(b, &b->options, "-U");
    add(b, &b->options, "__OPTIMIZE__");
  }
  add_folders(b, "CPATH", &b->options, "-I");
  add_folders(b, "C_INCLUDE_PATH", &b->options, "-I");
}

/* ---------- C files ---------- */

static int is_c(const Unit *unit) {
  return ends(unit->path, ".c");
}

/* Reads C files until none is left. Several threads do this at once. */
static void *read_files(void *build) {
  Build *b = build;
  for (;;) {
    pthread_mutex_lock(&b->lock);
    size_t index = b->next++;
    pthread_mutex_unlock(&b->lock);
    if (index >= b->inputs.count) {
      return NULL;
    }
    Unit *unit = &b->units[index];
    if (is_c(unit)) {
      unit->unit = c99_machine_unit(&(CMachineFile){
          .path = unit->path, .root = b->root, .options = b->options.items});
    }
  }
}

/* Opens the GPU, which takes about as long as reading the files does. */
static void *open_gpu(void *data) {
  Build *b = data;
  b->d.gpu = gpu_build_open(0);
  b->gpu = machine_gpu(b->d.gpu);
  return NULL;
}

/* Share slots with tools/compiler-cache.py. No job ever has to wait for a
 * slot, and the kernel releases the leases even if the build is killed. */
static size_t lease_workers(int *leases, size_t jobs) {
  char path[80];
  snprintf(path, sizeof path, "/tmp/ziran-workers-%lu", (unsigned long)geteuid());
  if (mkdir(path, 0700) && errno != EEXIST) {
    zx_error("cannot create %s", path);
  }
  int dir = open(path, O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  struct stat st;
  if (dir < 0 || fstat(dir, &st) || st.st_uid != geteuid() || (st.st_mode & 077)) {
    zx_error("unsafe worker directory %s", path);
  }
  size_t n = 0;
  for (size_t i = 0; i < jobs; i++) {
    char name[32];
    snprintf(name, sizeof name, "%zu", i);
    int fd = openat(dir, name, O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
      zx_error("cannot open worker slot %s/%s", path, name);
    }
    if (!flock(fd, LOCK_EX | LOCK_NB)) {
      leases[n++] = fd;
    } else {
      if (errno != EWOULDBLOCK) {
        zx_error("cannot lock worker slot %s/%s", path, name);
      }
      close(fd);
    }
  }
  close(dir);
  return n;
}

static void compile(Build *b) {
  size_t count = 0, threads = 0;
  MachineUnit **units =
      source_alloc(&b->d.arena, b->inputs.count * sizeof(MachineUnit *));
  ziran_elf_object *objects =
      source_alloc(&b->d.arena, b->inputs.count * sizeof *objects);
  for (size_t i = 0; i < b->inputs.count; i++) {
    count += (size_t)is_c(&b->units[i]);
  }
  if (!count) {
    return;
  }
  long processors = sysconf(_SC_NPROCESSORS_ONLN);
  size_t jobs = b->jobs          ? b->jobs
                : processors > 4 ? 4
                : processors > 0 ? (size_t)processors
                                 : 1;
  jobs = jobs < count ? jobs : count;
  int *leases = source_alloc(&b->d.arena, jobs * sizeof *leases);
  size_t leased = lease_workers(leases, jobs);
  jobs = leased ? leased : 1;
  pthread_t *running = source_alloc(&b->d.arena, jobs * sizeof *running), gpu;
  int opening = b->uses_gpu && !pthread_create(&gpu, NULL, open_gpu, b);
  add(b, &b->options, NULL);
  pthread_mutex_init(&b->lock, NULL);
  while (threads + 1 < jobs &&
         !pthread_create(&running[threads], NULL, read_files, b)) {
    threads++;
  }
  read_files(b);
  for (size_t i = 0; i < threads; i++) {
    pthread_join(running[i], NULL);
  }
  pthread_mutex_destroy(&b->lock);
  if (opening) {
    pthread_join(gpu, NULL);
  } else if (b->uses_gpu) {
    open_gpu(b);
  }
  count = 0;
  for (size_t i = 0; i < b->inputs.count; i++) {
    if (is_c(&b->units[i])) {
      units[count++] = b->units[i].unit;
    }
  }
  machine_compile(units, count,
                  &(MachineOptions){.level = b->level,
                                    .threads = (unsigned)jobs,
                                    .fixed = b->fixed && !b->objects_only,
                                    .gpu = b->gpu},
                  objects);
  for (size_t i = 0; i < leased; i++) {
    close(leases[i]);
  }
  machine_gpu_free(b->gpu);
  gpu_build_finish(b->d.gpu);
  count = 0;
  for (size_t i = 0; i < b->inputs.count; i++) {
    if (is_c(&b->units[i])) {
      b->units[i].object = objects[count++];
    }
  }
}

/* NAME.o for the C file FOLDER/NAME.c, as other compilers call it. */
static const char *object_name(Build *b, const char *path) {
  const char *slash = strrchr(path, '/');
  char *name = source_text(&b->d.arena, slash ? slash + 1 : path,
                           strlen(slash ? slash + 1 : path));
  name[strlen(name) - 1] = 'o';
  return name;
}

static void write_objects(Build *b) {
  for (size_t i = 0; i < b->inputs.count; i++) {
    unsigned char *data;
    size_t size;
    char error[256];
    const char *path = b->units[i].path;
    if (!ziran_elf_write(&b->units[i].object, &data, &size, error, sizeof error)) {
      zx_error("%s: %s", path, error);
    }
    driver_publish(
        &(DriverOutput){b->output ? b->output : object_name(b, path), data, size}, 1);
    free(data);
  }
}

/* ---------- objects and libraries ---------- */

static void read_object(Build *b, Unit *unit) {
  char error[256];
  size_t size;
  const char *data = driver_read(&b->d, unit->path, &size);
  if (!ziran_elf_read(data, size, &unit->object, error, sizeof error)) {
    zx_error("%s: %s", unit->path, error);
  }
}

/* The files that a text in the place of a library names, as glibc's libm.so does:
 *   GROUP ( /lib/x86_64-linux-gnu/libm.so.6 AS_NEEDED ( /lib/.../libmvec.so.1 ) ) */
static void read_script(Build *b, const char *path, char *text);

static void read_library(Build *b, const char *path) {
  size_t size;
  char *data;
  for (size_t i = 0; i < b->file_count; i++) {
    if (!strcmp(b->files[i].name, path)) {
      return;
    }
  }
  data = driver_read(&b->d, path, &size);
  if (size > 4 && !memcmp(data, "\177ELF", 4)) {
    ziran_elf_library *files =
        source_alloc(&b->d.arena, (b->file_count + 1) * sizeof *files);
    if (b->file_count) {
      memcpy(files, b->files, b->file_count * sizeof *files);
    }
    files[b->file_count++] = (ziran_elf_library){data, size, path};
    b->files = files;
  } else {
    read_script(b, path, data);
  }
}

static void read_script(Build *b, const char *path, char *text) {
  static const char space[] = " \t\r\n(),;";
  int found = 0;
  for (char *comment; (comment = strstr(text, "/*"));) {
    char *end = strstr(comment, "*/");
    size_t length = end ? (size_t)(end + 2 - comment) : strlen(comment);
    memset(comment, ' ', length);
  }
  for (char *word = text + strspn(text, space); *word;) {
    size_t length = strcspn(word, space);
    char *next = word + length + (word[length] != 0);
    word[length] = 0;
    if (*word == '/' && strstr(word, ".so")) {
      read_library(b, word);
      found = 1;
    }
    word = next + strspn(next, space);
  }
  if (!found) {
    zx_error("%s is neither a shared library nor a list of them", path);
  }
}

/* An archive without members. glibc 2.34 has these for what moved into libc. */
static int empty_archive(Build *b, const char *path) {
  HostFileInfo info;
  return !host_stat(path, 1, &info) && info.kind == HOST_FILE && info.size == 8 &&
         !memcmp(driver_read(&b->d, path, NULL), "!<arch>\n", 8);
}

static void find_library(Build *b, const char *name) {
  size_t size = strlen(name) + sizeof "lib.so";
  char *shared = source_alloc(&b->d.arena, size), *archive;
  snprintf(shared, size, "lib%s.so", name);
  archive = source_text(&b->d.arena, shared, size - 1);
  snprintf(archive, size, "lib%s.a", name);
  for (size_t i = 0; i < b->folders.count; i++) {
    const char *path = driver_path(&b->d, b->folders.items[i], shared);
    if (host_exists(path)) {
      read_library(b, path);
      return;
    }
    path = driver_path(&b->d, b->folders.items[i], archive);
    if (host_exists(path)) {
      if (!empty_archive(b, path)) {
        zx_error("%s: ziran cc links shared libraries, not archives", path);
      }
      return;
    }
  }
  zx_error("cannot find lib%s.so. Its folder can be given with -L", name);
}

static void link_program(Build *b) {
  static const char *const system[] = {"/usr/local/lib/x86_64-linux-gnu",
                                       "/lib/x86_64-linux-gnu",
                                       "/usr/lib/x86_64-linux-gnu",
                                       "/usr/local/lib64",
                                       "/lib64",
                                       "/usr/lib64",
                                       "/usr/local/lib",
                                       "/lib",
                                       "/usr/lib"};
  ziran_elf_input *inputs = source_alloc(&b->d.arena, b->inputs.count * sizeof *inputs);
  ziran_elf_program program = {.inputs = inputs,
                               .input_count = b->inputs.count,
                               .fixed = b->fixed,
                               .stripped = b->stripped};
  const char *output = b->output ? b->output : "a.out";
  unsigned char *data;
  size_t size;
  char error[512];
  add_folders(b, "LIBRARY_PATH", &b->folders, NULL);
  for (size_t i = 0; i < sizeof system / sizeof *system; i++) {
    add(b, &b->folders, system[i]);
  }
  for (size_t i = 0; i < b->libraries.count; i++) {
    find_library(b, b->libraries.items[i]);
  }
  find_library(b, "c");
  for (size_t i = 0; i < b->inputs.count; i++) {
    inputs[i] = (ziran_elf_input){&b->units[i].object, b->units[i].path};
  }
  program.libraries = b->files;
  program.library_count = b->file_count;
  if (!ziran_elf_link(&program, &data, &size, error, sizeof error)) {
    zx_error("%s", error);
  }
  driver_publish(&(DriverOutput){output, data, size}, 1);
  free(data);
  if (host_executable(output)) {
    zx_error("cannot make %s a program: %s", output, strerror(errno));
  }
}

int driver_c_program(int argc, char **argv, const char *root) {
  Build b = {.root = root, .fixed = 1};
  read_options(&b, argc, argv);
  b.units = source_alloc(&b.d.arena, b.inputs.count * sizeof *b.units);
  for (size_t i = 0; i < b.inputs.count; i++) {
    b.units[i].path = b.inputs.items[i];
    if (!is_c(&b.units[i]) && (b.objects_only || !ends(b.units[i].path, ".o"))) {
      zx_error("%s: ziran cc takes %s", b.units[i].path,
               b.objects_only ? "C files after -c" : "C files and objects");
    }
  }
  compile(&b);
  for (size_t i = 0; i < b.inputs.count; i++) {
    if (!is_c(&b.units[i])) {
      read_object(&b, &b.units[i]);
    }
  }
  if (b.objects_only) {
    write_objects(&b);
  } else {
    link_program(&b);
  }
  for (size_t i = 0; i < b.inputs.count; i++) {
    if (is_c(&b.units[i])) {
      machine_free_object(&b.units[i].object);
      c99_machine_free(b.units[i].unit);
    } else {
      ziran_elf_forget(&b.units[i].object);
    }
  }
  source_free(&b.d.arena);
  return 0;
}
#else
int driver_c_program(int argc, char **argv, const char *root) {
  (void)argc;
  (void)argv;
  (void)root;
#ifdef ZIRAN_WITHOUT_C99
  zx_error("this compiler has no C support");
#else
  zx_error("ziran cc writes programs for x86-64 Linux, and runs there");
#endif
}
#endif
