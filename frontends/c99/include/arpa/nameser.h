#ifndef ZIRAN_ARPA_NAMESER_H
#define ZIRAN_ARPA_NAMESER_H
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <strings.h>
#include <ctype.h>
#define NS_MAXDNAME 1025
#define NS_MAXLABEL 63
#define NS_MAXCDNAME 255
#define NS_MAXNNAME 256
#define NS_MAXMSG 65535
#define NS_PACKETSZ 512
#define NS_HFIXEDSZ 12
#define NS_CMPRSFLGS 192

typedef unsigned char u_char;
typedef unsigned long u_long;
typedef u_char ns_nname[NS_MAXNNAME];

static inline uint16_t ns_get16(const u_char *src) {
  return ((unsigned)src[0] << 8) | src[1];
}

static inline uint32_t ns_get32(const u_char *src) {
  return ((uint32_t)ns_get16(src) << 16) | ns_get16(src + 2);
}

static inline void ns_put16(uint16_t value, u_char *dst) {
  dst[0] = value >> 8;
  dst[1] = value;
}

static inline void ns_put32(uint32_t value, u_char *dst) {
  ns_put16(value >> 16, dst);
  ns_put16(value, dst + 2);
}

static inline int __ns_size_error(void) {
  errno = EMSGSIZE;
  return -1;
}

static inline int ns_format_ttl(u_long ttl, char *dst, size_t size) {
  static const unsigned units[] = {604800, 86400, 3600, 60, 1};
  char buffer[48];
  int parts = 0, used = 0;
  for (int i = 0; i < 5; i++) {
    unsigned long value = ttl / units[i];
    ttl %= units[i];
    if (value || (!parts && i == 4)) {
      used += snprintf(buffer + used, sizeof buffer - used, "%lu%c", value, "wdhms"[i]);
      parts++;
    }
  }
  if (parts == 1) {
    buffer[used - 1] = toupper(buffer[used - 1]);
  }
  if ((size_t)used >= size) {
    return -1;
  }
  memcpy(dst, buffer, used + 1);
  return used;
}

static inline int ns_makecanon(const char *src, char *dst, size_t size) {
  size_t n = strlen(src);
  if (n + 2 > size) {
    return __ns_size_error();
  }
  memcpy(dst, src, n);
  if (n && src[n - 1] == '.') {
    size_t pos = n - 1;
    while (pos && src[pos - 1] == '\\') {
      pos--;
    }
    if ((n - 1 - pos) % 2 == 0) {
      n--;
    }
  }
  dst[n++] = '.';
  dst[n] = 0;
  return 0;
}

static inline int ns_samename(const char *a, const char *b) {
  char x[NS_MAXDNAME], y[NS_MAXDNAME];
  if (ns_makecanon(a, x, sizeof x) || ns_makecanon(b, y, sizeof y)) {
    return -1;
  }
  return !strcasecmp(x, y);
}

/* Encode presentation labels. A decimal escape must have exactly three digits. */
static inline int ns_name_pton(const char *src, u_char *dst, size_t size) {
  if (!size) {
    return __ns_size_error();
  }
  size_t used = 1, label = 0;
  dst[0] = 0;
  if (!strcmp(src, ".")) {
    return 1;
  }
  while (*src) {
    int c = (unsigned char)*src++;
    if (c == '.') {
      if (!dst[label] || used >= size || used >= NS_MAXCDNAME) {
        return __ns_size_error();
      }
      label = used++;
      dst[label] = 0;
      if (!*src) {
        return 1;
      }
      continue;
    }
    if (c == '\\') {
      if (!*src) {
        break;
      }
      c = (unsigned char)*src++;
      if (isdigit(c)) {
        if (!isdigit((unsigned char)src[0]) || !isdigit((unsigned char)src[1])) {
          return __ns_size_error();
        }
        c = (c - '0') * 100 + (src[0] - '0') * 10 + src[1] - '0';
        src += 2;
        if (c > 255) {
          return __ns_size_error();
        }
      }
    }
    if (dst[label] >= NS_MAXLABEL || used >= size || used >= NS_MAXCDNAME) {
      return __ns_size_error();
    }
    dst[label]++;
    dst[used++] = c;
  }
  if (dst[label]) {
    if (used >= size || used >= NS_MAXCDNAME) {
      return __ns_size_error();
    }
    dst[used] = 0;
  }
  return 0;
}

