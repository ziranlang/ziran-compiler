#ifndef ZIRAN_C99_HOSTENT_H
#define ZIRAN_C99_HOSTENT_H

struct hostent {
  char *h_name;
  char **h_aliases;
  int h_addrtype, h_length;
  char **h_addr_list;
};

#define h_addr h_addr_list[0]
#define NO_ADDRESS NO_DATA

/* Numeric literals need no resolver traffic. Keep the two address slots,
 * empty alias list, network bytes and unmodified spelling in caller storage. */
static inline int gethostbyname2_r(const char *name, int family, struct hostent *record,
                                   char *buf, size_t size, struct hostent **result,
                                   int *error) {
  *result = NULL;
  *error = NETDB_INTERNAL;
  if (family != AF_INET && family != AF_INET6) {
    errno = EAFNOSUPPORT;
    return -1;
  }
  unsigned char address[16];
  if (inet_pton(family, name, address) != 1) {
    /* The image has no host name service. Never invent a DNS answer. */
    errno = ENOTSUP;
    return -1;
  }
  int length = family == AF_INET ? 4 : 16;
  size_t text = strlen(name) + 1;
  if (size < 3 * sizeof(char *) + length + text) {
    errno = ERANGE;
    return ERANGE;
  }
  char **list = (char **)buf;
  char *bytes = buf + 3 * sizeof(char *);
  list[0] = bytes;
  list[1] = NULL;
  list[2] = NULL;
  memcpy(bytes, address, length);
  memcpy(bytes + length, name, text);
  record->h_addrtype = family;
  record->h_length = length;
  record->h_addr_list = list;
  record->h_aliases = list + 2;
  record->h_name = bytes + length;
  *error = NETDB_SUCCESS;
  *result = record;
  return 0;
}

static inline int gethostbyname_r(const char *name, struct hostent *record, char *buf,
                                  size_t size, struct hostent **result, int *error) {
  return gethostbyname2_r(name, AF_INET, record, buf, size, result, error);
}

struct __c_hostent_state {
  struct hostent record;

  union {
    char *align;
    char bytes[3 * sizeof(char *) + 16 + INET6_ADDRSTRLEN];
  } storage;
};
struct __c_hostent_state __c_hostent;

static inline struct hostent *gethostbyname2(const char *name, int family) {
  struct hostent *result;
  gethostbyname2_r(name, family, &__c_hostent.record, __c_hostent.storage.bytes,
                   sizeof __c_hostent.storage.bytes, &result, &h_errno);
  return result;
}

static inline struct hostent *gethostbyname(const char *name) {
  return gethostbyname2(name, AF_INET);
}
#endif
