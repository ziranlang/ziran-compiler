#include "json.h"
#include "../codegen/native/native_emit.h"
#include "../gpu/x86.h"
#include "providers.h"
#include "windows_details.h"
#include "parts.h"
#include "windows_objects.h"
#include "windows_program.h"
#include "../core/frontend.h"
#include "../../zx/heap.h"
#include "../../zx/host_bindings.h"
#include "../../zx/json.h"
#include "../../zx/opcodes.h"
#include "../../zx/sha256.h"
#include "packages/packages.h"
#include "../../platform/files.h"
#include "../../platform/streams.h"
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../../platform/compat.h"

static char *suffix(Driver *d, const char *file, const char *extension) {
  size_t a = strlen(file), b = strlen(extension);
  char *out = source_alloc(&d->arena, a + b + 1);
  memcpy(out, file, a);
  memcpy(out + a, extension, b);
  return out;
}

/* VS Code prepends its own tools to PATH. Key on the selected executables so
   the SDK and the editor can share a host when they use the same toolchain. */
static const char *preview_executable(Driver *d, const char *command) {
  char *resolved = host_find_program(command);
  if (!resolved) {
    return NULL;
  }
  const char *result = source_text(&d->arena, resolved, strlen(resolved));
  free(resolved);
  return result;
}

/* Whether the browser runner has a builtin. A page with another one gets the C
   engine too. Keep equal to src/platform/web/operations.ts. */
static int browser_builtin(uint32_t id) {
  switch (id) {
  case ZX_BUILTIN_BYTES_OF:
  case ZX_BUILTIN_VALUE_ID:
  case ZX_BUILTIN_USERDATA_STATE:
  case ZX_BUILTIN_IS_ACCESSOR:
  case ZX_BUILTIN_FRAME_AT:
  case ZX_BUILTIN_FUNCTION_INFO:
  case ZX_BUILTIN_FUNCTION_LINES:
  case ZX_BUILTIN_CAPTURE:
  case ZX_BUILTIN_SET_CAPTURE:
  case ZX_BUILTIN_FRAME_LOCAL:
  case ZX_BUILTIN_SET_FRAME_LOCAL:
  case ZX_BUILTIN_GC_COUNT:
  case ZX_BUILTIN_GC_AUTOMATIC:
  case ZX_BUILTIN_FIBER_NEW:
  case ZX_BUILTIN_FIBER_RESUME:
  case ZX_BUILTIN_FIBER_YIELD:
  case ZX_BUILTIN_FIBER_STATE:
  case ZX_BUILTIN_FIBER_CURRENT:
    return 0;
  default:
    return 1;
  }
}

static int web_document_pinch(const ZxProgram *p);

/* Match makesBytes in platform/web/execution.ts. Only the function that
   sends bytes to an unavailable native may ignore the byte operation. */
static int web_absent_native(const ZxHeap *name) {
  return zx_name_is(name, "host.terminal") || zx_name_is(name, "host.scheduler") ||
         zx_name_is(name, "host.spliceOverlap");
}

/* No page can open the socket that the TCP calls of C run on. */
static int web_socket_call(const ZxHeap *name) {
  static const char prefix[] = "__c_tcp_";
  for (size_t i = 0; prefix[i]; i++) {
    if (i >= name->length || name->text[i] != prefix[i]) {
      return 0;
    }
  }
  return 1;
}

/* For editor previews, only the application image changes on most builds.
   Match the host choices made in tools/web/build.ts before reusing its output.
   Service adapters and async validation still go through the full web builder. */
