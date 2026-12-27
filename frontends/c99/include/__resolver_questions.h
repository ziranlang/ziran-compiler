#ifndef ZIRAN_C99_RESOLVER_QUESTIONS_H
#define ZIRAN_C99_RESOLVER_QUESTIONS_H

#include <__resolver_state.h>

/* Encode into the caller's packet. The resolver never sends it. */
static inline int __res_nmkquery(res_state state, int opcode, const char *domain,
                                 int cls, int type, const u_char *data, int length,
                                 const u_char *new_rr, u_char *buf, int size) {
  (void)new_rr;
  if (!buf || size < NS_HFIXEDSZ) {
    return -1;
  }
  memset(buf, 0, NS_HFIXEDSZ);
  ns_put16(__res_randomid(), buf);
  buf[2] = ((opcode & 15) << 3) | ((state->options & RES_RECURSE) != 0);
  buf[3] = (state->options & RES_USE_DNSSEC) ? 0x20 : 0;
  u_char *p = buf + NS_HFIXEDSZ;
  int room = size - NS_HFIXEDSZ;
  if (opcode == ns_o_iquery) {
    if (length < 0 || length > 65535 || length > room - 11 || (length && !data)) {
      return -1;
    }
    *p++ = 0;
    ns_put16(type, p);
    ns_put16(cls, p + 2);
    ns_put32(0, p + 4);
    ns_put16(length, p + 8);
    if (length) {
      memcpy(p + 10, data, length);
    }
    buf[7] = 1;
    return NS_HFIXEDSZ + 11 + length;
  }
  if ((opcode != ns_o_query && opcode != ns_o_notify) || room < 4) {
    return -1;
  }
  u_char *labels[20] = {buf, NULL};
  /* Bionic's packer reserves one spare byte at the end of the message. */
  int n = dn_comp(domain, p, room - 5, labels, labels + 20);
  if (n < 0) {
    return -1;
  }
  p += n;
  ns_put16(type, p);
  ns_put16(cls, p + 2);
  p += 4;
  buf[5] = 1;
  if (opcode == ns_o_notify && data) {
    room = size - (int)(p - buf);
    if (room < 10) {
      return -1;
    }
    n = dn_comp((const char *)data, p, room - 11, labels, labels + 20);
    if (n < 0) {
      return -1;
    }
    p += n;
    ns_put16(10, p);
    ns_put16(cls, p + 2);
    memset(p + 4, 0, 6);
    p += 10;
    buf[11] = 1;
  }
  return (int)(p - buf);
}

static inline int res_mkquery(int opcode, const char *domain, int cls, int type,
                              const u_char *data, int length, const u_char *new_rr,
                              u_char *buf, int size) {
  return __res_nmkquery(__c_resolver(), opcode, domain, cls, type, data, length, new_rr,
                        buf, size);
}

static inline int __c_question(const u_char *msg, const u_char *end, const u_char **p,
                               char *name, int *type, int *cls) {
  int length = dn_expand(msg, end, *p, name, NS_MAXDNAME);
  if (length < 0 || end - *p < length + 4) {
    return -1;
  }
  *p += length;
  *type = ns_get16(*p);
  *cls = ns_get16(*p + 2);
  *p += 4;
  return 0;
}

static inline int __res_nameinquery(const char *name, int type, int cls,
                                    const u_char *msg, const u_char *end) {
  if (end - msg < NS_HFIXEDSZ) {
    return -1;
  }
  const u_char *p = msg + NS_HFIXEDSZ;
  int count = ns_get16(msg + 4);
  while (count--) {
    char field[NS_MAXDNAME];
    int kind, group;
    if (__c_question(msg, end, &p, field, &kind, &group)) {
      return -1;
    }
    if (kind == type && cls == group && ns_samename(name, field) == 1) {
      return 1;
    }
  }
  return 0;
}

/* Compare questions as a set, independently of packet IDs and response flags.
 * This compatibility entry point does not validate a message. Use ns_initparse
 * first when validation is required. */
static inline int __res_queriesmatch(const u_char *a, const u_char *end_a,
                                     const u_char *b, const u_char *end_b) {
  if (end_a - a < NS_HFIXEDSZ || end_b - b < NS_HFIXEDSZ) {
    return -1;
  }
  if (((a[2] >> 3) & 15) == ns_o_update && ((b[2] >> 3) & 15) == ns_o_update) {
    return 1;
  }
  int count = ns_get16(a + 4);
  if (count != ns_get16(b + 4)) {
    return 0;
  }
  const u_char *p = a + NS_HFIXEDSZ;
  while (count--) {
    char name[NS_MAXDNAME];
    int type, cls;
    if (__c_question(a, end_a, &p, name, &type, &cls)) {
      return -1;
    }
    /* Only an explicit absence in the second packet is a mismatch on Bionic. */
    if (__res_nameinquery(name, type, cls, b, end_b) == 0) {
      return 0;
    }
  }
  return 1;
}
#endif
