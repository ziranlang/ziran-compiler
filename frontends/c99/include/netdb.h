#ifndef ZIRAN_NETDB_H
#define ZIRAN_NETDB_H
#define HOST_NOT_FOUND 1
#define TRY_AGAIN 2
#define NO_RECOVERY 3
#define NO_DATA 4
int __c_host_error;

static inline int *__get_h_errno(void) {
  return &__c_host_error;
}

#define h_errno (*__get_h_errno())

#define NETDB_INTERNAL (-1)
#define NETDB_SUCCESS 0
#define EAI_ADDRFAMILY 1
#define EAI_AGAIN 2
#define EAI_BADFLAGS 3
#define EAI_FAIL 4
#define EAI_FAMILY 5
#define EAI_MEMORY 6
#define EAI_NODATA 7
#define EAI_NONAME 8
#define EAI_SERVICE 9
#define EAI_SOCKTYPE 10
#define EAI_SYSTEM 11
#define EAI_BADHINTS 12
#define EAI_PROTOCOL 13
#define EAI_OVERFLOW 14
#define EAI_MAX 15

static inline const char *gai_strerror(int code) {
  static const char *const messages[] = {"Success",
                                         "Address family for hostname not supported",
                                         "Temporary failure in name resolution",
                                         "Invalid value for ai_flags",
                                         "Non-recoverable failure in name resolution",
                                         "ai_family not supported",
                                         "Memory allocation failure",
                                         "No address associated with hostname",
                                         "hostname nor servname provided, or not known",
                                         "servname not supported for ai_socktype",
                                         "ai_socktype not supported",
                                         "System error returned in errno",
                                         "Invalid value for hints",
                                         "Resolved protocol is unknown",
                                         "Argument buffer overflow"};
  return code >= 0 && code < EAI_MAX ? messages[code] : "Unknown error";
}

static inline const char *hstrerror(int code) {
  static const char *const messages[] = {
      "Resolver Error 0 (no error)", "Unknown host", "Host name lookup failure",
      "Unknown server error", "No address associated with name"};
  if (code < 0) {
    return "Resolver internal error";
  }
  return code <= NO_DATA ? messages[code] : "Unknown resolver error";
}

#include <sys/socket.h>
#include <arpa/inet.h>
#include <stdlib.h>

/* Android's netdb.h specifies that both databases are empty, even on a
 * host with /etc/networks and /etc/protocols. Neither error slot changes. */
struct netent {
  char *n_name, **n_aliases;
  int n_addrtype;
  uint32_t n_net;
};

struct protoent {
  char *p_name, **p_aliases;
  int p_proto;
};

static inline struct netent *getnetbyname(const char *name) {
  (void)name;
  return NULL;
}

static inline struct netent *getnetbyaddr(uint32_t net, int type) {
  (void)net;
  (void)type;
  return NULL;
}

static inline struct netent *getnetent(void) {
  return NULL;
}

static inline void setnetent(int stay_open) {
  (void)stay_open;
}

static inline void endnetent(void) {
}

static inline struct protoent *getprotobyname(const char *name) {
  (void)name;
  return NULL;
}

static inline struct protoent *getprotobynumber(int proto) {
  (void)proto;
  return NULL;
}

static inline struct protoent *getprotoent(void) {
  return NULL;
}

static inline void setprotoent(int stay_open) {
  (void)stay_open;
}

static inline void endprotoent(void) {
}

struct addrinfo {
  int ai_flags, ai_family, ai_socktype, ai_protocol;
  socklen_t ai_addrlen;
  char *ai_canonname;
  struct sockaddr *ai_addr;
  struct addrinfo *ai_next;
};

#define AI_PASSIVE 1
#define AI_CANONNAME 2
#define AI_NUMERICHOST 4
#define AI_NUMERICSERV 8
#define AI_ALL 256
#define AI_ADDRCONFIG 1024
#define AI_V4MAPPED 2048
#define AI_MASK                                                                        \
  (AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_NUMERICSERV | AI_ADDRCONFIG)
#define NI_MAXHOST 1025
#define NI_MAXSERV 32
#define NI_NOFQDN 1
#define NI_NUMERICHOST 2
#define NI_NAMEREQD 4
#define NI_NUMERICSERV 8
#define NI_DGRAM 16
#define NI_WITHSCOPEID 32

#include <__services.h>
#include <__numeric_address.h>
#include <__hostent.h>
#include <__hostfile.h>

#include <stdio.h>

static inline void herror(const char *message) {
  int code = h_errno;
  if (message && *message) {
    fputs(message, stderr);
    fputs(": ", stderr);
  }
  fputs(hstrerror(code), stderr);
  fputc('\n', stderr);
}
#endif