static const char *preview_key(Driver *d, const char *output, const char *services,
                               const char *natives, const char **host_key,
                               const char **pack_key) {
  const char *preview = driver_environment(d, "ZIRAN_WEB_PREVIEW");
  /* The editor cache has no identity for an explicitly chosen stock pack.
     Validate that pack even if this output has a current local preview. */
  const char *stock = driver_environment(d, "ZIRAN_WEB_STOCK");
  const char *choice = driver_environment(d, "ZIRAN_WEB_ENGINE");
  if (stock && *stock && preview && !strcmp(preview, "1") &&
      (!choice || strcmp(choice, "build"))) {
    return NULL;
  }
  if (!preview || (strcmp(preview, "1") && strcmp(preview, "prepare")) ||
      !host_absolute(output) || driver_environment(d, "ZIRAN_WEB_ASSETS") ||
      driver_environment(d, "ZIRAN_WEB_PREPARE_PROVIDER") ||
      driver_environment(d, "ZIRAN_WEB_RUNNER")) {
    return NULL;
  }
  ZxProgram *p = &d->runtime->program;
  int engine = 0, document = 0, lookup = 0;
  for (uint32_t i = 0; i < p->function_count; i++) {
    ZxFunction *fn = &p->functions[i];
    if (fn->result == ZX_RESULT_ASYNC) {
      return NULL;
    }
    int absent = web_socket_call(p->strings[fn->name].heap);
    int bytes = 0;
    for (uint32_t j = 0; j < fn->length; j++) {
      int op = fn->code[j].op;
      if (op == ZX_OP_SERVICE || op == ZX_OP_VALUE_SERVICE || op == ZX_OP_AWAIT ||
          (op == ZX_OP_BUILTIN && (fn->code[j].args[1] == ZX_BUILTIN_FIBER_NEW ||
                                   fn->code[j].args[1] == ZX_BUILTIN_AWAITABLE_NEW ||
                                   fn->code[j].args[1] == ZX_BUILTIN_JOB_ENQUEUE))) {
        return NULL;
      }
      /* Without FIBER_NEW, which left above, nothing reaches these two. */
      int idle =
          op == ZX_OP_BUILTIN && (fn->code[j].args[1] == ZX_BUILTIN_FIBER_RESUME ||
                                  fn->code[j].args[1] == ZX_BUILTIN_FIBER_YIELD);
      engine |= op == ZX_OP_BUILTIN && !idle && !browser_builtin(fn->code[j].args[1]);
      absent |=
          op == ZX_OP_NATIVE && web_absent_native(p->strings[fn->code[j].args[1]].heap);
      bytes |= op == ZX_OP_TYPED_MEMORY && fn->code[j].args[1] == ZX_MEMORY_BYTES;
      document |= op == ZX_OP_NATIVE &&
                  zx_html_binding(p->strings[fn->code[j].args[1]].heap) &&
                  !zx_page_question(p, fn->code + j, fn->length - j);
      /* Parsers and URL imports use the document host without loading html.document. */
      document |=
          op == ZX_OP_BUILTIN && (fn->code[j].args[1] == ZX_BUILTIN_DOM_PARSER ||
                                  fn->code[j].args[1] == ZX_BUILTIN_PARSE_HTML_UNSAFE ||
                                  fn->code[j].args[1] == ZX_BUILTIN_DYNAMIC_IMPORT);
      lookup |=
          op == ZX_OP_BUILTIN && (fn->code[j].args[1] == ZX_BUILTIN_QUERY_SELECTOR ||
                                  fn->code[j].args[1] == ZX_BUILTIN_ELEMENT_BY_ID);
    }
    engine |= bytes && !absent;
  }
  /* The full builder reports a page that needs both the engine and a DOM. */
  if (engine && document && p->view < 0) {
    return NULL;
  }
  /* Only a program that uses the elements of the page runs in the browser runner. */
  engine |= !document && !lookup;
  ZxSha256 hash = zx_sha256_begin();
  const char *emcc = driver_environment(d, "EMCC");
  const char *compiler = preview_executable(d, emcc && *emcc ? emcc : "emcc");
  char *home = host_home();
  /* Keep the same default SDK location as emscriptenCompiler() in natives.ts. */
  if (!compiler && (!emcc || !*emcc) && home) {
    compiler =
        preview_executable(d, driver_path(d, home, "emsdk/upstream/emscripten/emcc"));
  }
  /* Separate SDK output directories so an explicit prepare always publishes
     the optimized archive next to the selected compiler. */
  const char *build = driver_environment(d, "BUILD_DIR");
  /* A prepared SDK needs the same provider contract and explicit build
     options, even on a machine where the build tools aren't on PATH. */
  const char *inputs[] = {"preview-v7",
                          d->root,
                          driver_path(d, d->root, build && *build ? build : "build"),
                          services,
                          natives,
                          p->view >= 0 ? "view" : "command",
                          emcc,
                          driver_environment(d, "EMCC_CFLAGS"),
                          driver_environment(d, "EM_CONFIG"),
                          driver_environment(d, "CPATH"),
                          driver_environment(d, "C_INCLUDE_PATH"),
                          driver_environment(d, "ZIRAN_WEB_WAITS"),
                          driver_environment(d, "ZIRAN_WEB_AOT")};
  for (size_t i = 0; i < sizeof inputs / sizeof *inputs; i++) {
    const char *value = inputs[i] ? inputs[i] : "";
    zx_sha256_update(&hash, value, strlen(value) + 1);
  }
  if (engine) {
    zx_sha256_update(&hash, "engine", sizeof "engine");
  }
  if (!engine && web_document_pinch(p)) {
    zx_sha256_update(&hash, "onPinch", sizeof "onPinch");
  }
  if (p->view >= 0) {
    /* Exporting a mounted service changes the browser entry point. */
    ZxModule *root = &p->modules[p->root];
    for (uint32_t i = 0; i < root->export_count; i++) {
      ZxValue name = p->strings[root->exports[i].name];
      zx_sha256_update(&hash, &name.heap->length, sizeof name.heap->length);
      zx_sha256_update(&hash, name.heap->text, name.heap->length * 2);
    }
  }
  char digest[65];
  zx_sha256_finish(hash, digest);
  *pack_key = suffix(d, digest, ".pack");
  /* Locally compiled hosts still track the selected toolchain. */
  const char *tools[] = {preview_executable(d, "node"), compiler,
                         driver_environment(d, "EM_CACHE"), home};
  for (size_t i = 0; i < sizeof tools / sizeof *tools; i++) {
    const char *value = tools[i] ? tools[i] : "";
    zx_sha256_update(&hash, value, strlen(value) + 1);
  }
  free(home);
  zx_sha256_finish(hash, digest);
  *host_key = suffix(d, digest, "");
  zx_sha256_update(&hash, output, strlen(output) + 1);
  zx_sha256_finish(hash, digest);
  return suffix(d, digest, "");
}

/* Each row records the last change to an input or published host artifact.
   Require the end marker so an incomplete record can never validate a host. */
static int preview_rows(FILE *file) {
  char *line = NULL;
  size_t capacity = 0;
  int valid = 0, found = 0;
  ssize_t length;
  while ((length = getline(&line, &capacity, file)) > 0) {
    if (!strcmp(line, "end\n")) {
      valid = found;
      break;
    }
    long long changed, size;
    int offset = 0;
    HostFileInfo st;
    line[length - 1] = 0;
    if (sscanf(line, "%lld %lld %n", &changed, &size, &offset) != 2 ||
        !host_absolute(line + offset) || host_stat(line + offset, 1, &st) ||
        size != (long long)st.size || changed != st.changed_ns) {
      break;
    }
    found = 1;
  }
  free(line);
  return valid;
}

/* Whether RECORD stands for what KEY tells, and its files are unchanged. */
static int preview_current(const char *record, const char *key) {
  FILE *file = host_fopen(record, "r");
  if (!file) {
    return 0;
  }
  char line[66] = {0};
  int valid = fread(line, 1, 65, file) == 65 && line[64] == '\n' &&
              !memcmp(line, key, 64) && preview_rows(file);
  fclose(file);
  return valid;
}

typedef struct {
  ZxValue plan;
  const char *rows, *payload;
  size_t length, size;
} EditorHost;

/* The SDK stores stat records and raw browser artifacts in a single pack.
   Read it directly on first Play, before starting a JS process or creating a
   second copy of the whole host in the user's cache. */
static int read_editor_pack(Driver *d, const char *key, EditorHost *editor) {
  const char *build = driver_environment(d, "BUILD_DIR");
  const char *directory = driver_path(d, d->root, build && *build ? build : "build");
  const char *path = driver_path(d, directory, "ziran-preview.pack");
  if (!package_exists(path)) {
    return 0;
  }
  size_t size;
  size_t length = strlen(key);
  char *pack = driver_read(d, path, &size);
  if (size < length || memcmp(pack, key, length)) {
    return 0;
  }
  if (size < length + 64) {
    zx_error("incomplete preview SDK: %s", path);
  }
  char *body = pack + length + 64;
  size_t bytes = size - length - 64;
  char digest[65];
  ZxSha256 hash = zx_sha256_begin();
  zx_sha256_update(&hash, key, length);
  zx_sha256_update(&hash, body, bytes);
  zx_sha256_finish(hash, digest);
  if (memcmp(pack + length, digest, 64)) {
    zx_error("Preview SDK checksum mismatch: %s", path);
  }
  FILE *file = host_stream_input(body, bytes);
  if (!file) {
    zx_error("cannot read preview SDK: %s", path);
  }
  int valid = preview_rows(file);
  long start = ftell(file);
  fclose(file);
  if (!valid) {
    return 0;
  }
  if (start < 4 || (size_t)start >= bytes) {
    zx_error("invalid preview SDK record: %s", path);
  }
  const char *plan = body + start;
  const char *meta = memchr(plan, '\n', bytes - start);
  if (!meta) {
    zx_error("invalid preview SDK index: %s", path);
  }
  ZxRuntime *r = d->runtime;
  ZxValue index =
      compiler_json_read(r, zx_utf8_bytes(r, plan, meta - plan), "preview SDK");
  editor->plan = package_field(r, index, "artifacts");
  editor->rows = body;
  editor->length = start;
  editor->payload = meta + 1;
  editor->size = pack + size - editor->payload;
  return 1;
}

