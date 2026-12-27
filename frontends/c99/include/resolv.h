#ifndef ZIRAN_RESOLV_H
#define ZIRAN_RESOLV_H
#include <arpa/nameser.h>

static inline uint16_t _getshort(const unsigned char *p) {
  return ns_get16(p);
}

static inline uint32_t _getlong(const unsigned char *p) {
  return ns_get32(p);
}

static inline void __putshort(uint16_t value, unsigned char *p) {
  ns_put16(value, p);
}

static inline void __putlong(uint32_t value, unsigned char *p) {
  ns_put32(value, p);
}

#define p_type __p_type
#define p_class __p_class

/* Preserve the spellings of Bionic's resolver, including A for 38 and
 * lower-case apl for 42. Unassigned codes use RFC 3597 numeric notation. */
static inline const char *__p_type(int type) {
  static const char *common[] = {
      "",       "A",     "NS",    "MD",        "MF",   "CNAME",    "SOA",   "MB",
      "MG",     "MR",    "NULL",  "WKS",       "PTR",  "HINFO",    "MINFO", "MX",
      "TXT",    "RP",    "AFSDB", "X25",       "ISDN", "RT",       "NSAP",  "NSAP_PTR",
      "SIG",    "KEY",   "PX",    "GPOS",      "AAAA", "LOC",      "NXT",   "EID",
      "NIMLOC", "SRV",   "ATMA",  "NAPTR",     "KX",   "CERT",     "A",     "DNAME",
      "SINK",   "OPT",   "apl",   "DS",        "SSFP", "IPSECKEY", "RRSIG", "NSEC",
      "DNSKEY", "DHCID", "NSEC3", "NSEC3PARAM"};
  static const char *transfer[] = {"TKEY",  "TSIG",  "IXFR", "AXFR",
                                   "MAILB", "MAILA", "ANY",  "ZXFR"};
  if (type < 0 || type > 65535) {
    return "BADTYPE";
  }
  if (type > 0 && type <= 51) {
    return common[type];
  }
  if (type >= 249 && type <= 256) {
    return transfer[type - 249];
  }
  switch (type) {
  case 55:
    return "HIP";
  case 99:
    return "SPF";
  case 32769:
    return "DLV";
  }
  static char name[10];
  snprintf(name, sizeof name, "TYPE%d", type);
  return name;
}

static inline const char *__p_class(int code) {
  if (code < 0 || code > 65535) {
    return "BADCLASS";
  }
  switch (code) {
  case 1:
    return "IN";
  case 3:
    return "CH";
  case 4:
    return "HS";
  case 254:
    return "NONE";
  case 255:
    return "ANY";
  }
  static char name[11];
  snprintf(name, sizeof name, "CLASS%d", code);
  return name;
}

#define dn_comp __dn_comp

static inline int __dn_comp(const char *src, u_char *dst, int size, u_char **ptrs,
                            u_char **last) {
  if (size < 0) {
    return __ns_size_error();
  }
  return ns_name_compress(src, dst, size, (const u_char **)ptrs, (const u_char **)last);
}

static inline int __dn_count_labels(const char *s) {
  int count = 0, wildcard = *s == '*';
  if (!*s) {
    return 0;
  }
  while (*s) {
    if (*s++ == '.') {
      count++;
    }
  }
  if (wildcard && count) {
    count--;
  }
  return count + (s[-1] != '.');
}

static inline int __dn_skipname(const u_char *p, const u_char *end) {
  const u_char *start = p;
  return ns_name_skip(&p, end) ? -1 : (int)(p - start);
}

static inline int dn_expand(const u_char *msg, const u_char *end, const u_char *src,
                            char *dst, int size) {
  if (size < 0) {
    return __ns_size_error();
  }
  int n = ns_name_uncompress(msg, end, src, dst, size);
  if (n > 0 && *dst == '.') {
    *dst = 0;
  }
  return n;
}
#endif
