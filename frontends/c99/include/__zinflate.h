#ifndef ZIRAN_C_ZINFLATE_H
#define ZIRAN_C_ZINFLATE_H

/* z_stream exposes the current input and output buffers. Keep the bit cursor,
 * active code tables and partially delivered match between calls. */
enum __c_iphase {
  __C_I_HEAD,
  __C_I_FLAGS,
  __C_I_TIME,
  __C_I_OS,
  __C_I_EXTRA_LENGTH,
  __C_I_EXTRA,
  __C_I_NAME,
  __C_I_COMMENT,
  __C_I_HCRC,
  __C_I_ID,
  __C_I_DICT,
  __C_I_BOUNDARY,
  __C_I_BLOCK,
  __C_I_STORED,
  __C_I_COPY,
  __C_I_DYNAMIC,
  __C_I_CODE,
  __C_I_BYTE,
  __C_I_LENGTH,
  __C_I_DISTANCE,
  __C_I_BACK,
  __C_I_MATCH,
  __C_I_CHECK,
  __C_I_SIZE,
  __C_I_END,
  __C_I_ERROR,
  __C_I_SYNC
};

struct __c_inflater {
  struct internal_state base;
  z_streamp owner;
  int wrap, bits, validate, gzip, phase, last, flags, mark;
  gz_headerp header;
  unsigned hold, count, check, index, length, back, extra, delivered, codes, used, pos;
  __c_zip_Huffman literal, distance;
  unsigned table_bits, table_count, table_size;
  /* 14 header bits, 19 three-bit lengths, at most 316 code lengths
   * with a seven-bit symbol and seven extra bits each. */
  Bytef table[576];
  Bytef *history;
};

static inline struct __c_inflater *__c_decoder(z_streamp s) {
  if (!s || !s->state || s->state->encoder || s->state->window || !s->zalloc ||
      !s->zfree) {
    return NULL;
  }
  struct __c_inflater *d = (struct __c_inflater *)s->state;
  return d->owner == s ? d : NULL;
}

static inline int inflateResetKeep(z_streamp s) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  s->total_in = s->total_out = 0;
  s->msg = NULL;
  if (d->wrap) {
    s->adler = d->wrap & 1;
  }
  d->phase = d->wrap ? __C_I_HEAD : __C_I_BLOCK;
  d->mark = -1;
  d->validate = d->wrap != 0;
  d->header = NULL;
  d->gzip = d->last = d->flags = 0;
  d->hold = d->count = d->codes = d->check = d->index = d->table_size = 0;
  return Z_OK;
}

static inline int inflateReset(z_streamp s) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  d->used = d->pos = 0;
  return inflateResetKeep(s);
}

static inline int inflateReset2(z_streamp s, int bits) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d || bits < -15 || bits > 47) {
    return Z_STREAM_ERROR;
  }
  int wrap = bits < 0 ? 0 : 1 + (bits >> 4);
  if (bits < 0) {
    bits = -bits;
  } else {
    bits &= 15;
  }
  if (bits && bits < 8) {
    return Z_STREAM_ERROR;
  }
  if (d->history && d->bits != bits) {
    s->zfree(s->opaque, d->history);
    d->history = NULL;
  }
  d->wrap = wrap;
  d->bits = bits;
  return inflateReset(s);
}

static inline int inflateEnd(z_streamp s) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  if (d->history) {
    s->zfree(s->opaque, d->history);
  }
  s->zfree(s->opaque, d);
  s->state = NULL;
  return Z_OK;
}

static inline int inflateInit2_(z_streamp s, int bits, const char *version, int size) {
  if (!version || *version != ZLIB_VERSION[0] || size != sizeof(z_stream)) {
    return Z_VERSION_ERROR;
  }
  if (!s) {
    return Z_STREAM_ERROR;
  }
  s->msg = NULL;
  if (!s->zalloc) {
    s->zalloc = __c_zalloc;
    s->opaque = NULL;
  }
  if (!s->zfree) {
    s->zfree = __c_zfree;
  }
  struct __c_inflater *d = s->zalloc(s->opaque, 1, sizeof *d);
  s->state = NULL;
  if (!d) {
    return Z_MEM_ERROR;
  }
  memset(d, 0, sizeof *d);
  d->owner = s;
  s->state = &d->base;
  int r = inflateReset2(s, bits);
  if (r) {
    inflateEnd(s);
  }
  return r;
}