static inline int ns_name_ntop(const u_char *src, char *dst, size_t size) {
  size_t used = 0, consumed = 0;
  if (!*src) {
    if (size < 2) {
      return __ns_size_error();
    }
    dst[used++] = '.';
  }
  while (*src) {
    unsigned n = *src++;
    consumed += n + 1;
    if (n > NS_MAXLABEL || consumed >= NS_MAXCDNAME) {
      return __ns_size_error();
    }
    if (used) {
      if (used >= size) {
        return __ns_size_error();
      }
      dst[used++] = '.';
    }
    for (unsigned i = 0; i < n; i++) {
      int c = *src++;
      if (c < 33 || c > 126) {
        if (size - used < 4) {
          return __ns_size_error();
        }
        dst[used++] = '\\';
        dst[used++] = '0' + c / 100;
        dst[used++] = '0' + c / 10 % 10;
        dst[used++] = '0' + c % 10;
      } else {
        if (strchr("\".\\;@()$", c)) {
          if (used >= size) {
            return __ns_size_error();
          }
          dst[used++] = '\\';
        }
        if (used >= size) {
          return __ns_size_error();
        }
        dst[used++] = c;
      }
    }
  }
  if (used >= size) {
    return __ns_size_error();
  }
  dst[used] = 0;
  return used + 1;
}

static inline int ns_name_ntol(const u_char *src, u_char *dst, size_t size) {
  size_t used = 0;
  for (;;) {
    unsigned n = *src++;
    if (n > NS_MAXLABEL || used + n >= size || used + n >= NS_MAXCDNAME) {
      return __ns_size_error();
    }
    dst[used++] = n;
    if (!n) {
      return used;
    }
    while (n--) {
      dst[used++] = tolower(*src++);
    }
  }
}

/* A compression pointer terminates this occurrence of a name. Count only
 * its two bytes in the return value. Bound traversal of indirect labels. */
static inline int ns_name_unpack(const u_char *msg, const u_char *end,
                                 const u_char *src, u_char *dst, size_t size) {
  if (src < msg || src >= end) {
    return __ns_size_error();
  }
  const u_char *p = src;
  size_t used = 0, budget = end - msg;
  int length = 0;
  while (p < end && budget) {
    unsigned n = *p++;
    if ((n & NS_CMPRSFLGS) == NS_CMPRSFLGS) {
      if (p >= end || budget < 2) {
        return __ns_size_error();
      }
      unsigned offset = ((n & 63) << 8) | *p++;
      if (offset >= (size_t)(end - msg)) {
        return __ns_size_error();
      }
      if (!length) {
        length = p - src;
      }
      p = msg + offset;
      budget -= 2;
    } else {
      if (n > NS_MAXLABEL || n >= (unsigned)budget || n > (size_t)(end - p) ||
          used + n >= size || used + n >= NS_MAXCDNAME) {
        return __ns_size_error();
      }
      dst[used++] = n;
      if (!n) {
        return length ? length : (int)(p - src);
      }
      memcpy(dst + used, p, n);
      used += n;
      p += n;
      budget -= n + 1;
    }
  }
  return __ns_size_error();
}

static inline int ns_name_uncompress(const u_char *msg, const u_char *end,
                                     const u_char *src, char *dst, size_t size) {
  ns_nname wire;
  int length = ns_name_unpack(msg, end, src, wire, sizeof wire);
  if (length < 0 || ns_name_ntop(wire, dst, size) < 0) {
    return -1;
  }
  return length;
}

static inline int ns_name_skip(const u_char **ptr, const u_char *end) {
  const u_char *p = *ptr;
  while (p < end) {
    unsigned n = *p++;
    if (!n) {
      *ptr = p;
      return 0;
    }
    if ((n & NS_CMPRSFLGS) == NS_CMPRSFLGS && p < end) {
      *ptr = p + 1;
      return 0;
    }
    if (n > NS_MAXLABEL || n > (size_t)(end - p)) {
      break;
    }
    p += n;
  }
  return __ns_size_error();
}

static inline void ns_name_rollback(const u_char *src, const u_char **ptrs,
                                    const u_char **last) {
  if (!ptrs || !*ptrs) {
    return;
  }
  for (const u_char **p = ptrs + 1; p < last && *p; p++) {
    if (*p >= src) {
      *p = NULL;
      break;
    }
  }
}

