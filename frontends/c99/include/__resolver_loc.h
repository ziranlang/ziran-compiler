#ifndef ZIRAN_C99_RESOLVER_LOC_H
#define ZIRAN_C99_RESOLVER_LOC_H

/* RFC 1876 stores angles as milliseconds of arc and distances as centimetres.
 * Read fixed-point fields without rounding through a floating point value. */
static inline void __c_loc_space(const char **text) {
  while (isspace((unsigned char)**text)) {
    (*text)++;
  }
}

static inline uint32_t __c_loc_number(const char **text, unsigned scale) {
  const char *p = *text;
  uint32_t n = 0;
  while (isdigit((unsigned char)*p)) {
    n = n * 10 + (*p++ - '0');
  }
  if (scale > 1 && *p == '.') {
    ++p;
    while (isdigit((unsigned char)*p)) {
      if (scale > 1) {
        n = n * 10 + (*p - '0');
        scale /= 10;
      }
      ++p;
    }
  }
  *text = p;
  return n * scale;
}

static inline int __c_loc_axis(const char **text, uint32_t *value) {
  __c_loc_space(text);
  if (!isdigit((unsigned char)**text)) {
    return 0;
  }
  uint32_t angle = __c_loc_number(text, 1) * 3600000u;
  __c_loc_space(text);
  if (isdigit((unsigned char)**text)) {
    angle += __c_loc_number(text, 1) * 60000u;
    __c_loc_space(text);
    if (isdigit((unsigned char)**text)) {
      angle += __c_loc_number(text, 1000);
      __c_loc_space(text);
    }
  }
  int dir = toupper((unsigned char)**text);
  if (dir != 'N' && dir != 'S' && dir != 'E' && dir != 'W') {
    return 0;
  }
  (*text)++;
  *value = (dir == 'S' || dir == 'W') ? 0x80000000u - angle : 0x80000000u + angle;
  return dir == 'N' || dir == 'S' ? 1 : 2;
}

static inline uint32_t __c_loc_distance(const char **text) {
  uint32_t n = __c_loc_number(text, 100);
  while (**text && !isspace((unsigned char)**text)) {
    (*text)++;
  }
  __c_loc_space(text);
  return n;
}

static inline int __loc_aton(const char *text, u_char *packet) {
  uint32_t first, second;
  int a = __c_loc_axis(&text, &first);
  int b = __c_loc_axis(&text, &second);
  if (!a || !b || a == b) {
    return 0;
  }
  __c_loc_space(&text);
  int negative = *text == '-';
  if (negative || *text == '+') {
    ++text;
  }
  uint32_t altitude = __c_loc_distance(&text);
  u_char precision[3] = {0x12, 0x16, 0x13};
  for (int i = 0; i < 3 && *text; i++) {
    uint32_t cm = __c_loc_distance(&text);
    unsigned exponent = 0;
    while (cm >= 10 && exponent < 9) {
      cm /= 10;
      ++exponent;
    }
    precision[i] = (cm << 4) | exponent;
  }
  packet[0] = 0;
  memcpy(packet + 1, precision, 3);
  ns_put32(a == 1 ? first : second, packet + 4);
  ns_put32(a == 2 ? first : second, packet + 8);
  ns_put32(negative ? 10000000u - altitude : 10000000u + altitude, packet + 12);
  return 16;
}

static inline void __c_loc_angle(char *buf, uint32_t position, char positive,
                                 char negative) {
  int below = position < 0x80000000u;
  uint32_t n = below ? 0x80000000u - position : position - 0x80000000u;
  snprintf(buf, 32, "%u %02u %02u.%03u %c", n / 3600000u, n / 60000u % 60,
           n / 1000u % 60, n % 1000u, below ? negative : positive);
}

static inline void __c_loc_precision(char *buf, unsigned field) {
  unsigned cm = (field >> 4) % 10;
  for (unsigned i = (field & 15) % 10; i; i--) {
    cm *= 10;
  }
  snprintf(buf, 24, "%u.%02um", cm / 100, cm % 100);
}

static inline const char *__loc_ntoa(const u_char *packet, char *text,
                                     size_t capacity) {
  if (packet[0]) {
    snprintf(text, capacity, "; error: unknown LOC RR version");
    return text;
  }
  char lat[32], lon[32], size[24], horizontal[24], vertical[24];
  __c_loc_angle(lat, ns_get32(packet + 4), 'N', 'S');
  __c_loc_angle(lon, ns_get32(packet + 8), 'E', 'W');
  __c_loc_precision(size, packet[1]);
  __c_loc_precision(horizontal, packet[2]);
  __c_loc_precision(vertical, packet[3]);
  uint32_t height = ns_get32(packet + 12);
  int below = height < 10000000u;
  unsigned cm = below ? 10000000u - height : height - 10000000u;
  snprintf(text, capacity, "%s %s %s%u.%02um %s %s %s", lat, lon, below ? "-" : "",
           cm / 100, cm % 100, size, horizontal, vertical);
  return text;
}
#endif