static inline int inflateInit_(z_streamp s, const char *version, int size) {
  return inflateInit2_(s, 15, version, size);
}

#define inflateInit(s) inflateInit_((s), ZLIB_VERSION, sizeof(z_stream))
#define inflateInit2(s, b) inflateInit2_((s), (b), ZLIB_VERSION, sizeof(z_stream))

static inline int inflateCopy(z_streamp dest, z_streamp src) {
  struct __c_inflater *d = __c_decoder(src);
  if (!d || !dest || dest == src) {
    return Z_STREAM_ERROR;
  }
  struct __c_inflater *copy = src->zalloc(src->opaque, 1, sizeof *copy);
  if (!copy) {
    return Z_MEM_ERROR;
  }
  memcpy(copy, d, sizeof *copy);
  if (d->history) {
    copy->history = src->zalloc(src->opaque, 1, 1u << d->bits);
    if (!copy->history) {
      src->zfree(src->opaque, copy);
      return Z_MEM_ERROR;
    }
    memcpy(copy->history, d->history, 1u << d->bits);
  }
  *dest = *src;
  dest->state = &copy->base;
  copy->owner = dest;
  return Z_OK;
}

static inline int __c_ihistory(z_streamp s, struct __c_inflater *d, const Bytef *p,
                               unsigned n) {
  unsigned size = 1u << d->bits;
  if (!d->history) {
    d->history = s->zalloc(s->opaque, 1, size);
    if (!d->history) {
      return Z_MEM_ERROR;
    }
  }
  if (n >= size) {
    memcpy(d->history, p + n - size, size);
    d->pos = 0;
    d->used = size;
    return Z_OK;
  }
  unsigned first = size - d->pos;
  if (first > n) {
    first = n;
  }
  if (first) {
    memcpy(d->history + d->pos, p, first);
  }
  if (n > first) {
    memcpy(d->history, p + first, n - first);
  }
  d->pos = (d->pos + n) & (size - 1);
  d->used += n;
  if (d->used > size) {
    d->used = size;
  }
  return Z_OK;
}

static inline int inflateGetDictionary(z_streamp s, Bytef *p, uInt *n) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  if (n) {
    *n = d->used;
  }
  if (p && d->used) {
    if (d->used > d->pos) {
      memcpy(p, d->history + d->pos, d->used - d->pos);
    }
    if (d->pos) {
      memcpy(p + d->used - d->pos, d->history, d->pos);
    }
  }
  return Z_OK;
}

static inline int inflateSetDictionary(z_streamp s, const Bytef *p, uInt n) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d || (n && !p) || (d->wrap && d->phase != __C_I_DICT)) {
    return Z_STREAM_ERROR;
  }
  if (d->wrap && adler32(1, p, n) != s->adler) {
    return Z_DATA_ERROR;
  }
  int r = __c_ihistory(s, d, p, n);
  if (!r && d->phase == __C_I_DICT) {
    d->phase = __C_I_BOUNDARY;
  }
  return r;
}

static inline int inflatePrime(z_streamp s, int n, int value) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  if (n < 0) {
    d->hold = d->count = 0;
    return Z_OK;
  }
  if (n > 16 || d->count + n > 32) {
    return Z_STREAM_ERROR;
  }
  if (n) {
    d->hold |= ((unsigned)value & ((1u << n) - 1)) << d->count;
  }
  d->count += n;
  return Z_OK;
}

static inline int inflateGetHeader(z_streamp s, gz_headerp h) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d || !(d->wrap & 2) || !h) {
    return Z_STREAM_ERROR;
  }
  d->header = h;
  h->done = 0;
  return Z_OK;
}

static inline int inflateValidate(z_streamp s, int enable) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  d->validate = enable && d->wrap;
  return Z_OK;
}

static inline int inflateUndermine(z_streamp s, int enable) {
  (void)enable;
  /* The Android build always rejects attempts to relax distance checks. */
  return __c_decoder(s) ? Z_DATA_ERROR : Z_STREAM_ERROR;
}

