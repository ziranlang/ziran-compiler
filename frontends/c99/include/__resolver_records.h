#ifndef ZIRAN_NS_RECORD_TEXT_H
#define ZIRAN_NS_RECORD_TEXT_H
#include <arpa/inet.h>
#include <__resolver_symbols.h>
#include <__resolver_loc.h>

/* Each field is written atomically, including its terminator. A short buffer
 * leaves the last completed field intact. */
struct __ns_text {
  char *out;
  size_t size, used;
  int failed;
};

static inline void __ns_append(struct __ns_text *s, const char *p, size_t n) {
  if (s->failed) {
    return;
  }
  if (n >= s->size - s->used) {
    errno = ENOSPC;
    s->failed = 1;
    return;
  }
  memcpy(s->out + s->used, p, n);
  s->used += n;
  s->out[s->used] = 0;
}

static inline void __ns_string(struct __ns_text *s, const char *text) {
  __ns_append(s, text, strlen(text));
}

static inline void __ns_number(struct __ns_text *s, unsigned n) {
  char text[16];
  snprintf(text, sizeof text, "%u", n);
  __ns_string(s, text);
}

/* Bionic uses 8-column tab stops, or two spaces after a long field. */
static inline int __ns_column(struct __ns_text *s, size_t start, int width,
                              int spaces) {
  size_t n = s->used - start;
  if (spaces || n >= (size_t)(width - 1)) {
    __ns_string(s, "  ");
    return 1;
  }
  for (size_t tab = n / 8; tab < (size_t)width / 8; tab++) {
    __ns_string(s, "\t");
  }
  return 0;
}

static inline void __ns_display_name(struct __ns_text *s, const char *name,
                                     const char *origin) {
  if (!*name) {
    __ns_string(s, ".");
    return;
  }
  if (origin && ns_samename(name, origin) == 1) {
    __ns_string(s, "@");
    return;
  }
  size_t length = strlen(name);
  if (origin && ns_samename(origin, ".") == 1) {
    __ns_string(s, name);
    return;
  }
  int absolute = 0;
  for (size_t i = 0; i < length; i++) {
    if (name[i] == '\\' && i + 1 < length) {
      i++;
      continue;
    }
    if (name[i] != '.') {
      continue;
    }
    if (i + 1 == length) {
      absolute = 1;
    } else if (origin && ns_samename(name + i + 1, origin) == 1) {
      __ns_append(s, name, i);
      return;
    }
  }
  __ns_string(s, name);
  if (!absolute) {
    __ns_string(s, ".");
  }
}

/* The compressed representation belongs to the RDATA slice. References
 * inside it may point to earlier labels anywhere in the original message. */
static inline int __ns_target(struct __ns_text *s, const u_char *msg, size_t length,
                              const u_char **cursor, const u_char *end,
                              const char *origin) {
  const u_char *p = *cursor, *after = p;
  if (ns_name_skip(&after, end) < 0) {
    return 0;
  }
  char name[NS_MAXDNAME];
  int n = ns_name_uncompress(msg, msg + length, p, name, sizeof name);
  if (n < 0 || n != after - p) {
    return 0;
  }
  __ns_display_name(s, name, origin);
  *cursor = after;
  return 1;
}

static inline int __ns_quoted(struct __ns_text *s, const u_char **cursor,
                              const u_char *end) {
  const u_char *p = *cursor;
  __ns_string(s, "\"");
  if (p >= end || (size_t)*p >= (size_t)(end - p)) {
    __ns_string(s, "\"");
    return 0;
  }
  int n = *p++;
  while (n--) {
    if (*p == '"' || *p == '\\' || *p == '\n') {
      __ns_string(s, "\\");
    }
    __ns_append(s, (const char *)p, 1);
    p++;
  }
  __ns_string(s, "\"");
  *cursor = p;
  return 1;
}

