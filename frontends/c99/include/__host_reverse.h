#ifndef ZIRAN_C99_HOST_REVERSE_H
#define ZIRAN_C99_HOST_REVERSE_H

/* The image can answer from its own hosts file. A reverse lookup never
 * forwards an address to a host resolver or consumes the enumeration cursor. */
struct __c_hosts __c_reverse_file;

static inline struct hostent *__c_host_reverse(const void *address, socklen_t length,
                                               int family, int *error,
                                               size_t capacity) {
  *error = NETDB_INTERNAL;
  if (family != AF_INET && family != AF_INET6) {
    errno = EAFNOSUPPORT;
    return NULL;
  }
  if (length != (family == AF_INET ? 4U : 16U)) {
    errno = EINVAL;
    return NULL;
  }
  if (!address) {
    errno = EFAULT;
    return NULL;
  }
  unsigned char needle[16];
  memcpy(needle, address, length);
  struct __c_hosts *state = &__c_reverse_file;
  state->stream = fopen(_PATH_HOSTS, "r");
  if (!state->stream) {
    return NULL;
  }
  struct hostent *h;
  while ((h = __c_host_read(state, error)) != NULL) {
    if (h->h_addrtype != family) {
      continue;
    }
    /* Bionic must have room for each record it examines, including earlier
     * addresses of this family that will not be returned. */
    size_t need = 3 * sizeof(char *) + length + strlen(h->h_name) + 1;
    for (size_t i = 0; h->h_aliases[i]; ++i) {
      need += sizeof(char *) + strlen(h->h_aliases[i]) + 1;
    }
    if (capacity < need) {
      fclose(state->stream);
      state->stream = NULL;
      *error = NETDB_INTERNAL;
      errno = ERANGE;
      return NULL;
    }
    if (!memcmp(h->h_addr_list[0], needle, length)) {
      break;
    }
  }
  fclose(state->stream);
  state->stream = NULL;
  if (!h && *error == HOST_NOT_FOUND) {
    errno = ENOTSUP;
    *error = NETDB_INTERNAL;
  }
  return h;
}

static inline struct hostent *gethostbyaddr(const void *address, socklen_t length,
                                            int family) {
  return __c_host_reverse(address, length, family, &h_errno, (size_t)-1);
}

static inline int gethostbyaddr_r(const void *address, socklen_t length, int family,
                                  struct hostent *record, char *buffer, size_t capacity,
                                  struct hostent **result, int *error) {
  *result = NULL;
  struct hostent *h = __c_host_reverse(address, length, family, error, capacity);
  if (!h) {
    return errno == ERANGE ? ERANGE : -1;
  }
  size_t count = 0;
  while (h->h_aliases[count]) {
    count++;
  }
  /* Bionic puts the address vector first, followed by aliases, address
   * bytes, canonical name, then each alias including its terminator. */
  size_t pointers = (count + 3) * sizeof(char *);
  char **list = (char **)buffer;
  char *data = buffer + pointers;
  list[0] = data;
  list[1] = NULL;
  memcpy(data, h->h_addr_list[0], length);
  data += length;
  record->h_addr_list = list;
  record->h_aliases = list + 2;
  record->h_length = h->h_length;
  record->h_addrtype = h->h_addrtype;
  record->h_name = data;
  strcpy(data, h->h_name);
  data += strlen(data) + 1;
  for (size_t i = 0; i < count; i++) {
    record->h_aliases[i] = data;
    strcpy(data, h->h_aliases[i]);
    data += strlen(data) + 1;
  }
  record->h_aliases[count] = NULL;
  *result = record;
  return 0;
}
#endif