static inline long inflateMark(z_streamp s) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d) {
    return -65536;
  }
  long low = d->phase == __C_I_COPY    ? d->length
             : d->phase == __C_I_MATCH ? d->delivered
                                       : 0;
  return 65536L * d->mark + low;
}

static inline unsigned long inflateCodesUsed(z_streamp s) {
  struct __c_inflater *d = __c_decoder(s);
  return d ? d->codes : (unsigned long)-1;
}

static inline int inflateSyncPoint(z_streamp s) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  return d->phase == __C_I_STORED && !d->count;
}

static inline unsigned __c_itake(struct __c_inflater *d, unsigned n) {
  unsigned v = d->hold;
  if (n == 32) {
    d->hold = 0;
  } else {
    v &= (1u << n) - 1;
    d->hold >>= n;
  }
  d->count -= n;
  return v;
}

static inline int __c_ineed(z_streamp s, struct __c_inflater *d, unsigned n) {
  while (d->count < n) {
    if (!s->avail_in) {
      return 0;
    }
    d->hold |= (unsigned)*s->next_in++ << d->count;
    s->avail_in--;
    d->count += 8;
  }
  return 1;
}

static inline int inflateSync(z_streamp s) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d || (s->avail_in && !s->next_in)) {
    return Z_STREAM_ERROR;
  }
  if (!s->avail_in && d->count < 8) {
    return Z_BUF_ERROR;
  }
  if (d->phase != __C_I_SYNC) {
    d->phase = __C_I_SYNC;
    d->index = 0;
    __c_itake(d, d->count & 7);
  }
  while (d->index < 4) {
    if (d->count < 8) {
      if (!s->avail_in) {
        return Z_DATA_ERROR;
      }
      s->total_in++;
      __c_ineed(s, d, 8);
    }
    unsigned c = __c_itake(d, 8);
    if (c == (d->index < 2 ? 0 : 255)) {
      d->index++;
    } else {
      d->index = c ? 0 : 4 - d->index;
    }
  }
  uLong in = s->total_in, out = s->total_out;
  int gzip = d->gzip;
  inflateReset(s);
  s->total_in = in;
  s->total_out = out;
  d->phase = __C_I_BLOCK;
  d->gzip = gzip;
  d->validate = 0;
  return Z_OK;
}

static inline int __c_ibad(z_streamp s, struct __c_inflater *d, const char *msg) {
  s->msg = (char *)msg;
  d->phase = __C_I_ERROR;
  return Z_DATA_ERROR;
}

static inline unsigned __c_iswap(unsigned x) {
  return (x >> 24) | ((x >> 8) & 65280) | ((x & 65280) << 8) | (x << 24);
}

static inline void __c_ihcrc(struct __c_inflater *d, unsigned v, unsigned n) {
  Bytef bytes[4];
  for (unsigned i = 0; i < n; i++) {
    bytes[i] = v >> (8 * i);
  }
  d->check = crc32(d->check, bytes, n);
}

/* Parse each optional gzip field in place. The caller can replace the input
 * buffer after any byte, including in the middle of a name or a comment. */
