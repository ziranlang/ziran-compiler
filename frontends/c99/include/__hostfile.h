#ifndef ZIRAN_C99_HOSTFILE_H
#define ZIRAN_C99_HOSTFILE_H
#include <stdio.h>
#define _PATH_HOSTS "/system/etc/hosts"

/* Keep enumeration within the image. The host operating system's name
 * service and files have no role in resolving the Android database path. */
struct __c_hosts {
  FILE *stream;
  struct hostent value;
  char line[8192], *aliases[35], *addresses[2];
  unsigned char bytes[16];
};
struct __c_hosts __c_hosts_file;

static inline void sethostent(int stayopen) {
  (void)stayopen;
  if (__c_hosts_file.stream) {
    rewind(__c_hosts_file.stream);
  } else {
    __c_hosts_file.stream = fopen(_PATH_HOSTS, "r");
  }
}

static inline void endhostent(void) {
  if (__c_hosts_file.stream) {
    fclose(__c_hosts_file.stream);
  }
  __c_hosts_file.stream = NULL;
}

static inline struct hostent *__c_host_read(struct __c_hosts *h, int *error) {
  while (fgets(h->line, sizeof h->line, h->stream)) {
    char *hash = strchr(h->line, '#');
    if (!strchr(h->line, '\n') && !feof(h->stream)) {
      int c;
      while ((c = fgetc(h->stream)) != EOF && c != '\n') {
      }
      if (!hash) {
        continue;
      }
    }
    if (hash) {
      *hash = 0;
    }
    char *save = NULL;
    char *address = strtok_r(h->line, " \t\r\n", &save);
    if (!address) {
      continue;
    }
    char *name = strtok_r(NULL, " \t\r\n", &save);
    if (!name) {
      continue;
    }
    int family = strchr(address, ':') ? AF_INET6 : AF_INET;
    if (inet_pton(family, address, h->bytes) != 1) {
      continue;
    }
    int count = 0;
    while (count < 34) {
      char *alias = strtok_r(NULL, " \t\r\n", &save);
      if (!alias) {
        break;
      }
      h->aliases[count++] = alias;
    }
    h->aliases[count] = NULL;
    h->addresses[0] = (char *)h->bytes;
    h->addresses[1] = NULL;
    h->value.h_name = name;
    h->value.h_aliases = h->aliases;
    h->value.h_addrtype = family;
    h->value.h_length = family == AF_INET ? 4 : 16;
    h->value.h_addr_list = h->addresses;
    *error = NETDB_SUCCESS;
    return &h->value;
  }
  *error = ferror(h->stream) ? NETDB_INTERNAL : HOST_NOT_FOUND;
  return NULL;
}

static inline struct hostent *gethostent(void) {
  if (!__c_hosts_file.stream) {
    sethostent(0);
  }
  if (!__c_hosts_file.stream) {
    h_errno = NETDB_INTERNAL;
    return NULL;
  }
  return __c_host_read(&__c_hosts_file, &h_errno);
}

#include <__host_reverse.h>
#endif
