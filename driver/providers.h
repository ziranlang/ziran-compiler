#ifndef ZIRAN_COMPILER_PROVIDERS_H
#define ZIRAN_COMPILER_PROVIDERS_H
#include "driver.h"

typedef struct {
  const char *name, *entry, *directory, *identity;
  ZxValue sources, packages, dependencies;
  int string_service, native, ui, html;
} HostProvider;

struct HostProviders {
  HostProvider *items;
  ZxValue external_services;
  size_t count, capacity;
  int html; /* A provider calls the HTML document from its own C code. */
};

void driver_add_provider(HostProviders *, HostProvider);
int driver_standalone(Driver *);
int driver_runner_current(const char *root, const char *build);
int driver_host_providers(Driver *, HostProviders *);
int driver_builtin_provider(uint32_t);
int driver_scalar_data(const ZxProgram *);
/* Whether the program matches text patterns, or can open another image that does. */
int driver_patterns(Driver *);
/* Whether the program uses the HTML document, which runs from zx-html.so. */
int driver_uses_html(const ZxProgram *);
const char *driver_windows_clipboard_source(const char *initializer);
void driver_ui_core_sources(Driver *, ZxValue sources);
/* Sources of the shared UI; without DATA, the program links no SQLite store. */
void driver_ui_sources(Driver *, int data);
void driver_ui_libraries(Driver *compile, Driver *link);
int driver_web(Driver *, const char *output);
void driver_package_flags(Driver *, char *);
#if defined(__linux__) && !defined(__ANDROID__)
/* Also gives the SHA-256 of the image in hexadecimal. */
int driver_snapshot(const char *, CompilerImage *, char digest[65]);
#endif
_Noreturn void driver_run_image(Driver *, const char *, CompilerImage, int, char[65],
                                char **, HostLock *);

#endif
