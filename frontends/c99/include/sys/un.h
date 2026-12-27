#ifndef ZIRAN_C99_SYS_UN_H
#define ZIRAN_C99_SYS_UN_H
#include <sys/socket.h>

struct sockaddr_un {
  sa_family_t sun_family;
  char sun_path[108];
};
#endif
