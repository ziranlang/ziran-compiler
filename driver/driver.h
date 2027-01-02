#ifndef ZIRAN_DRIVER_H
#define ZIRAN_DRIVER_H
#include "../../zx/image.h"
#include "../core/source.h"
#include "../../platform/files.h"

typedef struct {
  ZxValue operations;
  int always;
} WebWaits;

typedef struct {
  Arena arena;
  ZxRuntime *runtime;
  const char *root, *sdk_lock;
  /* The entry, and its folder; native builds tell the assets service about it. */
  const char *entry, *app_root;
  const char *project_root;
  /* What the web build of this program keeps for the next one. */
  const char *web_parts;
  struct NativeDescriptor *native_descriptors;
  CompilerImage web_image;
  ZxValue web_service_modules;
  ZxValue web_files;
  WebWaits document_waits, executor_waits;
  int web_window_adapter;
  /* What the linked modules ask of the web build in native.json. */
  ZxValue web_features, web_engine;
  /* NDK system libraries an Android build links, as "name\tmodule" texts. */
  ZxValue android_libraries;
  ZxValue windows_libraries;
  /* Header and library folders of prebuilt C libraries and extra executable
     link flags, from Windows providers. */
  ZxValue include_paths, library_paths, link_flags;
  /* Open when the build was asked to use a GPU, NULL otherwise. */
  struct GpuDevice *gpu;
  const char *const *assembly_target; /* Null-terminated Clang target flags. */
  int windows;
  /* A Windows provider opens its own window: link for the GUI subsystem. */
  int windowed;
  char **args;
  size_t count, capacity;
} Driver;

const char *driver_environment(Driver *, const char *);
/* The C compiler for this computer: CC, or else the one that built these tools. */
const char *driver_cc(Driver *);
/* The C compiler for a finished native application: CC, or else cc. TCC does not
 * optimize, so tools that TCC built take Clang, which such an application needs anyway.
 */
const char *driver_app_cc(Driver *);
void driver_argument(Driver *, const char *);
int driver_run_status(Driver *);
void driver_run(Driver *);
char *driver_capture(Driver *);
char *driver_path(Driver *, const char *, const char *);
char *driver_read(Driver *, const char *, size_t *);
void driver_directory(const char *);
CompilerImage compiler_assembly_image(ZxRuntime *, const char *, const char *,
                                      SourceOverlay *, const char **, size_t, ZxValue);
CompilerImage driver_encode_zx01(Driver *);
const char *driver_project(Driver *, const char *);
char *driver_build_scratch(Driver *);
void driver_remove_build(const char *);
void driver_write_image(const ZxProgram *, const char *);

typedef struct {
  const char *file;
  const void *data;
  size_t length;
} DriverOutput;

void driver_publish(const DriverOutput *, size_t count);
void driver_publish_image(const char *, CompilerImage);
void driver_aot(Driver *, const char *output, CompilerImage);
void driver_package_host(Driver *, const char *input, const char *output,
                         CompilerImage);
void driver_native(Driver *, const char *target, const char *output, CompilerImage);
const char *driver_app_id(Driver *);
int driver_services(Driver *, const char *, const char *, int);
/* Whether a path names a C source file. */
int driver_c_source(const char *path);
char *driver_web_services(Driver *);
char *driver_web_natives(Driver *, int *);
void driver_web_files(Driver *, const char *directory, const char *name,
                      ZxValue provider);
char *driver_locked_host(Driver *d, ZxValue lock, const char *name, const char *kind,
                         const char **identity);
unsigned char *driver_compiled_functions(Driver *, const ZxProgram *);
int driver_has_natives(Driver *);
int driver_native_ui_host(Driver *, const char *target);
int driver_uses_web_engine(Driver *);
void driver_native_services(Driver *, ZxValue names);
void driver_system_libraries(Driver *, const char *target, ZxValue provider,
                             const char *name, const char *manifest);
void driver_link_options(Driver *, const char *target, ZxValue provider,
                         const char *directory, const char *manifest);
void driver_search_paths(Driver *, Driver *compile, Driver *link);
typedef struct HostProviders HostProviders;
void driver_natives(Driver *, const char *target, FILE *header, ZxValue initializers,
                    ZxValue packages, FILE *sources, int append_sources,
                    ZxValue collected, ZxValue includes, ZxValue required,
                    HostProviders *);
void driver_inspect(Driver *, const ZxImageLayout *, const unsigned char *, int);
void driver_inspect_html(const char *, size_t);
void driver_publish_typed_image(Driver *, const char *output, CompilerImage);
#endif