static inline void __ns_hex_byte(struct __ns_text *s, unsigned b, int upper) {
  const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
  char text[2];
  text[0] = digits[b >> 4];
  text[1] = digits[b & 15];
  __ns_append(s, text, 2);
}

/* Unknown and malformed records have distinct presentation annotations. */
static inline void __ns_record_dump(struct __ns_text *s, const u_char *p,
                                    const u_char *end, int unknown, size_t size) {
  __ns_string(s, "\\# ");
  __ns_number(s, (unsigned)(end - p));
  if (size) {
    __ns_string(s, " (");
  }
  __ns_string(s, unknown ? "\t; unknown RR type" : "\t; RR format error");
  while (p < end && !s->failed) {
    int count = end - p < 16 ? (int)(end - p) : 16;
    __ns_string(s, "\n\t");
    if (s->failed) {
      return;
    }
    size_t start = s->used - 2;
    for (int i = 0; i < count; i++) {
      if (i) {
        __ns_string(s, " ");
      }
      __ns_hex_byte(s, p[i], 0);
    }
    if (count < 16) {
      __ns_string(s, " )");
      __ns_column(s, start, 48, 0);
    } else {
      __ns_string(s, " ");
    }
    __ns_string(s, "; ");
    for (int i = 0; i < count; i++) {
      char c = p[i] >= 32 && p[i] < 127 ? p[i] : '.';
      __ns_append(s, &c, 1);
    }
    p += count;
  }
}

static inline void __ns_soa_times(struct __ns_text *s, const u_char *p) {
  static const char *labels[] = {"serial", "refresh", "retry", "expiry", "minimum"};
  for (int i = 0; i < 5; i++) {
    __ns_string(s, "\t\t\t\t\t");
    size_t start = s->used;
    unsigned value = ns_get32(p + i * 4);
    if (i) {
      char ttl[48];
      ns_format_ttl(value, ttl, sizeof ttl);
      __ns_string(s, ttl);
    } else {
      __ns_number(s, value);
    }
    if (i == 4) {
      __ns_string(s, " )");
    }
    __ns_column(s, start, 16, 0);
    __ns_string(s, "; ");
    __ns_string(s, labels[i]);
    __ns_string(s, "\n");
  }
}

#include <__resolver_rdata.h>