static void read_preview_rows(Driver *d, const char *shared, EditorHost *editor) {
  /* The key comes first. */
  editor->rows = driver_read(d, shared, &editor->length) + 65;
  editor->length -= 65;
}

/* Publish only finished records. A failed copy must leave no reusable record. */
static void write_preview_record(Driver *d, const char *path, const char *data,
                                 size_t length) {
  char *temporary = suffix(d, path, ".XXXXXX");
  FILE *file = host_temp_file(temporary);
  if (!file) {
    zx_error("cannot create preview record %s", path);
  }
  int written = fwrite(data, 1, length, file) == length;
  if (fclose(file) || !written || host_rename(temporary, path)) {
    host_unlink(temporary);
    zx_error("cannot publish preview record %s", path);
  }
}

static void write_web_image(Driver *d, const char *path) {
  driver_directory(path);
  FILE *out = host_fopen(path, "wb");
  CompilerImage image = d->web_image;
  if (!out || fwrite(image.data, 1, image.length, out) != image.length || fclose(out)) {
    zx_error("cannot write %s", path);
  }
}

static const char *web_file(Driver *d, const char *name) {
  return driver_path(d, d->web_parts, name);
}

/* The folder for what stays of the program. An image from the standard input has no
   project. */
static const char *web_parts(Driver *d) {
  const char *folder = driver_program_parts(d, NULL, "web");
  if (!folder) {
    folder = driver_path(d, driver_sdk_build(d), "parts/web/-");
    driver_directory(driver_path(d, folder, "output"));
  }
  return folder;
}

static const char *web_output(Driver *d, const char *output) {
  char *resolved = host_absolute(output) ? NULL : host_realpath(".");
  const char *path = resolved ? driver_path(d, resolved, output) : output;
  free(resolved);
  return path;
}

static ZxValue web_records(Driver *d, const char *name) {
  const char *path = web_file(d, name);
  ZxValue records = package_exists(path) ? package_json(d->runtime, &d->arena, path)
                                         : zx_object(d->runtime, NULL, NULL, 0);
  if (records.type != ZX_OBJECT) {
    zx_error("invalid web output record: %s", path);
  }
  return records;
}

/* The files that an earlier build wrote beside OUTPUT: only those may be removed or
   replaced. tools/web/site.ts reads and writes the same record. */
static ZxValue web_written(Driver *d, const char *name, const char *output) {
  ZxValue files =
      package_field(d->runtime, web_records(d, name), web_output(d, output));
  if (files.type != ZX_VOID && files.type != ZX_ARRAY) {
    zx_error("invalid web output record: %s", web_file(d, name));
  }
  return files.type == ZX_ARRAY ? files : zx_array(d->runtime, NULL, 0);
}

static void web_record_written(Driver *d, const char *name, const char *output,
                               ZxValue files) {
  ZxRuntime *r = d->runtime;
  ZxValue old = web_records(d, name), records = zx_object(r, NULL, NULL, 0);
  ZxValue outputs = zx_object_keys(r, old);
  for (size_t i = 0; i < outputs.heap->length; i++) {
    ZxValue key = outputs.heap->items[i];
    char *folder =
        source_text(&d->arena, package_string(r, &d->arena, key, "web output"),
                    strlen(package_string(r, &d->arena, key, "web output")));
    host_parent(folder);
    /* Forget outputs whose folder is gone. */
    if (host_exists(folder)) {
      zx_set(r, records, key, zx_get(r, old, key));
    }
  }
  zx_set(r, records, zx_utf8(r, web_output(d, output)), files);
  size_t length;
  char *json =
      zx_to_utf8_bytes(r, compiler_json_write(r, records, "web outputs"), &length);
  write_preview_record(d, web_file(d, name), json, length);
  free(json);
}

#include "web_publish.h"
#include "web_inputs.h"
#include "web/fit.h"
#include "web/stock.h"
#include "web/site.h"

/* A web build whose engine is compiled for the app links the listed functions
 * into it. Their slots and constants must be the finished image's, so they come
 * from that image. A preview changes its image too often and interprets all. */
static int write_compiled_functions(Driver *d, const char *scratch, WebParts *parts,
                                    const WebStock *stock) {
  const char *preview = driver_environment(d, "ZIRAN_WEB_PREVIEW");
  int editing = preview && *preview;
  if (editing && (!stock || strcmp(preview, "1"))) {
    return 0;
  }
  ZxRuntime image = {0};
  zx_load(&image, d->web_image.data, d->web_image.length);
  zx_raise_runtime(d->runtime);
  unsigned char *selected =
      editing ? NULL : driver_compiled_functions(d, &image.program);
  write_web_inputs(d, &image, scratch, parts, stock, selected, editing);
  if (!parts->stock_wasm && driver_environment(d, "ZIRAN_WEB_TYPED")) {
    zx_error("ZIRAN_WEB_TYPED requires a compatible stock engine");
  }
  if (parts->stock_wasm || parts->stock_page) {
    free(selected);
  } else if (selected) {
    const char *directory = driver_path(d, scratch, "compiled");
    driver_directory(driver_path(d, directory, "units.list"));
    compiler_llvm_units(directory, &image.program, d->web_image, 1, NULL, selected, 0);
  }
  compiler_dispose(&image);
  zx_raise_runtime(d->runtime);
  return !editing || parts->stock_wasm || parts->stock_page ||
         (stock && stock->prepare);
}

