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
  /* Where the object of each C source among the arguments stays, and that header. */
  const char *const *objects;
  const char *kept_header;
  /* The folder of this build. */
  const char *scratch;
} WindowsBuild;

/* Make the same call, but compile only the sources whose object isn't there already. */
void windows_objects_build(const WindowsBuild *);
#endif
