/* Helpers for statically typed encoding/json calls. Keep structural bytes
 * together and leave character escaping and number formatting to Go. */
static void go_json_append(GoBytes *b, const char *text, int64_t n) {
  if (n > b->c - b->n) {
    int64_t room = b->c ? 2 * b->c : 128;
    if (room < b->n + n) {
      room = b->n + n;
    }
    uint8_t *p = go_new_plain(room);
    go_copy(p, b->p, b->n);
    b->p = p;
    b->c = room;
  }
  go_copy(b->p + b->n, text, n);
  b->n += n;
}

/* Recognize an exact, unescaped record layout before allocating a result.
 * Keep the input immutable. A string in the result owns its own bytes. */
typedef struct {
  uint8_t *p;
  int64_t n;
} GoJSON;

static inline bool go_json_byte(GoJSON *s, uint8_t c) {
  if (!s->n || *s->p != c) {
    return false;
  }
  s->p++;
  s->n--;
  return true;
}

static inline bool go_json_literal(GoJSON *s, const char *p, int64_t n) {
  if (s->n < n || memcmp(s->p, p, n)) {
    return false;
  }
  s->p += n;
  s->n -= n;
  return true;
}

static bool go_json_string(GoJSON *s, GoString *dst) {
  if (!go_json_byte(s, '"')) {
    return false;
  }
  int64_t i = 0;
  const uint64_t ones = UINT64_C(0x0101010101010101);
  /* Stop at non-ASCII, controls, quotes or escapes. A borrow can only
   * move the stop earlier. The byte loop decides the actual boundary. */
  while (s->n - i >= 8) {
    uint64_t x;
    memcpy(&x, s->p + i, 8);
    if ((x | (x - 32 * ones) | ((x ^ (34 * ones)) - ones) |
         ((x ^ (92 * ones)) - ones)) &
        (128 * ones)) {
      break;
    }
    i += 8;
  }
  for (; i < s->n; i++) {
    uint8_t c = s->p[i];
    if (c == '"') {
      if (dst) {
        *dst = go_text_of_bytes((GoBytes){s->p, i, i});
      }
      s->p += i + 1;
      s->n -= i + 1;
      return true;
    }
    if (c < 32 || c >= 128 || c == '\\') {
      return false;
    }
  }
  return false;
}

static bool go_json_integer(GoJSON *s, bool sign, uint64_t max, uint64_t *dst) {
  bool neg = sign && go_json_byte(s, '-');
  if (!s->n || *s->p < '0' || *s->p > '9') {
    return false;
  }
  uint64_t n = 0, limit = max + neg;
  do {
    unsigned digit = *s->p - '0';
    if (n > limit / 10 || (n == limit / 10 && digit > limit % 10)) {
      return false;
    }
    n = n * 10 + digit;
    s->p++;
    s->n--;
  } while (n && s->n && *s->p >= '0' && *s->p <= '9');
  *dst = neg ? 0 - n : n;
  return true;
}
