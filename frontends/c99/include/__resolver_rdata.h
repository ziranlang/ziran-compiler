#ifndef ZIRAN_NS_RECORD_DATA_H
#define ZIRAN_NS_RECORD_DATA_H
#include <__resolver_encoding.h>
#include <time.h>

static inline void __ns_encoded(struct __ns_text *s, const u_char *p, size_t size,
                                int hip) {
  int split = size > 9 && !hip;
  if (split) {
    __ns_string(s, " (");
  }
  while (size && !s->failed) {
    size_t chunk = size > 36 ? 36 : size;
    char block[49];
    if (__b64_ntop(p, chunk, block, sizeof block) < 0) {
      s->failed = 1;
      return;
    }
    if (split) {
      __ns_string(s, "\n\t\t");
    } else if (!hip) {
      __ns_string(s, " ");
    }
    __ns_string(s, block);
    p += chunk;
    size -= chunk;
  }
  if (split) {
    __ns_string(s, " )");
  }
}

/* NSEC3 uses the extended hex alphabet, without trailing '=' padding. */
static inline void __ns_base32_hex(struct __ns_text *s, const u_char *p, int count) {
  const char *digits = "0123456789ABCDEFGHIJKLMNOPQRSTUV";
  unsigned acc = 0, bits = 0;
  for (int i = 0; i < count; i++) {
    acc = (acc << 8) | p[i];
    bits += 8;
    while (bits >= 5) {
      bits -= 5;
      __ns_append(s, digits + ((acc >> bits) & 31), 1);
    }
  }
  if (bits) {
    __ns_append(s, digits + ((acc << (5 - bits)) & 31), 1);
  }
}

static inline void __ns_timestamp(struct __ns_text *s, const u_char *p) {
  time_t stamp = ns_get32(p);
  struct tm tm;
  char date[32];
  if (!__c_gmtime(&stamp, &tm) || !strftime(date, sizeof date, "%Y%m%d%H%M%S", &tm)) {
    s->failed = 1;
    return;
  }
  __ns_string(s, date);
  __ns_string(s, " ");
}

static inline void __ns_bitmap(struct __ns_text *s, const u_char *p, size_t size,
                               int base, int ports) {
  int count = 0;
  for (size_t i = 0; i < size && !s->failed; i++) {
    for (int j = 0; j < 8; j++) {
      if (!(p[i] & (0x80 >> j))) {
        continue;
      }
      int n = base + (int)(i * 8) + j;
      if (ports) {
        if (count++ % 10 == 0) {
          __ns_string(s, "\n\t\t\t\t");
        }
        __ns_number(s, n);
        __ns_string(s, " ");
      } else {
        __ns_string(s, " ");
        __ns_string(s, __p_type(n));
      }
    }
  }
}

static inline int __ns_windows(struct __ns_text *s, const u_char *p,
                               const u_char *end) {
  while (end - p >= 2 && !s->failed) {
    int window = p[0], count = p[1];
    p += 2;
    if (count > 32) {
      return 0;
    }
    if (count > end - p) {
      count = (int)(end - p);
    }
    __ns_bitmap(s, p, count, window * 256, 0);
    p += count;
  }
  return 1;
}

static inline int __ns_label_count(const char *name) {
  int n = 0;
  for (const char *p = name; *p; p++) {
    if (*p == '\\' && p[1]) {
      p++;
    } else if (*p == '.') {
      n++;
    }
  }
  return n + (*name && name[strlen(name) - 1] != '.');
}

