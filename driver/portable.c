/* The ZX command shares source discovery, all language frontends, linking
 * and image encoding with the native driver. Only the host boundary differs. */
#include <zx/runtime.h>
#include "../core/source.h"
#include "../core/profile.h"
#include "../../zx/context.h"
#include "../codegen/encode.h"
#include "../../platform/files.h"
#include "../../platform/image.h"
#include "../../platform/streams.h"
#include <errno.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>

#ifndef ZIRAN_WITHOUT_PYTHON
#include "../../platform/process.h"
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

/* For helpers that consume the complete request before writing their reply.
 * Keep stderr inherited for diagnostics and never interpret argv as shell text. */
int compiler_capture_request(char *const argv[], const char *input, size_t length,
                             ZiranProcessResult *result) {
  int in[2], out[2];
  if (pipe2(in, O_CLOEXEC)) {
    return -1;
  }
  if (pipe2(out, O_CLOEXEC)) {
    int saved = errno;
    close(in[0]);
    close(in[1]);
    errno = saved;
    return -1;
  }
  pid_t pid;
  posix_spawn_file_actions_t actions;
  int error = posix_spawn_file_actions_init(&actions);
  if (!error) {
    error = posix_spawn_file_actions_adddup2(&actions, in[0], STDIN_FILENO);
    if (!error) {
      error = posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
    }
    if (!error) {
      error = posix_spawnp(&pid, argv[0], &actions, NULL, argv, environ);
    }
    posix_spawn_file_actions_destroy(&actions);
  }
  close(in[0]);
  close(out[1]);
  if (error) {
    close(in[1]);
    close(out[0]);
    errno = error;
    return -1;
  }
  /* Bound each transfer across the guest/host boundary. */
  const size_t chunk = 65536;
  while (length) {
    ssize_t n = write(in[1], input, length < chunk ? length : chunk);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      error = n < 0 ? errno : EIO;
      break;
    }
    input += n;
    length -= n;
  }
  close(in[1]);
  size_t used = 0, capacity = 0;
  char *bytes = NULL;
  while (!error) {
    if (used == capacity) {
      if (capacity >= SIZE_MAX / 2) {
        error = EOVERFLOW;
        break;
      }
      capacity = capacity ? 2 * capacity : 8192;
      char *grown = realloc(bytes, capacity + 1);
      if (!grown) {
        error = ENOMEM;
        break;
      }
      bytes = grown;
    }
    size_t room = capacity - used;
    ssize_t n = read(out[0], bytes + used, room < chunk ? room : chunk);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      error = n < 0 ? errno : 0;
      break;
    }
    used += n;
  }
  close(out[0]);
  int status;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      error = errno;
      break;
    }
  }
  if (error) {
    free(bytes);
    errno = error;
    return -1;
  }
  bytes[used] = 0;
  result->output = bytes;
  result->length = used;
  result->status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
  return 0;
}
#endif

/* The enclosing ZX runtime checks each shadow-stack allocation. Guest C
 * cannot read its host stack bounds. Use the unknown-bounds convention of
 * context.h and retain the nested runtime's independent depth limit. */
int zx_stack_measure(ZxRuntime *r) {
  return zx_stack_between(r, 0, 0);
}

static zx_value process(zx_value request) {
  return zxv_call1(zxv_value_service("process"), request);
}

static char *argument(zx_value words, size_t index) {
  zx_value word = zxv_get(words, zxv_number(index));
  if (!zxv_is_string(word)) {
    zx_error("expected a command argument");
  }
  char *text = zxv_utf8(word);
  if (!text) {
    zx_error("out of memory");
  }
  return text;
}

static zx_value field(zx_value item, const char *name) {
  return zxv_get(item, zxv_string(name));
}

static zx_value file_request(zx_value request) {
  zx_value reply = process(request);
  zx_value error = field(reply, "error");
  if (zxv_truth(error)) {
    errno = -(int)zxv_as_number(field(error, "errno"));
    return zxv_null();
  }
  return field(reply, "value");
}

static zx_value file_query(const char *op, const char *path) {
  return file_request(zxv_record("file", zxv_string(op), "path", zxv_string(path)));
}

char *host_realpath(const char *path) {
  zx_value resolved = file_query("realpath", path);
  return zxv_is_string(resolved) ? zxv_utf8(resolved) : NULL;
}