static inline int __c_iheader(z_streamp s, struct __c_inflater *d) {
  gz_headerp h = d->header;
  unsigned v;
  while (d->phase < __C_I_BOUNDARY) {
    switch (d->phase) {
    case __C_I_HEAD:
      if (!__c_ineed(s, d, 16)) {
        return Z_OK;
      }
      v = __c_itake(d, 16);
      if ((d->wrap & 2) && v == 0x8b1f) {
        d->gzip = 1;
        if (!d->bits) {
          d->bits = 15;
        }
        __c_ihcrc(d, v, 2);
        d->phase = __C_I_FLAGS;
        break;
      }
      if (h) {
        h->done = -1;
      }
      if (!(d->wrap & 1) || (((v & 255) << 8) + (v >> 8)) % 31) {
        return __c_ibad(s, d, "incorrect header check");
      }
      if ((v & 15) != 8) {
        return __c_ibad(s, d, "unknown compression method");
      }
      unsigned bits = 8 + ((v >> 4) & 15);
      if (bits > 15 || (d->bits && bits > d->bits)) {
        return __c_ibad(s, d, "invalid window size");
      }
      if (!d->bits) {
        d->bits = bits;
      }
      d->check = s->adler = 1;
      d->phase = (v & 8192) ? __C_I_ID : __C_I_BOUNDARY;
      break;
    case __C_I_ID:
      if (!__c_ineed(s, d, 32)) {
        return Z_OK;
      }
      s->adler = __c_iswap(__c_itake(d, 32));
      d->phase = __C_I_DICT;
      return Z_NEED_DICT;
    case __C_I_DICT:
      return Z_NEED_DICT;
    case __C_I_FLAGS:
      if (!__c_ineed(s, d, 16)) {
        return Z_OK;
      }
      v = __c_itake(d, 16);
      d->flags = v >> 8;
      if ((v & 255) != 8) {
        return __c_ibad(s, d, "unknown compression method");
      }
      if (d->flags & 224) {
        return __c_ibad(s, d, "unknown header flags set");
      }
      if (h) {
        h->text = d->flags & 1;
      }
      __c_ihcrc(d, v, 2);
      d->phase = __C_I_TIME;
      break;
    case __C_I_TIME:
      if (!__c_ineed(s, d, 32)) {
        return Z_OK;
      }
      v = __c_itake(d, 32);
      if (h) {
        h->time = v;
      }
      __c_ihcrc(d, v, 4);
      d->phase = __C_I_OS;
      break;
    case __C_I_OS:
      if (!__c_ineed(s, d, 16)) {
        return Z_OK;
      }
      v = __c_itake(d, 16);
      if (h) {
        h->xflags = v & 255;
        h->os = v >> 8;
      }
      __c_ihcrc(d, v, 2);
      d->phase = __C_I_EXTRA_LENGTH;
      break;
    case __C_I_EXTRA_LENGTH:
      if (!(d->flags & 4)) {
        if (h) {
          h->extra = NULL;
        }
        d->phase = __C_I_NAME;
        break;
      }
      if (!__c_ineed(s, d, 16)) {
        return Z_OK;
      }
      d->length = __c_itake(d, 16);
      if (h) {
        h->extra_len = d->length;
      }
      __c_ihcrc(d, d->length, 2);
      d->phase = __C_I_EXTRA;
      break;
    case __C_I_EXTRA:
      while (d->index < d->length) {
        if (!__c_ineed(s, d, 8)) {
          return Z_OK;
        }
        v = __c_itake(d, 8);
        __c_ihcrc(d, v, 1);
        if (h && h->extra && d->index < h->extra_max) {
          h->extra[d->index] = v;
        }
        d->index++;
      }
      d->index = 0;
      d->phase = __C_I_NAME;
      break;
    case __C_I_NAME:
    case __C_I_COMMENT: {
      int name = d->phase == __C_I_NAME;
      if (d->flags & (name ? 8 : 16)) {
        do {
          if (!__c_ineed(s, d, 8)) {
            return Z_OK;
          }
          v = __c_itake(d, 8);
          __c_ihcrc(d, v, 1);
          if (h && name && h->name && d->index < h->name_max) {
            h->name[d->index++] = v;
          }
          if (h && !name && h->comment && d->index < h->comm_max) {
            h->comment[d->index++] = v;
          }
        } while (v);
      } else if (h) {
        if (name) {
          h->name = NULL;
        } else {
          h->comment = NULL;
        }
      }
      d->index = 0;
      d->phase = name ? __C_I_COMMENT : __C_I_HCRC;
      break;
    }
    case __C_I_HCRC:
      if (d->flags & 2) {
        if (!__c_ineed(s, d, 16)) {
          return Z_OK;
        }
        v = __c_itake(d, 16);
        if (d->validate && v != (d->check & 65535)) {
          return __c_ibad(s, d, "header crc mismatch");
        }
      }
      if (h) {
        h->hcrc = (d->flags >> 1) & 1;
        h->done = 1;
      }
      d->check = s->adler = 0;
      d->phase = __C_I_BOUNDARY;
      break;
    }
  }
  return Z_OK;
}

