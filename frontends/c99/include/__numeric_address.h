#ifndef ZIRAN_C99_NUMERIC_ADDRESS_H
#define ZIRAN_C99_NUMERIC_ADDRESS_H

/* An address list owns each node, its address and optional canonical name.
 * The same release path handles an incomplete list on allocation failure. */
static inline void freeaddrinfo(struct addrinfo *list) {
  while (list) {
    struct addrinfo *next = list->ai_next;
    free(list->ai_addr);
    free(list->ai_canonname);
    free(list);
    list = next;
  }
}

static inline int __c_numeric_port(const char *text, int flags, in_port_t *port) {
  if (!text) {
    *port = 0;
    return 0;
  }
  const char *p = text;
  while (*p == ' ' || (*p >= '\t' && *p <= '\r')) {
    p++;
  }
  if (*p == '+') {
    p++;
  }
  if (*p < '0' || *p > '9') {
    return flags & AI_NUMERICSERV ? EAI_NONAME : EAI_SERVICE;
  }
  unsigned number = 0;
  do {
    number = number * 10 + (*p++ - '0');
    if (number > 65535) {
      return EAI_SERVICE;
    }
  } while (*p >= '0' && *p <= '9');
  if (*p) {
    return flags & AI_NUMERICSERV ? EAI_NONAME : EAI_SERVICE;
  }
  *port = htons(number);
  return 0;
}

static inline int __c_numeric_host(const char *node, int family, int flags, void *bytes,
                                   uint32_t *scope) {
  if (!node) {
    if (!(flags & AI_PASSIVE)) {
      if (family == AF_INET) {
        ((unsigned char *)bytes)[0] = 127;
      }
      ((unsigned char *)bytes)[family == AF_INET ? 3 : 15] = 1;
    }
    return 1;
  }
  const char *zone = strchr(node, '%');
  if (!zone) {
    return inet_pton(family, node, bytes) == 1;
  }
  if (family != AF_INET6 || zone == node || zone - node >= INET6_ADDRSTRLEN ||
      !zone[1]) {
    return 0;
  }
  char address[INET6_ADDRSTRLEN];
  memcpy(address, node, zone - node);
  address[zone - node] = 0;
  uint64_t id = 0;
  for (const char *p = zone + 1; *p; p++) {
    if (*p < '0' || *p > '9') {
      return 0;
    }
    id = id * 10 + (*p - '0');
    if (id > UINT32_MAX) {
      return 0;
    }
  }
  *scope = id;
  return inet_pton(family, address, bytes) == 1;
}

static inline struct addrinfo *__c_address_node(int flags, int family, int type,
                                                int protocol, const char *name,
                                                const unsigned char *bytes,
                                                uint32_t scope, in_port_t port) {
  struct addrinfo *a = calloc(1, sizeof *a);
  if (!a) {
    return NULL;
  }
  a->ai_family = family;
  a->ai_protocol = protocol;
  a->ai_socktype = type;
  a->ai_flags = flags;
  a->ai_addrlen =
      family == AF_INET ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6);
  a->ai_addr = calloc(1, a->ai_addrlen);
  if (name && (flags & AI_CANONNAME)) {
    size_t length = strlen(name) + 1;
    a->ai_canonname = malloc(length);
    if (a->ai_canonname) {
      memcpy(a->ai_canonname, name, length);
    }
  }
  if (!a->ai_addr || (name && (flags & AI_CANONNAME) && !a->ai_canonname)) {
    freeaddrinfo(a);
    return NULL;
  }
  if (family == AF_INET) {
    struct sockaddr_in *v4 = (struct sockaddr_in *)a->ai_addr;
    v4->sin_family = family;
    v4->sin_port = port;
    memcpy(&v4->sin_addr, bytes, 4);
  } else {
    struct sockaddr_in6 *v6 = (struct sockaddr_in6 *)a->ai_addr;
    v6->sin6_family = family;
    v6->sin6_port = port;
    v6->sin6_scope_id = scope;
    memcpy(&v6->sin6_addr, bytes, 16);
  }
  return a;
}