int driver_web(Driver *d, const char *output) {
  const char *services = driver_web_services(d);
  int extended;
  const char *natives = driver_web_natives(d, &extended);
  const ZxProgram *program = &d->runtime->program;
  int site = program->resource_count &&
             !strcmp(program->resources[program->resource_count - 1].mime,
                     "application/vnd.ziran.site+json");
  const char *runner = driver_environment(d, "ZIRAN_WEB_RUNNER");
  site = site && !(runner && !strcmp(runner, "1"));
  const char *document = driver_environment(d, "ZIRAN_WEB_DOCUMENT");
  const char *typed = driver_environment(d, "ZIRAN_WEB_TYPED");
  if (document && (strcmp(document, "runtime") || (!site && program->view >= 0) ||
                   (runner && !strcmp(runner, "1")) || typed ||
                   driver_environment(d, "ZIRAN_WEB_PREVIEW") ||
                   driver_environment(d, "ZIRAN_WEB_AOT"))) {
    zx_error("ZIRAN_WEB_DOCUMENT=runtime requires a fixed browser document");
  }
  if (typed && (!*typed || site || driver_environment(d, "ZIRAN_WEB_PREVIEW") ||
                driver_environment(d, "ZIRAN_WEB_PREPARE_PROVIDER"))) {
    zx_error("ZIRAN_WEB_TYPED requires a function name and a fixed stock build");
  }
  d->web_parts = web_parts(d);
  const char *host = web_file(d, "preview"), *shared = web_file(d, "preview.from"),
             *record = web_file(d, "preview.output");
  const char *host_key = NULL, *pack_key = NULL;
  const char *key =
      site ? NULL : preview_key(d, output, services, natives, &host_key, &pack_key);
  if (key && !strcmp(driver_environment(d, "ZIRAN_WEB_PREVIEW"), "1") &&
      preview_current(record, key)) {
    write_web_image(d, suffix(d, output, "-web.zx"));
    return 0;
  }
  /* One build at a time for this program. Those whose files are all current, as above,
     need no lock. */
  HostLock *lock = driver_parts_lock(d->web_parts);
  const char *mode = driver_environment(d, "ZIRAN_WEB_PREVIEW");
  int prepare = mode && !strcmp(mode, "prepare");
  EditorHost editor = {0};
  if (key) {
    int current = preview_current(shared, host_key);
    if (prepare && current && package_exists(web_file(d, "preview.optimized"))) {
      host_unlock(lock);
      return 0;
    }
    if (!prepare && (current || read_editor_pack(d, pack_key, &editor))) {
      if (current) {
        read_preview_rows(d, shared, &editor);
      }
      publish_web(d, output, host, &editor, record, key);
      host_unlock(lock);
      return 0;
    }
  }
  const char *scratch = driver_build_scratch(d);
  if (site && web_site(d, output, scratch)) {
    host_unlock(lock);
    driver_remove_build(scratch);
    return 0;
  }
  write_web_image(d, driver_path(d, scratch, "app.zx"));
  WebParts parts;
  int inputs = 0;
  if (!site) {
    /* A view exporting a service also binds the SDK's built-in apps adapter.
       It has no project service directory. */
    int opens = 0;
    for (size_t i = 0; i < d->web_features.heap->length; i++) {
      const ZxHeap *feature = d->web_features.heap->items[i].heap;
      opens |= feature->length == 12 && web_ascii_at(feature, 0, "opens-images");
    }
    int linked = opens || strcmp(services, "{}") != 0 ||
                 (program->view >= 0 && web_stock_mounted(program));
    WebStock stock = {.extended = extended,
                      .opens = opens,
                      .natives = extended || linked ? natives : NULL,
                      .services = linked ? services : NULL,
                      .prepare = driver_environment(d, "ZIRAN_WEB_PREPARE_PROVIDER")};
    stock.directory = web_stock_directory(d, &stock);
    if (stock.prepare && (!stock.directory || (mode && strcmp(mode, "1")))) {
      zx_error("cannot prepare a provider pack for this web build");
    }
    inputs =
        write_compiled_functions(d, scratch, &parts, stock.directory ? &stock : NULL);
  }
  int status = 0;
  if (!inputs || (!parts.stock_wasm && !parts.stock_page)) {
    /* A stock directory explicitly requests an offline build. A toolchain
       override or unsupported host must not silently launch the packager.
       Preparing packs and editor archives still requires the source tools. */
    const char *requested = driver_environment(d, "ZIRAN_WEB_STOCK");
    const char *engine = driver_environment(d, "ZIRAN_WEB_ENGINE");
    if (requested && *requested && !prepare &&
        !driver_environment(d, "ZIRAN_WEB_PREPARE_PROVIDER") &&
        (!engine || strcmp(engine, "build"))) {
      zx_error("incompatible web SDK settings or provider selection; set "
               "ZIRAN_WEB_ENGINE=build for a source build");
    }
    driver_argument(d, "node");
    driver_argument(d, driver_path(d, d->root, "tools/web/publish.mjs"));
    driver_argument(d, inputs ? "--stage-fit" : "--stage");
    driver_argument(d, scratch);
    driver_argument(d, output);
    driver_argument(d, services);
    driver_argument(d, natives);
    driver_argument(d, d->web_parts);
    driver_argument(d, d->project_root ? d->project_root : d->root);
    if (key) {
      driver_argument(d, host_key);
      driver_argument(d, pack_key);
    }
    status = driver_run_status(d);
  }
  if (!status && inputs && !parts.stock_page) {
    web_fit(d, scratch, &parts);
  }
  if (!status && !site && !prepare) {
    if (key && preview_current(shared, host_key)) {
      read_preview_rows(d, shared, &editor);
    }
    publish_web(d, output, editor.rows ? host : scratch, &editor, record, key);
  }
  if (!status && !key) {
    web_remove_results(d);
  }
  host_unlock(lock);
  driver_remove_build(scratch);
  return status;
}

void driver_package_flags(Driver *d, char *flags) {
  char *save;
  for (char *word = strtok_r(flags, " \t\r\n", &save); word;
       word = strtok_r(NULL, " \t\r\n", &save)) {
    driver_argument(d, word);
    /* Keep non-system dependencies discoverable when the linker output runs. */
    if (!d->windows && !strncmp(word, "-L/", 3)) {
      driver_argument(d, "-Xlinker");
      driver_argument(d, "-rpath");
      driver_argument(d, "-Xlinker");
      driver_argument(d, word + 2);
    }
  }
}

/* Header and library folders that Windows providers name in their descriptors. */
void driver_search_paths(Driver *d, Driver *compile, Driver *link) {
  ZxValue lists[] = {d->include_paths, d->library_paths};
  for (size_t i = 0; i < 2; i++) {
    for (size_t k = 0; lists[i].type == ZX_ARRAY && k < lists[i].heap->length; k++) {
      char *bytes = zx_to_utf8(d->runtime, lists[i].heap->items[k]);
      char *path = source_text(&d->arena, bytes, strlen(bytes));
      free(bytes);
      driver_argument(i ? link : compile, i ? "-L" : "-I");
      driver_argument(i ? link : compile, path);
    }
  }
}

static void packages(Driver *d, const char *const *names) {
  Driver pkg = {.root = d->root, .runtime = d->runtime};
  driver_argument(&pkg, "pkg-config");
  driver_argument(&pkg, "--cflags");
  driver_argument(&pkg, "--libs");
  for (size_t i = 0; names[i]; i++) {
    driver_argument(&pkg, names[i]);
  }
  char *text = driver_capture(&pkg), *copy = source_text(&d->arena, text, strlen(text));
  source_free(&pkg.arena);
  free(pkg.args);
  driver_package_flags(d, copy);
}

