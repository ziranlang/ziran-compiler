#ifndef ZIRAN_WINDOWS_DETAILS_H
#define ZIRAN_WINDOWS_DETAILS_H
#include "driver.h"

/* The icon, version and publisher that ziran.toml gives PROGRAM, as an object file
   in SCRATCH to link. NULL when the project names none of them. */
const char *driver_windows_details(Driver *, const char *program, const char *scratch);
#endif
