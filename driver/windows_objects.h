#ifndef ZIRAN_WINDOWS_OBJECTS_H
#define ZIRAN_WINDOWS_OBJECTS_H
#include <stddef.h>

typedef struct {
  /* The GCC call that compiles all C sources and links the program. */
  const char *const *arguments;
  size_t count;
  /* The header that this build may pass with -include, and the only source that needs
     it, or NULL for all. */
  const char *header, *header_source;
  /* Where the objects stay, and the folder of this build. */
  const char *cache, *scratch;
} WindowsBuild;

/* Make the same call, but compile only the sources whose object isn't in the cache. */
void windows_objects_build(const WindowsBuild *);
#endif