/* Find a suffix at a previous label boundary. Offsets occupy 14 bits, and
 * the table holds only names already committed to the message. */
static inline int __ns_suffix(const u_char *src, const u_char *end, const u_char **ptrs,
                              const u_char **limit) {
  ns_nname wanted, prior, folded;
  int length = ns_name_ntol(src, wanted, sizeof wanted);
  if (length < 0) {
    return -1;
  }
  for (const u_char **item = ptrs + 1; item < limit; item++) {
    const u_char *p = *item;
    while (p >= *ptrs && p < end && p - *ptrs < 16384 && *p && *p <= NS_MAXLABEL) {
      if (ns_name_unpack(*ptrs, end, p, prior, sizeof prior) < 0) {
        break;
      }
      if (ns_name_ntol(prior, folded, sizeof folded) == length &&
          !memcmp(wanted, folded, length)) {
        return p - *ptrs;
      }
      if (end - p <= *p) {
        break;
      }
      p += 1 + *p;
    }
  }
  return -1;
}

static inline int ns_name_pack(const u_char *src, u_char *dst, int size,
                               const u_char **ptrs, const u_char **last) {
  ns_nname folded;
  if (size < 1 || ns_name_ntol(src, folded, sizeof folded) < 0) {
    return __ns_size_error();
  }
  const u_char **slot = NULL;
  if (ptrs && *ptrs) {
    slot = ptrs + 1;
    while ((!last || slot < last) && *slot) {
      slot++;
    }
  }
  int used = 0;
  while (*src) {
    if (slot) {
      int offset = __ns_suffix(src, dst, ptrs, slot);
      if (offset >= 0) {
        if (size - used < 2) {
          return __ns_size_error();
        }
        ns_put16(0xc000 | offset, dst + used);
        used += 2;
        break;
      }
    }
    int width = *src + 1;
    if (size - used <= width) {
      return __ns_size_error();
    }
    memcpy(dst + used, src, width);
    used += width;
    src += width;
  }
  if (!*src) {
    dst[used++] = 0;
  }
  if (slot && last && last - slot >= 2 && dst - *ptrs < 16384 && *dst &&
      *dst <= NS_MAXLABEL) {
    *slot = dst;
    slot[1] = NULL;
  }
  return used;
}

static inline int ns_name_compress(const char *src, u_char *dst, size_t size,
                                   const u_char **ptrs, const u_char **last) {
  ns_nname name;
  if (ns_name_pton(src, name, sizeof name) < 0) {
    return -1;
  }
  return ns_name_pack(name, dst, size > NS_MAXMSG ? NS_MAXMSG : (int)size, ptrs, last);
}

typedef enum {
  ns_s_qd = 0,
  ns_s_zn = 0,
  ns_s_an = 1,
  ns_s_pr = 1,
  ns_s_ns = 2,
  ns_s_ud = 2,
  ns_s_ar = 3,
  ns_s_max = 4
} ns_sect;

typedef enum {
  ns_f_qr,
  ns_f_opcode,
  ns_f_aa,
  ns_f_tc,
  ns_f_rd,
  ns_f_ra,
  ns_f_z,
  ns_f_ad,
  ns_f_cd,
  ns_f_rcode,
  ns_f_max
} ns_flag;

typedef enum __ns_opcode {
  ns_o_query = 0,
  ns_o_iquery = 1,
  ns_o_status = 2,
  ns_o_notify = 4,
  ns_o_update = 5,
  ns_o_max = 6
} ns_opcode;

typedef enum {
  ns_t_invalid = 0,
  ns_t_a = 1,
  ns_t_ns = 2,
  ns_t_cname = 5,
  ns_t_soa = 6,
  ns_t_ptr = 12,
  ns_t_mx = 15,
  ns_t_txt = 16,
  ns_t_aaaa = 28,
  ns_t_srv = 33,
  ns_t_opt = 41,
  ns_t_any = 255
} ns_type;

typedef enum {
  ns_c_invalid = 0,
  ns_c_in = 1,
  ns_c_chaos = 3,
  ns_c_hs = 4,
  ns_c_none = 254,
  ns_c_any = 255
} ns_class;

typedef struct {
  const u_char *base, *end, *sections[4];
  uint16_t id, flags, counts[4];
  int section, next;
  const u_char *cursor;
} ns_msg;

typedef struct {
  char name[NS_MAXDNAME];
  uint16_t type, rr_class;
  uint32_t ttl;
  uint16_t rdlength;
  const u_char *rdata;
} ns_rr;