static inline void __ns_record_data(struct __ns_text *s, const u_char *msg,
                                    size_t length, const char *name, int type,
                                    const u_char *data, size_t size,
                                    const char *origin) {
  const u_char *p = data, *end = p + size;
  char address[INET6_ADDRSTRLEN];
  switch (type) {
  case 11: { /* WKS */
    if (size < 5) {
      goto malformed;
    }
    inet_ntop(AF_INET, p, address, sizeof address);
    __ns_string(s, address);
    __ns_string(s, " ");
    __ns_number(s, p[4]);
    __ns_string(s, " ( ");
    __ns_bitmap(s, p + 5, size - 5, 0, 1);
    __ns_string(s, ")");
    break;
  }
  case 24:
  case 46: { /* SIG and RRSIG */
    if (size < 18) {
      goto malformed;
    }
    __ns_string(s, __p_type(ns_get16(p)));
    __ns_string(s, " ");
    __ns_number(s, p[2]);
    __ns_string(s, " ");
    __ns_number(s, p[3]);
    __ns_string(s, " ");
    __ns_number(s, ns_get32(p + 4));
    __ns_string(s, " ");
    p += 8;
    if (data[3] > __ns_label_count(name)) {
      goto malformed;
    }
    __ns_timestamp(s, p);
    __ns_timestamp(s, p + 4);
    __ns_number(s, ns_get16(p + 8));
    __ns_string(s, " ");
    p += 10;
    if (!__ns_target(s, msg, length, &p, end, origin)) {
      goto malformed;
    }
    __ns_encoded(s, p, end - p, 0);
    break;
  }
  case 25:
  case 48: /* Bionic prints a zero key tag in the presentation text. */
    if (size < 4) {
      goto malformed;
    }
    __ns_string(s, "0x");
    __ns_hex_byte(s, p[0], 0);
    __ns_hex_byte(s, p[1], 0);
    __ns_string(s, " ");
    __ns_number(s, p[2]);
    __ns_string(s, " ");
    __ns_number(s, p[3]);
    __ns_encoded(s, p + 4, size - 4, 0);
    __ns_string(s, " ; key_tag= 0");
    break;
  case 30:
  case 47:
    if (!__ns_target(s, msg, length, &p, end, origin)) {
      goto malformed;
    }
    if (type == 30) {
      __ns_bitmap(s, p, end - p, 0, 0);
    } else if (!__ns_windows(s, p, end)) {
      goto malformed;
    }
    break;
  case 37:
    if (size < 5) {
      goto malformed;
    }
    __ns_number(s, ns_get16(p));
    __ns_string(s, " ");
    __ns_number(s, ns_get16(p + 2));
    __ns_string(s, " ");
    __ns_number(s, p[4]);
    __ns_string(s, " ");
    __ns_encoded(s, p + 5, size - 5, 0);
    break;
  case 38: { /* A6 suffix and optional prefix name */
    if (!size || *p > 128) {
      goto malformed;
    }
    unsigned prefix = *p++, skip = prefix / 8;
    __ns_number(s, prefix);
    __ns_string(s, " ");
    if (prefix < 128) {
      u_char bytes[16] = {0};
      if (p == end) {
        goto malformed;
      }
      size_t count = 16 - skip;
      if (count > (size_t)(end - p)) {
        count = end - p;
      }
      memcpy(bytes + skip, p, count);
      p += count;
      inet_ntop(AF_INET6, bytes, address, sizeof address);
      __ns_string(s, address);
      if (prefix) {
        __ns_string(s, " ");
      }
    }
    if (prefix && (p == end || !__ns_target(s, msg, length, &p, end, origin))) {
      goto malformed;
    }
    break;
  }
  case 45: {
    if (size < 3) {
      goto malformed;
    }
    for (int i = 0; i < 3; i++) {
      __ns_number(s, *p++);
      __ns_string(s, " ");
    }
    if (data[1] == 0) {
      __ns_string(s, ".");
    } else if (data[1] == 3) {
      if (!__ns_target(s, msg, length, &p, end, origin)) {
        goto malformed;
      }
    } else {
      int n = data[1] == 1 ? 4 : 16;
      if (data[1] > 3 || end - p < n) {
        goto malformed;
      }
      inet_ntop(n == 4 ? AF_INET : AF_INET6, p, address, sizeof address);
      __ns_string(s, address);
      p += n;
    }
    __ns_encoded(s, p, end - p, 0);
    break;
  }
  case 49:
    __ns_encoded(s, p, size, 0);
    break;
  case 50:
  case 51: {
    if (size < 5) {
      goto malformed;
    }
    __ns_number(s, p[0]);
    __ns_string(s, " ");
    __ns_number(s, p[1]);
    __ns_string(s, " ");
    __ns_number(s, ns_get16(p + 2));
    __ns_string(s, " ");
    p += 4;
    int salt = *p++;
    if (end - p < salt) {
      goto malformed;
    }
    if (!salt) {
      __ns_string(s, "-");
    }
    for (int i = 0; i < salt; i++) {
      __ns_hex_byte(s, *p++, 1);
    }
    if (type == 51) {
      break;
    }
    if (p == end) {
      goto malformed;
    }
    int count = *p++;
    if (end - p < count) {
      goto malformed;
    }
    __ns_string(s, " ");
    __ns_base32_hex(s, p, count);
    p += count;
    if (!__ns_windows(s, p, end)) {
      goto malformed;
    }
    break;
  }
  case 55: {
    if (size < 4) {
      goto malformed;
    }
    int hit = p[0], key = ns_get16(p + 2);
    if (size < 4u + hit + key) {
      goto malformed;
    }
    __ns_string(s, "( ");
    __ns_number(s, p[1]);
    __ns_string(s, " ");
    p += 4;
    for (int i = 0; i < hit; i++) {
      __ns_hex_byte(s, *p++, 1);
    }
    __ns_string(s, "\n\t\t\t\t\t");
    __ns_encoded(s, p, key, 1);
    p += key;
    while (p < end && !s->failed) {
      __ns_string(s, "\n\t\t\t\t\t");
      if (!__ns_target(s, msg, length, &p, end, origin)) {
        goto malformed;
      }
    }
    __ns_string(s, " )");
    break;
  }
  case 249:
  case 250:
    if (!__ns_target(s, msg, length, &p, end, origin)) {
      goto malformed;
    }
    __ns_string(s, " ");
    if (type == 249) {
      if (end - p < 14) {
        goto malformed;
      }
      __ns_timestamp(s, p);
      __ns_timestamp(s, p + 4);
      p += 8;
      for (int i = 0; i < 3; i++) {
        __ns_number(s, ns_get16(p));
        __ns_string(s, " ");
        p += 2;
      }
    } else {
      if (end - p < 14) {
        goto malformed;
      }
      int mac = ns_get16(p + 8);
      if (end - p < 14 + mac) {
        goto malformed;
      }
      __ns_number(s, ns_get16(p + 12 + mac));
    }
    break;
  }
  return;
malformed:
  __ns_record_dump(s, p, end, 0, size);
}
#endif