static inline int ns_sprintrrf(const u_char *msg, size_t length, const char *name,
                               ns_class cls, ns_type type, u_long ttl,
                               const u_char *data, size_t size, const char *context,
                               const char *origin, char *buf, size_t capacity) {
  struct __ns_text output = {buf, capacity, 0, 0};
  struct __ns_text *s = &output;
  if (!context || ns_samename(context, name) != 1) {
    __ns_display_name(s, name, origin);
  }
  int spaces = __ns_column(s, 0, 24, 0);
  if (s->failed) {
    return -1;
  }
  size_t start = s->used;
  int n = ns_format_ttl(ttl, buf + start, capacity - start);
  if (n < 0) {
    return -1;
  }
  s->used += n;
  char heading[32];
  snprintf(heading, sizeof heading, " %s %s", __p_class(cls), __p_type(type));
  __ns_string(s, heading);
  __ns_column(s, start, 16, spaces);
  if (s->failed) {
    return -1;
  }
  const u_char *p = data, *end = data + size;
  int names = 0, numbers = 0, strings = 0;
  switch ((int)type) {
  case ns_t_a:
  case ns_t_aaaa:
    if (size != (type == ns_t_a ? 4 : 16)) {
      goto malformed;
    }
    /* inet_ntop preserves the prefix on ENOSPC, and the result is its length. */
    if (inet_ntop(type == ns_t_a ? AF_INET : AF_INET6, p, buf + s->used,
                  capacity - s->used < INET6_ADDRSTRLEN ? capacity - s->used
                                                        : INET6_ADDRSTRLEN)) {
      s->used += strlen(buf + s->used);
    }
    break;
  case ns_t_ns:
  case ns_t_cname:
  case 7:
  case 8:
  case 9:
  case ns_t_ptr:
  case 39:
    names = 1;
    break;
  case ns_t_soa:
  case 14:
  case 17:
    names = 2;
    break;
  case ns_t_mx:
  case 18:
  case 21:
  case 36:
    numbers = 1;
    names = 1;
    break;
  case 26:
    numbers = 1;
    names = 2;
    break;
  case ns_t_srv:
    numbers = 3;
    names = 1;
    break;
  case 35:
    numbers = 2;
    strings = 3;
    names = 1;
    break;
  case 13:
  case 20:
    strings = 2;
    break;
  case 19:
    strings = 1;
    break;
  case ns_t_txt:
  case 99:
    while (p < end && !s->failed) {
      if (p != data) {
        __ns_string(s, " ");
      }
      if (!__ns_quoted(s, &p, end)) {
        goto malformed;
      }
    }
    break;
  case 22: {
    char nsap[640];
    __ns_string(s, inet_nsap_ntoa(size > 255 ? 255 : (int)size, p, nsap));
    break;
  }
  case 29: {
    if (size < 16) {
      goto malformed;
    }
    char loc[160];
    __ns_string(s, __loc_ntoa(p, loc, sizeof loc));
    break;
  }
  case 41:
    __ns_number(s, cls);
    __ns_string(s, " bytes");
    break;
  case 43:
  case 44:
  case 32769:
    if (size < (type == 44 ? 2 : 4)) {
      goto malformed;
    }
    if (type != 44) {
      __ns_number(s, ns_get16(p));
      __ns_string(s, " ");
      p += 2;
    }
    __ns_number(s, *p++);
    __ns_string(s, " ");
    __ns_number(s, *p++);
    __ns_string(s, " ");
    while (p < end && !s->failed) {
      __ns_hex_byte(s, *p++, 1);
    }
    break;
  case 11:
  case 24:
  case 25:
  case 30:
  case 37:
  case 38:
  case 45:
  case 46:
  case 47:
  case 48:
  case 49:
  case 50:
  case 51:
  case 55:
  case 249:
  case 250:
    __ns_record_data(s, msg, length, name, type, p, size, origin);
    break;
  default:
    __ns_record_dump(s, p, end, 1, size);
    break;
  }
  if ((size_t)(numbers * 2) > size) {
    goto malformed;
  }
  for (int i = 0; i < numbers; i++) {
    __ns_number(s, ns_get16(p));
    __ns_string(s, " ");
    p += 2;
  }
  for (int i = 0; i < strings; i++) {
    if (i) {
      __ns_string(s, " ");
    }
    if (i && type == 20 && p == end) {
      break;
    }
    if (!__ns_quoted(s, &p, end)) {
      goto malformed;
    }
  }
  for (int i = 0; i < names; i++) {
    if (i || strings) {
      __ns_string(s, " ");
    }
    if (!__ns_target(s, msg, length, &p, end, origin)) {
      goto malformed;
    }
  }
  if (type == ns_t_soa) {
    __ns_string(s, " (\n");
    if (end - p < 20) {
      goto malformed;
    }
    __ns_soa_times(s, p);
  }
  return s->failed ? -1 : (int)s->used;
malformed:
  __ns_record_dump(s, p, end, 0, size);
  return s->failed ? -1 : (int)s->used;
}

static inline int ns_sprintrr(const ns_msg *msg, const ns_rr *rr, const char *context,
                              const char *origin, char *buf, size_t capacity) {
  return ns_sprintrrf(ns_msg_base(*msg), ns_msg_size(*msg), ns_rr_name(*rr),
                      ns_rr_class(*rr), ns_rr_type(*rr), ns_rr_ttl(*rr),
                      ns_rr_rdata(*rr), ns_rr_rdlen(*rr), context, origin, buf,
                      capacity);
}
#endif