void driver_ui_core_sources(Driver *d, ZxValue sources) {
  static const char *const ui[] = {"src/zx/ui/host.c",
                                   "src/zx/ui/properties.c",
                                   "src/zx/scene3d_values.c",
                                   "src/zx/ui/tree.c",
                                   "src/zx/ui/input.c",
                                   "src/zx/ui/controls.c",
                                   "src/zx/ui/click.c",
                                   "src/zx/ui/text.c",
                                   "src/zx/ui/pointer.c",
                                   "src/zx/ui/hover.c",
                                   "src/zx/ui/view.c",
                                   "src/zx/ui/pan.c",
                                   "src/zx/ui/scroll_rules.c",
                                   "src/zx/ui/touch.c",
                                   "src/zx/ui/ahead.c",
                                   "src/zx/ui/motion.c",
                                   "src/zx/ui/timers.c",
                                   "src/zx/events.c",
                                   "src/zx/frames.c",
                                   "src/zx/styles.c",
                                   "src/ui/text_input.c",
                                   "src/ui/text_layout.c",
                                   "src/ui/text_field.c",
                                   "src/ui/bidi.c",
                                   "src/ui/masks.c",
                                   "src/ui/select.c",
                                   "src/ui/choice.c",
                                   "src/ui/selection.c",
                                   "src/ui/range.c",
                                   "src/ui/fields.c",
                                   "src/ui/range_values.c",
                                   "src/ui/gauge.c",
                                   "src/ui/labels.c",
                                   "src/ui/scroll.c",
                                   "src/ui/glide.c",
                                   "src/ui/bounds.c",
                                   "src/ui/dialog.c",
                                   "src/ui/popover.c",
                                   "src/ui/tree.c",
                                   "src/ui/pointer.c",
                                   "src/ui/svg.c",
                                   "src/ui/svg_path.c",
                                   "src/ui/scene3d.c",
                                   "src/ui/scene3d_layout.c",
                                   "src/ui/scene3d_geometry.c",
                                   "src/ui/scene3d_math.c",
                                   "src/ui/scene3d_color.c",
                                   "src/ui/layout/box.c",
                                   "src/ui/layout/scene.c",
                                   "src/ui/layout/text.c",
                                   "src/ui/layout/flex.c",
                                   "src/ui/layout/flex_column.c",
                                   "src/ui/layout/grid.c",
                                   "src/ui/layout/scroll.c",
                                   "src/ui/layout/overlays.c",
                                   "src/ui/layout/controls.c",
                                   "src/ui/layout/images.c",
                                   "src/ui/layout/node.c",
                                   "src/ui/layout/transform.c",
                                   "src/accessibility.c",
                                   "src/ui/damage.c",
                                   "src/ui/css/stylesheet.c",
                                   "src/ui/css/computed.c",
                                   "src/ui/css/selectors.c",
                                   "src/ui/css/values.c",
                                   "src/ui/css/numeric.c",
                                   "src/ui/css/syntax.c",
                                   "src/ui/css/logical.c",
                                   "src/ui/css/color.c",
                                   "src/ui/css/effect.c",
                                   "src/ui/css/supports.c",
                                   "src/ui/css/gradient.c",
                                   "src/ui/css/grid.c",
                                   "src/ui/css/grid_values.c",
                                   "src/ui/css/tree_selectors.c",
                                   "src/ui/css/border.c",
                                   "src/ui/css/corner.c",
                                   "src/ui/css/background.c",
                                   "src/ui/css/font.c",
                                   "src/ui/css/outline.c",
                                   "src/ui/css/shadow_values.c",
                                   "src/ui/css/text_decoration.c",
                                   "src/ui/css/declarations.c",
                                   "src/ui/css/typography.c",
                                   "src/ui/css/shadows.c",
                                   "src/ui/css/media.c",
                                   "src/ui/css/motion.c",
                                   "src/ui/css/motion_spec.c",
                                   "src/ui/css/motion_values.c",
                                   NULL};
  for (size_t i = 0; ui[i]; i++) {
    char *path = driver_path(d, d->root, ui[i]);
    if (sources.type == ZX_ARRAY) {
      zx_set(d->runtime, sources, zx_number(sources.heap->length),
             zx_utf8(d->runtime, path));
    } else {
      driver_argument(d, path);
    }
  }
}

static void driver_data_sources(Driver *d, int data) {
  driver_argument(d, driver_path(d, d->root, "src/platform/posix/zx_data.c"));
  if (data) {
    driver_argument(d, driver_path(d, d->root, "src/platform/posix/data.c"));
  } else {
    driver_argument(d, "-DZIRAN_NO_SCALAR_DATA");
  }
}

void driver_ui_sources(Driver *d, int data) {
  driver_ui_core_sources(d, zx_void());
  /* The script-free HTML reader. Published React versions use it without saying so. */
  static const char *const html[] = {"src/ui/html/attributes.c",
                                     "src/ui/html/reflection.c",
                                     "src/ui/html/document.c",
                                     "src/ui/html/storage.c",
                                     "src/ui/html/tokenizer.c",
                                     "src/ui/html/references.c",
                                     NULL};
  for (size_t i = 0; html[i]; i++) {
    driver_argument(d, driver_path(d, d->root, html[i]));
  }
  driver_data_sources(d, data);
}

void driver_ui_libraries(Driver *d, Driver *link) {
  driver_argument(link, "-lsqlite3");
  const char *sqlite = driver_environment(d, "SQLITE_HOME");
  if (!sqlite && driver_environment(d, "HOME")) {
    sqlite = driver_path(d, driver_environment(d, "HOME"), ".local/sqlite3");
  }
  if (sqlite && !access(driver_path(d, sqlite, "lib/libsqlite3.so"), R_OK)) {
    driver_argument(d, "-I");
    driver_argument(d, driver_path(d, sqlite, "include"));
    driver_argument(link, "-L");
    driver_argument(link, driver_path(d, sqlite, "lib"));
    driver_argument(link, suffix(d, "-Wl,-rpath,", driver_path(d, sqlite, "lib")));
  }
}

static const char *native_main(Driver *d) {
  return driver_path(d, d->root, "src/zx/compiled_main.c");
}

/* Where the object of an argument stays, or NULL when it isn't a C source. */
static const char *native_object(Driver *d, const char *argument, const char *scratch,
                                 const char *parts) {
  size_t length = strlen(argument);
  if (length < 3 || *argument == '-' || strcmp(argument + length - 2, ".c")) {
    return NULL;
  }
  /* The entry is compiled for this program alone. */
  return strcmp(argument, native_main(d))
             ? driver_part_object(d, argument, driver_parts_target(d), scratch, parts)
             : driver_path(d, parts, "compiled_main.o");
}

