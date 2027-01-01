#ifndef ZIRAN_DRIVER_PARTS_H
#define ZIRAN_DRIVER_PARTS_H
#include "driver.h"

/* What a build keeps for the next one.
 *
 * Every module has one build folder. In it, parts/TARGET holds the compiled parts of
 * the module under fixed names, so a new one replaces the old one. A note beside each
 * part, NAME.from, tells what it was made from. tools/compiler-cache.py writes the same
 * notes. */

/* The build folder of the SDK, and whether PATH lies in the SDK. */
const char *driver_sdk_build(Driver *);
int driver_in_sdk(const Driver *, const char *path);
/* The name of the folder for native parts: linux or windows. */
const char *driver_parts_target(const Driver *);
/* The folder for the parts of the module that owns PATH, made when it is missing. NULL
 * for a file that belongs to no module. */
const char *driver_parts(Driver *, const char *path, const char *target);
/* The folder for the parts of the program itself, or NULL when OUTPUT lies outside the
 * build folder of the project: then nothing of the program stays. Without OUTPUT it is
 * NULL only for a program from the standard input. */
const char *driver_program_parts(Driver *, const char *output, const char *target);
#if defined(__linux__) && !defined(__ANDROID__) && !defined(ZX_PORTABLE)
/* The place for what launches of a source or image find out: files with this name and
 * another ending (see zx_kept_place). NULL when INPUT belongs to no module. */
const char *driver_run_place(Driver *, const char *input);
#endif
/* The object file for a C source. Those generated in SCRATCH go to folder PROGRAM. */
const char *driver_part_object(Driver *, const char *source, const char *target,
                               const char *scratch, const char *program);
/* Print the folder of the program, then the object file for each line of SOURCES. */
void driver_list_parts(Driver *, const char *target, FILE *sources);

/* One build at a time changes a folder. */
HostLock *driver_parts_lock(const char *directory);
/* The note beside PATH. */
const char *driver_part_note(Driver *, const char *path);
/* Whether PATH is there and NOTE says that it was made from what KEY stands for. */
int driver_part_current(Driver *, const char *path, const char *note, const char *key);
/* Put the finished file STAGED in the place of PATH and write its note. */
void driver_part_replace(Driver *, const char *staged, const char *path,
                         const char *note, const char *key);
/* Write the note for a file that is already in its place. */
void driver_part_record(Driver *, const char *path, const char *note, const char *key);
#endif
