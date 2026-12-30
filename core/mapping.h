#ifndef ZIRAN_SOURCE_MAPPING_H
#define ZIRAN_SOURCE_MAPPING_H
#include "source.h"

/* Mappings have arena lifetime. Keys are stable identifiers compared by address. */
const char *source_mapping(Arena *, const char *key);
void source_keep_mapping(Arena *, const char *key, const char *bytes, size_t length,
                         void (*release)(const char *, size_t));
#endif