/* Count Android's direct lookup slots from canonical code lengths. Each
 * prefix longer than the root table owns a second-level table. */
static inline unsigned __c_islots(const __c_zip_Huffman *t, unsigned root) {
  unsigned longest = 15, first = 1;
  while (longest && !t->count[longest]) {
    longest--;
  }
  if (!longest) {
    return 2;
  }
  while (!t->count[first]) {
    first++;
  }
  if (first > root) {
    root = first;
  }
  if (longest <= root) {
    return 1u << longest;
  }
  unsigned total = 1u << root, space = 1u << (longest - root), used = 0;
  for (unsigned n = root + 1; n <= longest; n++) {
    for (unsigned i = 0; i < t->count[n]; i++) {
      used += 1u << (longest - n);
      if (used == space) {
        total += 1u << (n - root);
        used = 0;
      }
    }
  }
  return total;
}

static inline size_t __c_istop(void *arg, const unsigned char **p) {
  (void)arg;
  (void)p;
  return 0;
}

/* The shared ZIP parser accepts callback input. On a split table retain just
 * the bounded header prefix, never a pointer into the previous caller buffer. */
static inline int __c_idynamic(z_streamp s, struct __c_inflater *d) {
  __c_zip_Inflate r;
  unsigned room = sizeof d->table - d->table_size;
  unsigned n = s->avail_in < room ? s->avail_in : room;
  if (n) {
    memcpy(d->table + d->table_size, s->next_in, n);
  }
  r.input = d->table;
  r.length = d->table_size + n;
  r.offset = 0;
  r.count = d->table_count;
  r.__c_zip_bits = d->table_bits;
  r.error = NULL;
  r.more = __c_istop;
  r.source = NULL;
  r.exhausted = 0;
  r.ring = d->table;
  int valid = __c_zip_dynamic(&r, &d->literal, &d->distance);
  if (!r.exhausted) {
    n = r.offset - d->table_size;
  }
  if (n) {
    s->next_in += n;
    s->avail_in -= n;
    d->table_size += n;
  }
  d->hold = r.__c_zip_bits;
  d->count = r.count;
  if (!valid) {
    if (r.exhausted && d->table_size < sizeof d->table) {
      return Z_OK;
    }
    return __c_ibad(s, d, r.error ? r.error : "invalid code lengths set");
  }
  d->table_size = 0;
  d->codes = __c_islots(&d->literal, 9) + __c_islots(&d->distance, 6);
  d->phase = __C_I_CODE;
  return Z_OK;
}