#define ns_msg_id(h) ((h).id + 0)
#define ns_msg_base(h) ((h).base + 0)
#define ns_msg_end(h) ((h).end + 0)
#define ns_msg_size(h) ((size_t)((h).end - (h).base))
#define ns_msg_count(h, s) ((h).counts[s] + 0)
#define ns_rr_name(r) ((r).name[0] ? (r).name : ".")
#define ns_rr_type(r) ((ns_type)(r).type)
#define ns_rr_class(r) ((ns_class)(r).rr_class)
#define ns_rr_ttl(r) ((unsigned long)(r).ttl)
#define ns_rr_rdlen(r) ((size_t)(r).rdlength)
#define ns_rr_rdata(r) ((r).rdata)

static inline int ns_msg_getflag(ns_msg msg, int flag) {
  static const unsigned shifts[] = {15, 11, 10, 9, 8, 7, 6, 5, 4, 0};
  if (flag < 0 || flag >= ns_f_max) {
    return 0;
  }
  return (msg.flags >> shifts[flag]) &
         ((flag == ns_f_opcode || flag == ns_f_rcode) ? 15 : 1);
}

static inline int ns_skiprr(const u_char *ptr, const u_char *end, ns_sect section,
                            int count) {
  const u_char *p = ptr;
  for (int i = 0; i < count; i++) {
    if (ns_name_skip(&p, end) < 0 || end - p < 4) {
      return __ns_size_error();
    }
    p += 4;
    if (section != ns_s_qd) {
      if (end - p < 6) {
        return __ns_size_error();
      }
      int n = ns_get16(p + 4);
      p += 6;
      if (end - p < n) {
        return __ns_size_error();
      }
      p += n;
    }
  }
  return p - ptr;
}

static inline int ns_initparse(const u_char *msg, int size, ns_msg *handle) {
  if (size < NS_HFIXEDSZ) {
    return __ns_size_error();
  }
  const u_char *end = msg + size, *cursor = msg + NS_HFIXEDSZ;
  handle->base = msg;
  handle->end = end;
  handle->id = ns_get16(msg);
  handle->flags = ns_get16(msg + 2);
  for (int i = 0; i < ns_s_max; i++) {
    handle->counts[i] = ns_get16(msg + 4 + 2 * i);
    handle->sections[i] = cursor;
    int bytes = ns_skiprr(cursor, end, i, handle->counts[i]);
    if (bytes < 0) {
      return -1;
    }
    cursor += bytes;
  }
  if (cursor != end) {
    return __ns_size_error();
  }
  handle->section = ns_s_max;
  handle->next = 0;
  handle->cursor = NULL;
  return 0;
}

static inline int ns_parserr(ns_msg *handle, ns_sect section, int index,
                             ns_rr *record) {
  if ((unsigned)section >= ns_s_max) {
    errno = ENODEV;
    return -1;
  }
  if (handle->section != section) {
    handle->section = section;
    handle->next = 0;
    handle->cursor = handle->sections[section];
  }
  if (index == -1) {
    index = handle->next;
  }
  if (index < 0 || index >= handle->counts[section]) {
    errno = ENODEV;
    return -1;
  }
  int resume = index >= handle->next;
  const u_char *p = resume ? handle->cursor : handle->sections[section],
               *end = handle->end;
  int skipped = ns_skiprr(p, end, section, index - (resume ? handle->next : 0));
  if (skipped < 0) {
    return -1;
  }
  p += skipped;
  int n = ns_name_uncompress(handle->base, end, p, record->name, sizeof record->name);
  if (n < 0 || end - p < n + 4) {
    return __ns_size_error();
  }
  p += n;
  record->type = ns_get16(p);
  record->rr_class = ns_get16(p + 2);
  p += 4;
  record->ttl = record->rdlength = 0;
  record->rdata = NULL;
  if (section != ns_s_qd) {
    if (end - p < 6) {
      return __ns_size_error();
    }
    record->ttl = ns_get32(p);
    record->rdlength = ns_get16(p + 4);
    p += 6;
    if (end - p < record->rdlength) {
      return __ns_size_error();
    }
    record->rdata = p;
    p += record->rdlength;
  }
  handle->cursor = p;
  handle->next = index + 1;
  return 0;
}

#include <__resolver_records.h>
#endif