size_t host_root_length(const char *path) {
  return path[0] == '/';
}

char *host_cache_home(void) {
  const char *base = getenv("XDG_CACHE_HOME");
  if (base && host_absolute(base)) {
    return strdup(base);
  }
  const char *home = getenv("HOME");
  if (!home || !host_absolute(home)) {
    return NULL;
  }
  size_t length = strlen(home);
  if (length > SIZE_MAX - sizeof "/.cache") {
    return NULL;
  }
  char *path = malloc(length + sizeof "/.cache");
  if (path) {
    memcpy(path, home, length);
    memcpy(path + length, "/.cache", sizeof "/.cache");
  }
  return path;
}

void host_normalize(char *path) {
  (void)path; /* The process service already uses slash-separated paths. */
}

int host_stat(const char *path, int follow, HostFileInfo *info) {
  zx_value status = file_query(follow ? "stat" : "lstat", path);
  if (zxv_equal(status, zxv_null())) {
    return -1;
  }
  unsigned mode = (unsigned)zxv_as_number(field(status, "mode"));
  info->kind = S_ISREG(mode)   ? HOST_FILE
               : S_ISDIR(mode) ? HOST_DIRECTORY
               : S_ISLNK(mode) ? HOST_LINK
                               : HOST_OTHER;
  info->size = (uint64_t)zxv_as_number(field(status, "size"));
  info->device = (uint64_t)zxv_as_number(field(status, "dev"));
  info->inode = (uint64_t)zxv_as_number(field(status, "ino"));
  info->changed_ns = (int64_t)(zxv_as_number(field(status, "ctimeMs")) * 1000000);
  return 0;
}

int host_readable(const char *path) {
  zx_value value = file_request(zxv_record("file", zxv_string("access"), "path",
                                           zxv_string(path), "mode", zxv_number(4)));
  return !zxv_equal(value, zxv_null());
}

static char *read_bytes(const char *path, int regular, size_t *length) {
  zx_value bytes = file_request(
      zxv_record("file", zxv_string("read"), "path", zxv_string(path), "byteString",
                 zxv_boolean(1), "regular", zxv_boolean(regular)));
  if (!zxv_is_bytes(bytes)) {
    return NULL;
  }
  *length = (size_t)zxv_length(bytes);
  return zxv_utf8(bytes);
}

/* The process service already returned an owned byte buffer. Source readers
 * consume it directly instead of round-tripping it through guest stdio. */
char *compiler_read_bytes(const char *path, size_t *length) {
  return read_bytes(path, 0, length);
}

void zx_load_file(ZxRuntime *r, const char *path) {
  size_t length;
  char *data = read_bytes(path, 0, &length);
  if (!data) {
    zx_error("cannot open %s", path);
  }
  zx_load(r, (const unsigned char *)data, length);
  free(data);
}

const char *host_map_regular(const char *path, size_t *length) {
  return read_bytes(path, 1, length);
}

void host_unmap(const char *bytes, size_t length) {
  (void)length;
  free((void *)bytes);
}

FILE *host_tmpfile(void) {
  return tmpfile();
}

FILE *host_fopen(const char *path, const char *mode) {
  if (strcmp(mode, "r") && strcmp(mode, "rb")) {
    errno = EINVAL;
    return NULL;
  }
  size_t size;
  char *bytes = read_bytes(path, 0, &size);
  if (!bytes) {
    return NULL;
  }
  FILE *file = host_stream_input(bytes, size);
  free(bytes);
  return file;
}

static int compare_names(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}

int host_list(const char *path, char ***names) {
  zx_value result = file_query("readdir", path);
  if (zxv_equal(result, zxv_null())) {
    return -1;
  }
  zx_value items = field(result, "names");
  size_t count = (size_t)zxv_length(items);
  char **entries = calloc(count + 1, sizeof *entries);
  if (!entries) {
    zx_error("out of memory");
  }
  for (size_t i = 0; i < count; i++) {
    entries[i] = argument(items, i);
  }
  qsort(entries, count, sizeof *entries, compare_names);
  *names = entries;
  return (int)count;
}

