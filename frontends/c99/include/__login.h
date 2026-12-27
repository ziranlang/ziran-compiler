#ifndef ZIRAN_C99_LOGIN_H
#define ZIRAN_C99_LOGIN_H
#include <pwd.h>

static inline char *getlogin(void) {
  struct passwd *user = getpwuid(getuid());
  return user ? user->pw_name : NULL;
}

static inline int getlogin_r(char *out, size_t capacity) {
  int saved = errno;
  char *name = getlogin();
  int error = name ? 0 : errno;
  if (name) {
    size_t size = strlen(name) + 1;
    if (size > capacity) {
      error = ERANGE;
    } else {
      memcpy(out, name, size);
    }
  }
  errno = saved;
  return error;
}
#endif