static inline int getaddrinfo(const char *node, const char *service,
                              const struct addrinfo *hints, struct addrinfo **result) {
  if (!node && !service) {
    return EAI_NONAME;
  }
  *result = NULL;
  struct addrinfo empty = {0};
  if (!hints) {
    hints = &empty;
  }
  if (hints->ai_addrlen || hints->ai_addr || hints->ai_canonname || hints->ai_next) {
    return EAI_BADHINTS;
  }
  int flags = hints->ai_flags, f = hints->ai_family, t = hints->ai_socktype,
      p = hints->ai_protocol;
  if (flags & ~AI_MASK) {
    return EAI_BADFLAGS;
  }
  if (f && f != AF_INET && f != AF_INET6) {
    return EAI_FAMILY;
  }
  if (t && t != SOCK_STREAM && t != SOCK_DGRAM && t != SOCK_RAW) {
    return service ? EAI_SOCKTYPE : EAI_NONAME;
  }
  if (p && ((t == SOCK_STREAM && p != IPPROTO_TCP) ||
            (t == SOCK_DGRAM && p != IPPROTO_UDP))) {
    return EAI_BADHINTS;
  }
  if (t == SOCK_RAW && service) {
    return EAI_SERVICE;
  }
  in_port_t port;
  int error = __c_numeric_port(service, flags, &port);
  const struct __c_service *named[2] = {NULL, NULL};
  if (error) {
    if (error != EAI_SERVICE || !service || (flags & AI_NUMERICSERV)) {
      return error;
    }
    if (t != SOCK_STREAM && (!p || p == IPPROTO_UDP)) {
      named[0] = __c_find_service(service, -1, "udp");
    }
    if (t != SOCK_DGRAM && (!p || p == IPPROTO_TCP)) {
      named[1] = __c_find_service(service, -1, "tcp");
    }
    if (!named[0] && !named[1]) {
      return EAI_SERVICE;
    }
  }
  struct addrinfo **tail = result;
  /* Bionic visits IPv6 first, then IPv4. Within a family UDP precedes TCP. */
  for (int i = 0; i < 2; i++) {
    int family = i ? AF_INET : AF_INET6;
    if (f && f != family) {
      continue;
    }
    unsigned char bytes[16] = {0};
    uint32_t scope = 0;
    if (!__c_numeric_host(node, family, flags, bytes, &scope)) {
      continue;
    }
    for (int j = 0; j < 2; j++) {
      int type = j ? SOCK_STREAM : SOCK_DGRAM, protocol = j ? IPPROTO_TCP : IPPROTO_UDP;
      if (t == SOCK_RAW) {
        if (j) {
          break;
        }
        type = t;
        protocol = p;
      }
      if ((t && t != type) || (p && p != protocol)) {
        continue;
      }
      if (error) {
        if (!named[j]) {
          continue;
        }
        port = htons(named[j]->port);
      }
      struct addrinfo *a =
          __c_address_node(flags, family, type, protocol, node, bytes, scope, port);
      if (!a) {
        freeaddrinfo(*result);
        *result = NULL;
        return EAI_MEMORY;
      }
      *tail = a;
      tail = &a->ai_next;
    }
  }
  if (*result) {
    return 0;
  }
  return node && !(flags & AI_NUMERICHOST) ? EAI_FAIL : EAI_NONAME;
}

static inline int getnameinfo(const struct sockaddr *addr, socklen_t length, char *host,
                              socklen_t hostlen, char *service, socklen_t servlen,
                              int flags) {
  if (!addr || length < sizeof(sa_family_t)) {
    return EAI_FAMILY;
  }
  int family = addr->sa_family;
  const void *bytes;
  in_port_t port;
  uint32_t scope = 0;
  if (family == AF_INET && length >= sizeof(struct sockaddr_in)) {
    const struct sockaddr_in *v4 = (const struct sockaddr_in *)addr;
    bytes = &v4->sin_addr;
    port = v4->sin_port;
  } else if (family == AF_INET6 && length >= sizeof(struct sockaddr_in6)) {
    const struct sockaddr_in6 *v6 = (const struct sockaddr_in6 *)addr;
    bytes = &v6->sin6_addr;
    port = v6->sin6_port;
    scope = v6->sin6_scope_id;
  } else {
    return EAI_FAMILY;
  }
  /* The service is written first, even if the host buffer is too small. */
  if (service && servlen) {
    const struct __c_service *found = NULL;
    if (!(flags & NI_NUMERICSERV)) {
      found = __c_find_service(NULL, port, (flags & NI_DGRAM) ? "udp" : "tcp");
    }
    char text[NI_MAXSERV];
    if (found) {
      strcpy(text, found->name);
    } else {
      snprintf(text, sizeof text, "%u", (unsigned)ntohs(port));
    }
    if (strlen(text) >= servlen) {
      return EAI_MEMORY;
    }
    strcpy(service, text);
  }
  if (host && hostlen) {
    if (flags & NI_NAMEREQD) {
      return EAI_NONAME;
    }
    if (!(flags & NI_NUMERICHOST)) {
      return EAI_FAIL;
    }
    char text[INET6_ADDRSTRLEN + 12];
    if (!inet_ntop(family, bytes, text, sizeof text)) {
      return EAI_SYSTEM;
    }
    if (scope) {
      size_t n = strlen(text);
      snprintf(text + n, sizeof text - n, "%%%u", (unsigned)scope);
    }
    if (strlen(text) >= hostlen) {
      return EAI_MEMORY;
    }
    strcpy(host, text);
  }
  return 0;
}
#endif
