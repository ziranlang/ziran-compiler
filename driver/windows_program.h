#ifndef ZIRAN_WINDOWS_PROGRAM_H
#define ZIRAN_WINDOWS_PROGRAM_H
#include "driver.h"

/* Let GCC on Windows find the headers in src/zx, which link to other folders. */
void driver_windows_headers(Driver *);
/* Link a program that has a window; DATA adds the SQLite store. */
void driver_windows_libraries(Driver *, int data);
/* Put the DLLs that PROGRAM imports, and that Windows doesn't bring along, into
   DIRECTORY with their licences. */
void driver_windows_dlls(Driver *, const char *program, const char *directory);
#endif