#ifndef _WIN32
static void native_compile(Driver *d, const char *scratch, const char *parts,
                           const char *header) {
  ZxValue arguments = zx_array(d->runtime, NULL, 0);
  ZxValue objects = zx_object(d->runtime, NULL, NULL, 0);
  for (size_t i = 0; i < d->count; i++) {
    ZxValue arg = zx_utf8(d->runtime, d->args[i]);
    const char *object = native_object(d, d->args[i], scratch, parts);
    zx_array_push(d->runtime, arguments, arg);
    if (object) {
      zx_set(d->runtime, objects, arg, zx_utf8(d->runtime, object));
    }
  }
  ZxValue entry = zx_utf8(d->runtime, native_main(d));
  ZxValue fields[] = {arguments, zx_utf8(d->runtime, header),
                      zx_array(d->runtime, &entry, 1), objects};
  size_t length;
  char *json =
      zx_to_utf8_bytes(d->runtime,
                       compiler_json_write(d->runtime, zx_array(d->runtime, fields, 4),
                                           "compiler driver/build.c"),
                       &length);
  const char *plan = driver_path(d, scratch, "native.json");
  FILE *file = host_fopen(plan, "wb");
  if (!file || fwrite(json, 1, length, file) != length || fclose(file)) {
    zx_error("cannot write native build plan %s", plan);
  }
  free(json);
  d->count = 0;
  driver_argument(d, "python3");
  driver_argument(d, driver_path(d, d->root, "tools/compiler-cache.py"));
  driver_argument(d, "--native");
  driver_argument(d, parts);
  driver_argument(d, plan);
  int status = driver_cache_status(d);
  if (status) {
    zx_error("%s exited with status %d", d->args[0], status);
  }
}
#endif

/* The checks of a ZX function mostly go away once it is part of its caller. LLVM counts
   them before that and would keep small functions apart. */
#define LLVM_INLINE_LIMIT "-inline-threshold=1000"

#ifndef _WIN32
static void native_llvm_compile(Driver *d, const char *scratch, const char *parts,
                                const char *object, CompilerImage image, int assembly) {
  /* AArch64 has FRINT instructions. Preserve native LLVM lowering for
   * host builds and use standalone rounding for the other explicit targets. */
  int inline_rounding = assembly && d->assembly_target &&
                        strcmp(d->assembly_target[0], "--target=aarch64-linux-gnu");
  compiler_llvm_units(scratch, &d->runtime->program, image, 0,
                      d->app_root ? d->app_root : "", NULL, inline_rounding);
  const char *clang = driver_environment(d, "ZIRAN_CLANG");
  ZxValue flags[] = {zx_utf8(d->runtime, clang && *clang ? clang : "clang"),
                     zx_utf8(d->runtime, "-O2"),
                     zx_utf8(d->runtime, "-fPIC"),
                     zx_utf8(d->runtime, "-Wno-override-module"),
                     zx_utf8(d->runtime, "-mllvm"),
                     zx_utf8(d->runtime, LLVM_INLINE_LIMIT)};
  ZxValue arguments = zx_array(d->runtime, flags, sizeof flags / sizeof *flags);
  if (assembly && d->assembly_target) {
    for (const char *const *flag = d->assembly_target; *flag; flag++) {
      zx_array_push(d->runtime, arguments, zx_utf8(d->runtime, *flag));
    }
  }
  ZxValue fields[] = {arguments, zx_utf8(d->runtime, scratch),
                      zx_utf8(d->runtime, object)};
  size_t length;
  char *json =
      zx_to_utf8_bytes(d->runtime,
                       compiler_json_write(d->runtime, zx_array(d->runtime, fields, 3),
                                           "compiler native LLVM build"),
                       &length);
  const char *plan = driver_path(d, scratch, "native-llvm.json");
  FILE *file = host_fopen(plan, "wb");
  if (!file || fwrite(json, 1, length, file) != length || fclose(file)) {
    zx_error("cannot write native LLVM build plan %s", plan);
  }
  free(json);
  driver_argument(d, "python3");
  driver_argument(d, driver_path(d, d->root, "tools/compiler-cache.py"));
  driver_argument(d, assembly ? "--llvm-assembly" : "--llvm-units");
  driver_argument(d, driver_path(d, parts, "units"));
  driver_argument(d, plan);
  int status = driver_cache_status(d);
  if (status) {
    zx_error("%s exited with status %d", d->args[0], status);
  }
}
#endif

/* The executable carries the digest of the image it was compiled from. */
static int holds_image(const char *path, CompilerImage image) {
  char digest[65];
  zx_sha256_hex((const char *)image.data, image.length, digest);
  const size_t length = sizeof digest - 1;
  FILE *file = host_fopen(path, "rb");
  if (!file) {
    return 0;
  }
  char block[65536];
  size_t kept = 0, n;
  int found = 0;
  while (!found && (n = fread(block + kept, 1, sizeof block - kept, file))) {
    size_t size = kept + n;
    for (char *at = block; !found && size - (size_t)(at - block) >= length; at++) {
      at = memchr(at, digest[0], size - (size_t)(at - block) - length + 1);
      if (!at) {
        break;
      }
      found = !memcmp(at, digest, length);
    }
    kept = size < length - 1 ? size : length - 1;
    memmove(block, block + size - kept, kept);
  }
  return !fclose(file) && found;
}