static void publish(const char *path, CompilerImage image) {
  zx_value bytes = zxv_bytes_from(image.data, image.length);
  /* Exclusive creation also protects input files through hard links. */
  zx_value reply =
      process(zxv_record("file", zxv_string("write"), "path", zxv_string(path), "flags",
                         zxv_string("wx"), "data", bytes));
  zx_value error = field(reply, "error");
  if (zxv_truth(error)) {
    const char *code = zxv_utf8(field(error, "code"));
    if (code && !strcmp(code, "EEXIST")) {
      zx_error("output already exists: %s (choose a new path with -o)", path);
    }
    zx_error("cannot write output %s (%s)", path, code ? code : "file error");
  }
}

int main(void) {
  zx_value words = process(zxv_null());
  if (zxv_is_array(words) && zxv_length(words) == 2 &&
      !strcmp(argument(words, 1), "--version")) {
    zxv_print(zxv_string("Ziran " ZIRAN_SDK_VERSION " " ZIRAN_LANGUAGES));
    return 0;
  }
  if (!zxv_is_array(words) || zxv_length(words) < 3) {
    zx_error("usage: compiler.zx build SOURCE [UNIT ...] [-DNAME=VALUE] --target zx -o "
             "IMAGE");
  }
  size_t count = (size_t)zxv_length(words);
  char *command = argument(words, 1);
  int check = !strcmp(command, "check");
  if (!check && strcmp(command, "build") && strcmp(command, "encode")) {
    zx_error("unsupported portable compiler command: %s", command);
  }
  zx_value sdk = process(zxv_string("ZIRAN_ROOT"));
  if (!zxv_is_string(sdk) || !zxv_length(sdk)) {
    zx_error("set ZIRAN_ROOT to the SDK directory");
  }
  const char *root = zxv_utf8(sdk);
  const char *input = argument(words, 2), *output = NULL;
  const char **units = calloc(count, sizeof *units);
  const char **defines = calloc(count * 2, sizeof *defines);
  if (!root || !units || !defines) {
    zx_error("out of memory");
  }
  size_t n = 0, d = 0;
  for (size_t i = 3; i < count; i++) {
    const char *arg = argument(words, i);
    if (!strcmp(arg, "-o") && i + 1 < count) {
      output = argument(words, ++i);
    } else if (!strcmp(arg, "--sdk-version") && i + 1 < count) {
      const char *expected = argument(words, ++i);
      if (strcmp(expected, ZIRAN_SDK_VERSION)) {
        zx_error("portable compiler SDK %s does not match %s", ZIRAN_SDK_VERSION,
                 expected);
      }
    } else if (!strcmp(arg, "--target") && i + 1 < count) {
      if (strcmp(argument(words, ++i), "zx")) {
        zx_error("the portable compiler emits ZX images");
      }
    } else if (!strncmp(arg, "-D", 2) || !strncmp(arg, "-I", 2) ||
               !strcmp(arg, "-include")) {
      const char *value = arg + (arg[1] == 'i' ? 8 : 2);
      if (!*value && i + 1 < count) {
        value = argument(words, ++i);
      }
      if (!*value || (arg[1] == 'D' && *value == '-')) {
        zx_error("invalid %s argument", arg);
      }
      if (arg[1] != 'D') {
        defines[d++] = arg[1] == 'I' ? "-I" : "-include";
      }
      defines[d++] = value;
    } else if (arg[0] != '-') {
      units[n++] = arg;
    } else {
      zx_error("invalid compiler option: %s", arg);
    }
  }
  if (!check && !output) {
    zx_error("an output path is required (-o IMAGE)");
  }
  ZxRuntime runtime = {0};
  if (n || d) {
    compiler_source_files(&runtime, input, root, NULL, 0, units, n, defines);
  } else {
    compiler_source(&runtime, input, root, NULL, NULL, 0, NULL);
  }
  CompilerProfile phase;
  if (!check) {
    compiler_profile_enter(&phase, "encode", NULL);
    CompilerImage image = zx_encode_graph(&runtime.program, &runtime, zx_void());
    compiler_profile_count("image.bytes", image.length);
    compiler_profile_leave(&phase);
    compiler_profile_enter(&phase, "publish", NULL);
    publish(output, image);
    compiler_profile_leave(&phase);
    free(image.data);
  }
  compiler_profile_enter(&phase, "dispose", NULL);
  compiler_dispose(&runtime);
  compiler_profile_leave(&phase);
  return 0;
}
