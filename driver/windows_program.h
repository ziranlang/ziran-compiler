#ifndef ZIRAN_WINDOWS_PROGRAM_H
#define ZIRAN_WINDOWS_PROGRAM_H
#include "driver.h"

/* Let GCC on Windows find the headers in src/zx, which link to other folders. */
void driver_windows_headers(Driver *);
#ifdef _WIN32
/* VARIABLE when it is set, else TOOL in the folder tests/windows/toolchain.py
   fills when it is there, else FALLBACK, which Windows looks for on PATH. */
const char *driver_windows_tool(Driver *, const char *variable, const char *tool,
                                const char *fallback);
#endif
/* Whether the project's [app] renderer is "cpu": its windows then start drawing on
   the CPU. "gpu", the default, draws through ANGLE. */
int driver_windows_cpu(Driver *);
/* Link a program that has a window; DATA adds the SQLite store. */
void driver_windows_libraries(Driver *, int data);
/* Link only the SQLite store, for a program whose native module draws its window. */
void driver_windows_store(Driver *);

/* Links a package that a provider names, from the libraries in the build folder. */
void driver_windows_package(Driver *, const char *package);
/* Put the DLLs that PROGRAM imports, and that Windows doesn't bring along, into
   DIRECTORY with their licences. */
void driver_windows_dlls(Driver *, const char *program, const char *directory);
#endif