void driver_native(Driver *d, const char *target, const char *output,
                   CompilerImage image) {
  d->windows = !strcmp(target, "windows");
#ifdef _WIN32
  if (!strcmp(target, "asm")) {
    zx_error("assembly export requires the Linux LLVM toolchain");
  }
  int native_target = !strcmp(target, "native");
  if (!strcmp(target, "native")) {
    d->windows = 1;
    target = "windows";
  }
#endif
  ZxProgram *p = &d->runtime->program;
  driver_directory(output);
  /* Never a fixed folder: the tools of a stopped build could still write into it. */
  const char *scratch = driver_build_scratch(d);
  /* What stays of the program for the next build, unless it is built elsewhere. */
  const char *parts = strcmp(target, "asm")
                          ? driver_program_parts(d, output, driver_parts_target(d))
                          : NULL;
  /* Not the scratch folder itself, whose lock this process holds. */
  parts = parts ? parts : driver_path(d, scratch, "parts");
  const char *object = driver_path(d, scratch, "app.o");
  const char *details = d->windows ? driver_windows_details(d, output, scratch) : NULL;
#ifndef _WIN32
  if (!strcmp(target, "asm")) {
    native_llvm_compile(d, scratch, parts, output, image, 1);
    return;
  }
  if (!d->windows) {
#ifdef ZIRAN_GPU
    if (d->gpu) {
      x86_native(d->gpu, p, image, d->app_root ? d->app_root : "", object, NULL);
    } else
#endif
      native_llvm_compile(d, scratch, parts, object, image, 0);
  } else
#endif
  {
    const char *source = driver_path(d, scratch, "app.ll");
    FILE *out = zx_open_output(NULL, source);
    compiler_llvm(out, p, image, 0, d->app_root ? d->app_root : "", NULL, NULL);
    zx_finish_output(out);
#ifdef _WIN32
    driver_argument(
        d, driver_windows_tool(d, "ZIRAN_CLANG", "llvm/bin/clang.exe", "clang"));
#else
    const char *clang = driver_environment(d, "ZIRAN_CLANG");
    driver_argument(d, clang && *clang ? clang : "clang");
#endif
    if (d->windows) {
      driver_argument(d, "--target=x86_64-w64-windows-gnu");
    }
    driver_argument(d, "-Wno-override-module");
    driver_argument(d, "-O2");
    driver_argument(d, "-mllvm");
    driver_argument(d, LLVM_INLINE_LIMIT);
    driver_argument(d, "-c");
    driver_argument(d, source);
    driver_argument(d, "-o");
    driver_argument(d, object);
    driver_run(d);
  }
#ifdef _WIN32
  const char *cc = driver_environment(d, native_target ? "CC" : "ZIRAN_WINDOWS_CC");
  if (!cc || !*cc) {
    cc = driver_windows_tool(d, "CC", "w64devkit/bin/gcc.exe", "gcc.exe");
  }
  driver_argument(d, cc);
#else
  const char *cc =
      d->windows ? driver_environment(d, "ZIRAN_WINDOWS_CC") : driver_app_cc(d);
  driver_argument(d, cc && *cc ? cc : "x86_64-w64-mingw32-gcc");
#endif
  if (d->windows) {
#ifdef _WIN32
    /* MinGW packages on Linux come with static libraries for one C runtime only. */
    driver_argument(d, "-mcrtdll=ucrt");
#endif
    driver_argument(d, "-DWIN32_LEAN_AND_MEAN");
    driver_windows_headers(d);
  }
  static const char *const flags[] = {"-std=gnu11",     "-O2", "-Wall", "-Wextra",
                                      "-DZIRAN_NATIVE", NULL};
  for (size_t i = 0; flags[i]; i++) {
    driver_argument(d, flags[i]);
  }
  const char *counts = driver_environment(d, "ZIRAN_NATIVE_COUNTS");
  if (counts) {
    if (driver_environment(d, "ZIRAN_NATIVE_PROFILE")) {
      zx_error("ZIRAN_NATIVE_COUNTS and ZIRAN_NATIVE_PROFILE cannot be combined");
    }
    if (strcmp(counts, "1")) {
      zx_error("ZIRAN_NATIVE_COUNTS must be 1 when set");
    }
    if (d->gpu) {
      zx_error("ZIRAN_NATIVE_COUNTS counts compiled functions alone, and --gpu leaves "
               "some interpreted");
    }
    driver_argument(d, "-DZIRAN_NATIVE_COUNTS");
  }
  driver_argument(d, "-I");
  driver_argument(d, driver_path(d, d->root, "src"));
  driver_argument(d, object);
  if (details) {
    driver_argument(d, details);
  }
  if (p->view >= 0) {
    driver_argument(d, "-DZIRAN_APP_UI");
  }
  driver_argument(d, driver_path(d, d->root, "src/zx/compiled.c"));
  driver_argument(d, driver_path(d, d->root, "src/zx/compiled_main.c"));
  static const char *const core[] = {"src/zx/value.c",     "src/zx/native.c",
                                     "src/zx/protect.c",   "src/zx/frontend.c",
                                     "src/zx/number.c",    "src/zx/load.c",
                                     "src/zx/resources.c", "src/zx/verified.c",
                                     "src/zx/execute.c",   "src/zx/apps.c",
                                     "src/zx/async.c",     "src/zx/fiber.c",
                                     "src/zx/context.c",   NULL};
  for (size_t i = 0; core[i]; i++) {
    driver_argument(d, driver_path(d, d->root, core[i]));
  }
  if (driver_patterns(d)) {
    driver_argument(d, driver_path(d, d->root, "src/zx/pattern.c"));
    driver_argument(d, driver_path(d, d->root, "src/pcre2.c"));
  } else {
    driver_argument(d, driver_path(d, d->root, "src/zx/pattern_missing.c"));
  }
  driver_argument(d, driver_path(d, d->root,
                                 d->windows ? "src/platform/windows/host.c"
                                            : "src/platform/posix/host.c"));
  const char *services = driver_path(d, scratch, "services.h");
  size_t before_services = d->count;
  int ui_service = driver_services(d, target, services, 1);
  /* Services and native modules can use the data store without the program
     reading or writing data itself. */
  int scalar_data = driver_scalar_data(p);
  int data = !d->windows || d->count != before_services || scalar_data;
  /* A selected JSON native provider may already supply the shared host codec.
     Otherwise the executable host links the SDK module, outside libzx.a. */
  int json_host = 0;
  for (size_t i = 0; i < d->count; i++) {
    const char *source = d->args[i];
    size_t length = strlen(source);
    const char suffix[] = "/json/host.c";
    if (length >= sizeof suffix - 1 &&
        !strcmp(source + length - (sizeof suffix - 1), suffix)) {
      json_host = 1;
    }
  }
  if (!json_host) {
    driver_argument(d, driver_path(d, d->root, "modules/json/host.c"));
  }
  int ui_host = p->view >= 0 || ui_service || driver_native_ui_host(d, target);
  if (ui_host) {
    driver_argument(d, "-DZIRAN_UI_HOST");
    driver_ui_sources(d, data);
  } else if (scalar_data) {
    driver_data_sources(d, 1);
  }
  if (scalar_data) {
    driver_argument(d, "-DZIRAN_APP_DATA");
  }
  if (p->view >= 0 || ui_service) {
    unsigned features = compiler_ui_features(p);
    if (d->windows) {
      static const char *const windows_ui[] = {"src/platform/windows/window.c",
                                               "src/platform/windows/clipboard.c",
                                               "src/platform/windows/gpu.c",
                                               "src/platform/windows/gpu_view.c",
                                               "src/platform/windows/fonts.c",
                                               "src/platform/windows/gpu_text.c",
                                               "src/platform/windows/gpu_capture.c",
                                               "src/platform/windows/images.c",
                                               "src/platform/gpu/scene.c",
                                               "src/platform/gpu/pace.c",
                                               "src/platform/gpu/renderer.c",
                                               "src/platform/gpu/three_snapshot.c",
                                               "src/runtime/threading.c",
                                               NULL};
      for (size_t i = 0; windows_ui[i]; i++) {
        /* A service such as timed clipboard can also need a UI source
           in a console executable. Link each shared implementation once. */
        const char *path = driver_path(d, d->root, windows_ui[i]);
        size_t j = 0;
        while (j < d->count && strcmp(d->args[j], path)) {
          j++;
        }
        if (j == d->count) {
          driver_argument(d, path);
        }
      }
      if (features & (COMPILER_UI_AVIF | COMPILER_UI_3D)) {
        zx_error("the Windows target does not yet provide the AVIF or 3D UI "
                 "providers");
      }
      driver_windows_libraries(d, data);
    } else {
      const char *mascot = driver_path(d, d->root, "src/platform/x11/capybara.png");
      if (strpbrk(mascot, "\"\\\r\n")) {
        zx_error("unsupported character in SDK icon path");
      }
      driver_argument(d, suffix(d, "-DZIRAN_MASCOT=\"", suffix(d, mascot, "\"")));
      static const char *const x11[] = {"src/platform/x11/text.c",
                                        "src/platform/x11/text_field.c",
                                        "src/platform/x11/platform.c",
                                        "src/platform/x11/clipboard.c",
                                        "src/platform/x11/access.c",
                                        "src/platform/x11/gpu.c",
                                        "src/platform/x11/gpu_view.c",
                                        "src/platform/x11/gpu_capture.c",
                                        "src/platform/x11/gpu_text.c",
                                        "src/platform/gpu/scene.c",
                                        "src/platform/gpu/pace.c",
                                        "src/platform/gpu/renderer.c",
                                        "src/platform/gpu/three_snapshot.c",
                                        "src/runtime/threading.c",
                                        NULL};
      for (size_t i = 0; x11[i]; i++) {
        driver_argument(d, driver_path(d, d->root, x11[i]));
      }
      static const char *const required[] = {"xft",        "xrender",  "xrandr",
                                             "pangocairo", "cairo",    "egl",
                                             "glesv2",     "gtk+-3.0", NULL};
      packages(d, required);
      if (features & COMPILER_UI_SVG) {
        driver_argument(d, "-DZIRAN_APP_SVG");
        driver_argument(d, driver_path(d, d->root, "modules/graphics/cairo_x11.c"));
      }
      if (features & COMPILER_UI_3D) {
        driver_argument(d, "-DZIRAN_APP_3D");
        driver_argument(d, driver_path(d, d->root, "modules/three/renderer.c"));
        driver_argument(d, driver_path(d, d->root, "modules/three/x11.c"));
        driver_argument(d, driver_path(d, d->root, "modules/three/surface.c"));
      }
      if (features & COMPILER_UI_IMAGES) {
        driver_argument(d, "-DZIRAN_APP_IMAGES");
        driver_argument(d, driver_path(d, d->root, "src/platform/x11/images.c"));
        driver_argument(d, driver_path(d, d->root, "src/platform/gpu/pictures.c"));
        static const char *const codecs[] = {"libpng", "libwebp", "gdk-pixbuf-2.0",
                                             NULL};
        packages(d, codecs);
      }
      if (features & COMPILER_UI_AVIF) {
        driver_argument(d, "-DZIRAN_APP_AVIF");
        /* The explicit decoder provider already links its own copy. */
        if (!compiler_uses_native(p, "avif.decode")) {
          driver_argument(d, driver_path(d, d->root, "modules/avif/decode.c"));
        }
        driver_argument(d, driver_path(d, d->root, "modules/avif/x11.c"));
        static const char *const avif[] = {"libavif", NULL};
        packages(d, avif);
      }
      driver_argument(d, "-lX11");
      driver_argument(d, "-lfontconfig");
      driver_argument(d, "-lpthread");
    }
  }
  if ((ui_host || scalar_data) && !d->windows) {
    driver_ui_libraries(d, d);
  }
  driver_search_paths(d, d, d);
  if (d->windows) {
    if ((ui_host || scalar_data) && data && p->view < 0 && !ui_service) {
      driver_windows_store(d);
    }
    driver_argument(d, "-lbcrypt");
    ZxValue libraries = d->windows_libraries;
    for (size_t i = 0; libraries.type == ZX_ARRAY && i < libraries.heap->length; i++) {
      const char *name = zx_to_utf8(d->runtime, libraries.heap->items[i]);
      driver_argument(d, suffix(d, "-l", name));
    }
    libraries = d->link_flags;
    for (size_t i = 0; libraries.type == ZX_ARRAY && i < libraries.heap->length; i++) {
      char *flag = zx_to_utf8(d->runtime, libraries.heap->items[i]);
      driver_argument(d, source_text(&d->arena, flag, strlen(flag)));
      free(flag);
    }
    /* Without a provider's libraries nothing needs the toolchain's own DLLs. */
    if (d->windows_libraries.type != ZX_ARRAY && d->library_paths.type != ZX_ARRAY) {
      driver_argument(d, "-static");
    }
    /* Windows gives a program 1 MB of stack unless its file asks for more. */
    driver_argument(d, "-Wl,--stack,8388608");
    /* Only some MinGW compilers add this library themselves. */
    driver_argument(d, "-lwinpthread");
    if (d->windowed || p->view >= 0 || ui_service) {
      driver_argument(d, "-mwindows");
    }
  }
  driver_argument(d, "-lm");
  driver_argument(d, "-o");
  const char *executable = driver_path(d, scratch, d->windows ? "app.exe" : "app");
  driver_argument(d, executable);
#ifdef _WIN32
  const char **objects = source_alloc(&d->arena, d->count * sizeof *objects);
  for (size_t i = 0; i < d->count; i++) {
    objects[i] = native_object(d, d->args[i], scratch, parts);
  }
  driver_directory(driver_path(d, parts, "services.h"));
  const WindowsBuild build = {.arguments = (const char *const *)d->args,
                              .count = d->count,
                              .header = services,
                              .header_source = native_main(d),
                              .objects = objects,
                              .kept_header = driver_path(d, parts, "services.h"),
                              .scratch = scratch};
  windows_objects_build(&build);
  d->count = 0;
#else
  native_compile(d, scratch, parts, services);
#endif
  if (d->windows) {
    char *directory = source_text(&d->arena, output, strlen(output));
    host_parent(directory);
    driver_windows_dlls(d, executable, directory);
  }
  /* Link in the build folder, then publish through the UTF-8 host interface.
   * External linkers need not understand the destination's path encoding,
   * and a failed link must leave the previous executable intact. */
  char *temporary = suffix(d, output, ".XXXXXX");
  FILE *published = host_temp_file(temporary);
  if (!published) {
    zx_error("cannot create executable %s", output);
  }
  int closed = fclose(published);
  if (closed || host_copy(executable, temporary, 1)) {
    host_unlink(temporary);
    zx_error("cannot publish executable %s", output);
  }
  if (!holds_image(temporary, image)) {
    host_unlink(temporary);
    zx_error("the linked executable for %s belongs to another program", output);
  }
  if (host_rename(temporary, output)) {
    host_unlink(temporary);
    zx_error("cannot publish executable %s", output);
  }
  driver_remove_build(scratch);
}
