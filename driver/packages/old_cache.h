#ifndef ZIRAN_COMPILER_OLD_CACHE_H
#define ZIRAN_COMPILER_OLD_CACHE_H

#include "packages.h"

/* Remove what an older Ziran kept for the project in ROOT. */
void old_cache_remove_project(Arena *arena, const char *root);
/* Remove what older versions kept for all projects and no longer use. */
void old_cache_clean(Arena *arena);

#endif
