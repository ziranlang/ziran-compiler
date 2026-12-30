#ifndef ZIRAN_DRIVER_C_PROGRAM_H
#define ZIRAN_DRIVER_C_PROGRAM_H
#include "driver.h"

/* Runs `ziran cc`. ARGV holds the whole command line, ROOT is Ziran's folder, and the
 * result is the exit code. */
int driver_c_program(int argc, char **argv, const char *root);
#endif