static inline void __c_ifixed(struct __c_inflater *d) {
  Bytef lens[320];
  for (unsigned i = 0; i < 320; i++) {
    lens[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : i < 288 ? 8 : 5;
  }
  __c_zip_tree(&d->literal, lens, 288, 1);
  __c_zip_tree(&d->distance, lens + 288, 32, 1);
}

/* Look ahead without dropping partial symbols. This keeps short input
 * resumable and leaves bytes after a completed stream in next_in. */
static inline int __c_isymbol(z_streamp s, struct __c_inflater *d,
                              const __c_zip_Huffman *t) {
  unsigned code = 0, first = 0, index = 0;
  for (unsigned n = 1; n <= 15; n++) {
    if (!__c_ineed(s, d, n)) {
      return -1;
    }
    code |= (d->hold >> (n - 1)) & 1;
    unsigned count = t->count[n];
    if (code >= first && code - first < count) {
      d->mark += n;
      __c_itake(d, n);
      return t->symbols[index + code - first];
    }
    index += count;
    first = (first + count) << 1;
    code <<= 1;
  }
  return -2;
}

static inline int __c_icodes(z_streamp s, struct __c_inflater *d, Bytef *start) {
  while (d->phase >= __C_I_CODE && d->phase <= __C_I_MATCH) {
    if (d->phase == __C_I_CODE) {
      d->mark = 0;
      int v = __c_isymbol(s, d, &d->literal);
      if (v == -1) {
        return Z_OK;
      }
      if (v < 0 || v > 285) {
        return __c_ibad(s, d, "invalid literal/length code");
      }
      if (v == 256) {
        d->mark = -1;
        d->phase = __C_I_BOUNDARY;
        break;
      }
      if (v < 256) {
        d->length = v;
        d->phase = __C_I_BYTE;
      } else {
        unsigned slot = v - 257;
        d->extra = slot < 8 || slot == 28 ? 0 : slot / 4 - 1;
        d->length = slot < 8     ? 3 + slot
                    : slot == 28 ? 258
                                 : 3 + ((4 + (slot & 3)) << d->extra);
        d->phase = __C_I_LENGTH;
      }
    }
    if (d->phase == __C_I_BYTE) {
      if (!s->avail_out) {
        return Z_OK;
      }
      *s->next_out++ = d->length;
      s->avail_out--;
      d->phase = __C_I_CODE;
    }
    if (d->phase == __C_I_LENGTH) {
      if (!__c_ineed(s, d, d->extra)) {
        return Z_OK;
      }
      d->length += __c_itake(d, d->extra);
      d->mark += d->extra;
      d->phase = __C_I_DISTANCE;
    }
    if (d->phase == __C_I_DISTANCE) {
      int v = __c_isymbol(s, d, &d->distance);
      if (v == -1) {
        return Z_OK;
      }
      if (v < 0 || v >= 30) {
        return __c_ibad(s, d, "invalid distance code");
      }
      d->extra = v < 4 ? 0 : v / 2 - 1;
      d->back = v < 4 ? 1 + v : 1 + ((2 + (v & 1)) << d->extra);
      d->phase = __C_I_BACK;
    }
    if (d->phase == __C_I_BACK) {
      if (!__c_ineed(s, d, d->extra)) {
        return Z_OK;
      }
      d->back += __c_itake(d, d->extra);
      d->mark += d->extra;
      d->phase = __C_I_MATCH;
      d->delivered = 0;
    }
    if (d->phase == __C_I_MATCH) {
      unsigned n = s->avail_out < d->length ? s->avail_out : d->length;
      if (!n) {
        return Z_OK;
      }
      unsigned here = s->next_out - start;
      if (d->back > here) {
        unsigned prior = d->back - here;
        if (prior > d->used) {
          return __c_ibad(s, d, "invalid distance too far back");
        }
        if (n > prior) {
          n = prior;
        }
        unsigned size = 1u << d->bits, pos = (d->pos - prior) & (size - 1);
        if (n > size - pos) {
          n = size - pos;
        }
        memcpy(s->next_out, d->history + pos, n);
      } else {
        ziran_zip_match(s->next_out, d->back, n);
      }
      s->next_out += n;
      s->avail_out -= n;
      d->length -= n;
      d->delivered += n;
      if (!d->length) {
        d->phase = __C_I_CODE;
      }
    }
  }
  return Z_OK;
}

static inline void __c_icheck(z_streamp s, struct __c_inflater *d, Bytef *start) {
  unsigned n = s->next_out - start;
  if (d->validate && n) {
    d->check = d->gzip ? crc32(d->check, start, n) : adler32(d->check, start, n);
    s->adler = d->check;
  }
}

static inline int inflate(z_streamp s, int flush) {
  struct __c_inflater *d = __c_decoder(s);
  if (!d || !s->next_out || (!s->next_in && s->avail_in)) {
    return Z_STREAM_ERROR;
  }
  unsigned input = s->avail_in, space = s->avail_out;
  Bytef *start = s->next_out, *unchecked = start;
  int r = Z_OK, tree = 0, stop = flush == Z_BLOCK || flush == Z_TREES;
  if (d->phase == __C_I_BOUNDARY) {
    if (d->wrap) {
      s->adler = d->check;
    }
    d->phase = __C_I_BLOCK;
  }
  for (;;) {
    if (d->phase < __C_I_BOUNDARY) {
      r = __c_iheader(s, d);
      if (r == Z_NEED_DICT) {
        return r;
      }
      if (r || d->phase != __C_I_BOUNDARY) {
        break;
      }
    }
    if (d->phase == __C_I_BOUNDARY) {
      if (stop) {
        break;
      }
      d->phase = __C_I_BLOCK;
    }
    if (d->phase == __C_I_BLOCK) {
      if (d->last) {
        __c_itake(d, d->count & 7);
        d->phase = d->wrap ? __C_I_CHECK : __C_I_END;
      } else {
        if (!__c_ineed(s, d, 3)) {
          if (d->wrap && !d->count && !s->total_out && !d->used) {
            d->phase = __C_I_BOUNDARY;
          }
          break;
        }
        d->last = __c_itake(d, 1);
        unsigned kind = __c_itake(d, 2);
        if (!kind) {
          __c_itake(d, d->count & 7);
          d->phase = __C_I_STORED;
        } else if (kind == 1) {
          __c_ifixed(d);
          d->phase = __C_I_CODE;
          tree = 1;
        } else if (kind == 2) {
          d->table_bits = d->hold;
          d->table_count = d->count;
          d->phase = __C_I_DYNAMIC;
        } else {
          r = __c_ibad(s, d, "invalid block type");
          break;
        }
      }
    }
    if (d->phase == __C_I_STORED) {
      if (!__c_ineed(s, d, 32)) {
        break;
      }
      d->length = __c_itake(d, 16);
      if ((d->length ^ __c_itake(d, 16)) != 65535) {
        r = __c_ibad(s, d, "invalid stored block lengths");
        break;
      }
      d->phase = __C_I_COPY;
      tree = 1;
    }
    if (d->phase == __C_I_DYNAMIC) {
      r = __c_idynamic(s, d);
      if (r || d->phase == __C_I_DYNAMIC) {
        break;
      }
      tree = 1;
    }
    if (tree && flush == Z_TREES) {
      break;
    }
    tree = 0;
    if (d->phase == __C_I_COPY) {
      unsigned n = d->length;
      if (n > s->avail_in) {
        n = s->avail_in;
      }
      if (n > s->avail_out) {
        n = s->avail_out;
      }
      if (n) {
        memcpy(s->next_out, s->next_in, n);
        s->next_out += n;
        s->avail_out -= n;
        s->next_in += n;
        s->avail_in -= n;
        d->length -= n;
      }
      if (d->length) {
        break;
      }
      d->phase = __C_I_BOUNDARY;
      continue;
    }
    if (d->phase >= __C_I_CODE && d->phase <= __C_I_MATCH) {
      r = __c_icodes(s, d, start);
      if (r || d->phase != __C_I_BOUNDARY) {
        break;
      }
      continue;
    }
    if (d->phase == __C_I_CHECK) {
      if (!__c_ineed(s, d, 32)) {
        break;
      }
      __c_icheck(s, d, unchecked);
      unchecked = s->next_out;
      unsigned value = __c_itake(d, 32);
      if (!d->gzip) {
        value = __c_iswap(value);
      }
      if (d->validate && value != d->check) {
        r = __c_ibad(s, d, "incorrect data check");
        break;
      }
      d->phase = d->gzip ? __C_I_SIZE : __C_I_END;
    }
    if (d->phase == __C_I_SIZE) {
      if (!__c_ineed(s, d, 32)) {
        break;
      }
      unsigned n = __c_itake(d, 32);
      if (d->validate && n != (unsigned)s->total_out + space - s->avail_out) {
        r = __c_ibad(s, d, "incorrect length check");
        break;
      }
      d->phase = __C_I_END;
    }
    if (d->phase == __C_I_END) {
      r = Z_STREAM_END;
    } else if (d->phase == __C_I_ERROR) {
      r = Z_DATA_ERROR;
    } else {
      r = Z_STREAM_ERROR;
    }
    break;
  }
  unsigned n = space - s->avail_out;
  if (n && (d->phase < __C_I_CHECK ||
            (!d->wrap && d->phase == __C_I_END && (d->used || flush != Z_FINISH)))) {
    if (__c_ihistory(s, d, start, n)) {
      return Z_MEM_ERROR;
    }
  }
  __c_icheck(s, d, unchecked);
  s->total_in += input - s->avail_in;
  s->total_out += n;
  s->data_type =
      d->count + 64 * d->last + 128 * (d->phase == __C_I_BOUNDARY) + 256 * tree;
  if (!r && (flush == Z_FINISH || (input == s->avail_in && !n))) {
    r = Z_BUF_ERROR;
  }
  return r;
}
#endif
