#ifndef ZIRAN_C99_RESOLVER_STATE_H
#define ZIRAN_C99_RESOLVER_STATE_H
#include <arpa/inet.h>
#include <netinet/in.h>

#define RES_INIT 0x00000001UL
#define RES_RECURSE 0x00000040UL
#define RES_DEFNAMES 0x00000080UL
#define RES_DNSRCH 0x00000200UL
#define RES_USE_DNSSEC 0x00200000UL
#define RES_NO_NIBBLE2 0x80000000UL
#define RES_DEFAULT (RES_RECURSE | RES_DEFNAMES | RES_DNSRCH | RES_NO_NIBBLE2)

/* The offline encoder uses the resolver configuration prefix. No sockets
 * or Android network handles are attached to these image-local states. */
struct __res_state {
  unsigned netid;
  int retrans, retry;
  unsigned long options;
  int nscount;
  struct sockaddr_in nsaddr_list[1];
};
typedef struct __res_state *res_state;
struct __res_state __c_res_global, __c_res_thread;

static inline res_state __res_get_state(void) {
  return &__c_res_thread;
}

static inline int __res_ninit(res_state state) {
  memset(state, 0, sizeof *state);
  state->retrans = 5;
  state->retry = 2;
  state->options = RES_DEFAULT | RES_INIT;
  state->nscount = 1;
  state->nsaddr_list[0].sin_family = AF_INET;
  state->nsaddr_list[0].sin_port = htons(53);
  return 0;
}

static inline int res_init(void) {
  int status = __res_ninit(&__c_res_global);
  __c_res_global.retry = 4;
  return status;
}

static inline res_state __c_resolver(void) {
  if (!(__c_res_global.options & RES_INIT)) {
    res_init();
  }
  return &__c_res_global;
}

static inline int __res_isourserver(const struct sockaddr_in *address) {
  const struct sockaddr_in *server = &__c_resolver()->nsaddr_list[0];
  return server->sin_family == address->sin_family &&
         server->sin_port == address->sin_port &&
         (!server->sin_addr.s_addr ||
          server->sin_addr.s_addr == address->sin_addr.s_addr);
}

/* Bionic deliberately ignores HOSTALIASES, even when the file exists. */
static inline const char *__res_hostalias(res_state state, const char *name, char *dst,
                                          size_t size) {
  (void)state;
  (void)name;
  (void)dst;
  (void)size;
  return NULL;
}

static inline const char *__hostalias(const char *name) {
  (void)name;
  return NULL;
}
#endif
