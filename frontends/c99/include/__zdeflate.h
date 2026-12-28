#ifndef ZIRAN_C_ZDEFLATE_H
#define ZIRAN_C_ZDEFLATE_H

/* Keep a bounded lookahead block, the preceding window and the bytes not yet
 * accepted by the caller. Partial bytes stay in the bit writer across blocks. */
#define __C_ZBLOCK 16384
#define __C_ZSPACE (2 * __C_ZBLOCK + 64)

/* Send one literal, length or end symbol with the fixed DEFLATE codes. */
static void __c_zip_fixed_code(__c_zip_Writer *w, unsigned v) {
  unsigned n = v < 144 ? 8 : v < 256 ? 9 : v < 280 ? 7 : 8;
  unsigned x = v < 144 ? v + 48 : v < 256 ? v + 256 : v < 280 ? v - 256 : v - 88;
  __c_zip_send_bits(w, __c_zip_reverse(x, n), n);
}

static void __c_zip_match_code(__c_zip_Writer *w, unsigned len, unsigned distance) {
  static const unsigned base[] = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                                  15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                                  67, 83, 99, 115, 131, 163, 195, 227, 258};
  unsigned code = 0;
  while (code < 28 && len >= base[code + 1]) {
    code++;
  }
  __c_zip_fixed_code(w, 257 + code);
  if (code >= 8 && code < 28) {
    __c_zip_send_bits(w, len - base[code], code / 4 - 1);
  }
  unsigned d = distance - 1, extra = 0;
  while ((d >> extra) >= 4) {
    extra++;
  }
  __c_zip_send_bits(w, __c_zip_reverse((d >> extra) + extra * 2, 5), 5);
  if (extra) {
    __c_zip_send_bits(w, d & ((1u << extra) - 1), extra);
  }
}

struct __c_deflater {
  z_streamp owner;
  int level, strategy, bits, memory, wrap, started, finished, last_flush;
  unsigned good, lazy, nice, chain;
  gz_headerp header;
  unsigned history, size, offset, pending, hold, count;
  Bytef *queue;
  unsigned capacity, symbols;
  Bytef data[32768 + __C_ZBLOCK];
  unsigned short head[8192], prev[32768 + __C_ZBLOCK];
};

static inline struct __c_deflater *__c_encoder(z_streamp s) {
  if (!s || !s->state || !s->zalloc || !s->zfree) {
    return NULL;
  }
  struct __c_deflater *d = s->state->encoder;
  return d && d->owner == s ? d : NULL;
}

static inline int __c_zfail(z_streamp s, int code) {
  s->msg = (char *)zError(code);
  return code;
}

static inline int deflateTune(z_streamp s, int good, int lazy, int nice, int chain) {
  struct __c_deflater *d = __c_encoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  d->good = good;
  d->lazy = lazy;
  d->nice = nice;
  d->chain = chain;
  return Z_OK;
}

static inline void __c_zlevel(struct __c_deflater *d, int level, int strategy) {
  d->level = level;
  d->strategy = strategy;
  d->good = level < 4 ? 4 : level < 8 ? 8 : 32;
  d->lazy = level < 4 ? 0 : 1u << (level - 2);
  d->nice = level < 4 ? 16 : level < 7 ? 64 : 258;
  d->chain = level ? 1u << (level + 1) : 0;
}

/* Retain as many bytes of previous input as the selected window permits. */
static inline void __c_zremember(struct __c_deflater *d) {
  unsigned n = d->history + d->size, limit = 1u << d->bits;
  if (n > limit) {
    memmove(d->data, d->data + n - limit, limit);
    n = limit;
  }
  d->history = n;
  d->size = 0;
}

static inline int deflateResetKeep(z_streamp s) {
  struct __c_deflater *d = __c_encoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  __c_zremember(d);
  d->started = d->finished = 0;
  d->last_flush = -1;
  d->pending = d->offset = d->hold = d->count = d->symbols = 0;
  s->total_in = s->total_out = 0;
  s->msg = NULL;
  s->data_type = Z_UNKNOWN;
  s->adler = d->wrap == 2 ? 0 : 1;
  return Z_OK;
}

static inline int deflateReset(z_streamp s) {
  int r = deflateResetKeep(s);
  if (!r) {
    struct __c_deflater *d = __c_encoder(s);
    d->history = 0;
    __c_zlevel(d, d->level, d->strategy);
  }
  return r;
}

static inline int deflateEnd(z_streamp s) {
  struct __c_deflater *d = __c_encoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  int unfinished = d->started && !d->finished;
  s->zfree(s->opaque, d->queue);
  s->zfree(s->opaque, d);
  s->zfree(s->opaque, s->state);
  s->state = NULL;
  return unfinished ? Z_DATA_ERROR : Z_OK;
}

static inline int __c_znew(z_streamp s, unsigned capacity, int memory) {
  struct internal_state *state = s->zalloc(s->opaque, 1, sizeof(struct internal_state));
  if (!state) {
    return __c_zfail(s, Z_MEM_ERROR);
  }
  unsigned slots = 1u << (memory + 6);
  struct __c_deflater *d =
      s->zalloc(s->opaque, 1, sizeof(struct __c_deflater) + 3 * slots);
  if (!d) {
    s->zfree(s->opaque, state);
    return __c_zfail(s, Z_MEM_ERROR);
  }
  Bytef *queue = s->zalloc(s->opaque, 1, capacity);
  if (!queue) {
    s->zfree(s->opaque, d);
    s->zfree(s->opaque, state);
    return __c_zfail(s, Z_MEM_ERROR);
  }
  memset(d, 0, sizeof *d);
  d->owner = s;
  d->queue = queue;
  d->capacity = capacity;
  state->encoder = d;
  state->capacity = 0;
  state->window = NULL;
  s->state = state;
  return Z_OK;
}

static inline int deflateInit2_(z_streamp s, int level, int method, int bits,
                                int memory, int strategy, const char *version,
                                int size) {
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
  if (level == Z_DEFAULT_COMPRESSION) {
    level = 6;
  }
  int wrap = 1;
  if (bits >= -15 && bits <= -9) {
    bits = -bits;
    wrap = 0;
  } else if (bits >= 25 && bits <= 31) {
    bits -= 16;
    wrap = 2;
  }
  if (level < 0 || level > 9 || method != Z_DEFLATED || bits < 8 || bits > 15 ||
      memory < 1 || memory > 9 || strategy < 0 || strategy > Z_FIXED) {
    return Z_STREAM_ERROR;
  }
  s->state = NULL;
  unsigned space = 1u << (memory + 8);
  if (__c_znew(s, space < __C_ZSPACE ? __C_ZSPACE : space, memory)) {
    return Z_MEM_ERROR;
  }
  struct __c_deflater *d = __c_encoder(s);
  d->bits = bits == 8 ? 9 : bits;
  d->wrap = wrap;
  d->memory = memory;
  __c_zlevel(d, level, strategy);
  return deflateReset(s);
}

static inline int deflateInit_(z_streamp s, int level, const char *version, int size) {
  return deflateInit2_(s, level, Z_DEFLATED, 15, 8, Z_DEFAULT_STRATEGY, version, size);
}

#define deflateInit(s, l) deflateInit_((s), (l), ZLIB_VERSION, sizeof(z_stream))
#define deflateInit2(s, l, m, w, n, t)                                                 \
  deflateInit2_((s), (l), (m), (w), (n), (t), ZLIB_VERSION, sizeof(z_stream))

static inline int deflateCopy(z_streamp dest, z_streamp src) {
  struct __c_deflater *d = __c_encoder(src);
  if (!dest || !d || dest == src) {
    return Z_STREAM_ERROR;
  }
  *dest = *src;
  dest->state = NULL;
  if (__c_znew(dest, d->capacity, d->memory)) {
    return Z_MEM_ERROR;
  }
  struct __c_deflater *copy = __c_encoder(dest);
  Bytef *queue = copy->queue;
  memcpy(copy, d, sizeof *copy + 3 * d->symbols);
  copy->owner = dest;
  copy->queue = queue;
  memcpy(queue, d->queue, d->pending);
  return Z_OK;
}

static inline int deflateGetDictionary(z_streamp s, Bytef *data, uInt *length) {
  struct __c_deflater *d = __c_encoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  unsigned n = d->history + d->size, limit = 1u << d->bits;
  unsigned count = n < limit ? n : limit;
  if (length) {
    *length = count;
  }
  if (data) {
    memcpy(data, d->data + n - count, count);
  }
  return Z_OK;
}

static inline int deflateSetDictionary(z_streamp s, const Bytef *data, uInt length) {
  struct __c_deflater *d = __c_encoder(s);
  if (!d || !data || d->wrap == 2 || d->finished || (d->wrap && d->started) ||
      d->size) {
    return Z_STREAM_ERROR;
  }
  if (d->wrap) {
    s->adler = adler32(s->adler, data, length);
  }
  unsigned window = 1u << d->bits;
  if (length > window) {
    data += length - window;
    length = window;
  }
  if (d->history > window - length) {
    memmove(d->data, d->data + d->history - (window - length), window - length);
    d->history = window - length;
  }
  memcpy(d->data + d->history, data, length);
  d->history += length;
  s->total_in += length;
  return Z_OK;
}

static inline int deflateSetHeader(z_streamp s, gz_headerp h) {
  struct __c_deflater *d = __c_encoder(s);
  if (!d || d->wrap != 2) {
    return Z_STREAM_ERROR;
  }
  d->header = h;
  return Z_OK;
}

static inline uLong __c_zextra(gz_headerp h) {
  if (!h) {
    return 0;
  }
  uLong n = h->hcrc ? 2 : 0;
  if (h->extra) {
    n += 2 + (h->extra_len & 65535);
  }
  if (h->name) {
    n += strlen((char *)h->name) + 1;
  }
  if (h->comment) {
    n += strlen((char *)h->comment) + 1;
  }
  return n;
}

static inline uLong deflateBound(z_streamp s, uLong n) {
  struct __c_deflater *d = __c_encoder(s);
  uLong fixed = n + (n >> 3) + (n >> 8) + (n >> 9) + 4,
        stored = n + (n >> 5) + (n >> 7) + (n >> 11) + 7;
  if (!d) {
    return 6 + (fixed > stored ? fixed : stored);
  }
  uLong overhead = d->wrap == 2   ? 18 + __c_zextra(d->header)
                   : d->wrap == 1 ? (d->history ? 10 : 6)
                                  : 0;
  /* Once the trailer is queued Android clears the active wrapper and uses
   * the default framing allowance until the stream is reset. */
  if (d->wrap && d->finished == 2) {
    overhead = 6;
  }
  if (d->bits == 15 && d->memory == 8) {
    return n + (n >> 12) + (n >> 14) + (n >> 25) + 7 + overhead;
  }
  return overhead + (d->level && d->bits <= d->memory + 7 ? fixed : stored);
}

static inline int deflatePending(z_streamp s, unsigned *pending, int *bits) {
  struct __c_deflater *d = __c_encoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  if (pending) {
    *pending = d->pending - d->offset;
  }
  if (bits) {
    *bits = d->count;
  }
  return Z_OK;
}

static inline int deflatePrime(z_streamp s, int bits, int value) {
  struct __c_deflater *d = __c_encoder(s);
  if (!d) {
    return Z_STREAM_ERROR;
  }
  if (bits < 0 || bits > 16 || d->pending + 2 + d->count / 8 > d->capacity) {
    return Z_BUF_ERROR;
  }
  d->hold |= ((unsigned)value & ((1u << bits) - 1)) << d->count;
  d->count += bits;
  while (d->count >= 8) {
    d->queue[d->pending++] = d->hold;
    d->hold >>= 8;
    d->count -= 8;
  }
  return Z_OK;
}

static inline void __c_zbe(Bytef *p, uLong v) {
  for (unsigned i = 0; i < 4; i++) {
    p[i] = v >> (24 - 8 * i);
  }
}

static inline int __c_zheader(z_streamp s, struct __c_deflater *d) {
  int fast = d->level < 2 || d->strategy >= Z_HUFFMAN_ONLY;
  Bytef *p = d->queue;
  if (d->wrap == 1) {
    unsigned level = fast ? 0 : d->level < 6 ? 1 : d->level == 6 ? 2 : 3;
    unsigned word =
        (((d->bits - 8) * 16 + 8) << 8) | (level << 6) | (d->history ? 32 : 0);
    word += 31 - word % 31;
    *p++ = word >> 8;
    *p++ = word;
    if (d->history) {
      __c_zbe(p, s->adler);
      p += 4;
    }
    s->adler = 1;
  } else if (d->wrap == 2) {
    gz_headerp h = d->header;
    uLong extra = __c_zextra(h);
    if (extra > UINT32_MAX - 10) {
      return __c_zfail(s, Z_MEM_ERROR);
    }
    if (extra + 10 > d->capacity) {
      Bytef *larger = s->zalloc(s->opaque, 1, extra + 10);
      if (!larger) {
        return __c_zfail(s, Z_MEM_ERROR);
      }
      s->zfree(s->opaque, d->queue);
      d->queue = p = larger;
      d->capacity = extra + 10;
    }
    *p++ = 31;
    *p++ = 139;
    *p++ = 8;
    *p++ = h ? !!h->text + 2 * !!h->hcrc + 4 * !!h->extra + 8 * !!h->name +
                   16 * !!h->comment
             : 0;
    __c_zip_write32(p, h ? h->time : 0);
    p += 4;
    *p++ = d->level == 9 ? 2 : fast ? 4 : 0;
    *p++ = h ? h->os : 3;
    if (h && h->extra) {
      unsigned n = h->extra_len & 65535;
      *p++ = n;
      *p++ = n >> 8;
      memcpy(p, h->extra, n);
      p += n;
    }
    if (h && h->name) {
      size_t n = strlen((char *)h->name) + 1;
      memcpy(p, h->name, n);
      p += n;
    }
    if (h && h->comment) {
      size_t n = strlen((char *)h->comment) + 1;
      memcpy(p, h->comment, n);
      p += n;
    }
    if (h && h->hcrc) {
      unsigned crc = crc32(0, d->queue, p - d->queue);
      *p++ = crc;
      *p++ = crc >> 8;
    }
    s->adler = 0;
  }
  d->pending = p - d->queue;
  d->started = 1;
  return Z_OK;
}

static inline void __c_zdrain(z_streamp s, struct __c_deflater *d) {
  unsigned n = d->pending - d->offset;
  if (n > s->avail_out) {
    n = s->avail_out;
  }
  if (n) {
    memcpy(s->next_out, d->queue + d->offset, n);
    s->next_out += n;
    s->total_out += n;
    s->avail_out -= n;
    d->offset += n;
  }
  if (d->pending == d->offset) {
    d->pending = d->offset = 0;
  }
}

/* Index three-byte prefixes within one block and its retained history. The
 * largest position is below 49152, so zero can mark the end of a chain. */
static inline unsigned __c_zhash(const Bytef *p) {
  return ((p[0] * 251u + p[1]) * 251u + p[2]) & 8191;
}

static inline void __c_zindex(struct __c_deflater *d, unsigned i) {
  unsigned key = __c_zhash(d->data + i);
  d->prev[i] = d->head[key];
  d->head[key] = i + 1;
}

static inline unsigned __c_zfind(struct __c_deflater *d, unsigned i, unsigned end,
                                 unsigned *distance) {
  if (end - i < 3 || d->strategy == Z_HUFFMAN_ONLY) {
    return 0;
  }
  unsigned best = 2, limit = end - i < 258 ? end - i : 258;
  unsigned attempts = d->chain, window = 1u << d->bits;
  Bytef *p = d->data + i;
  if (d->strategy == Z_RLE) {
    if (!i || p[-1] != p[0]) {
      return 0;
    }
    unsigned n = 1;
    while (n < limit && p[n] == p[0]) {
      n++;
    }
    *distance = 1;
    return n < 3 ? 0 : n;
  }
  unsigned link = d->head[__c_zhash(p)];
  while (link && attempts) {
    unsigned pos = link - 1;
    if (i - pos > window) {
      break;
    }
    attempts--;
    link = d->prev[pos];
    Bytef *q = d->data + pos;
    if (q[best] != p[best] || q[0] != p[0]) {
      continue;
    }
    unsigned n = 1;
    while (n < limit && p[n] == q[n]) {
      n++;
    }
    if (n > best) {
      if (best < d->good && n >= d->good) {
        attempts >>= 2;
      }
      best = n;
      *distance = i - pos;
      if (n == limit || n >= d->nice) {
        break;
      }
    }
  }
  if (best < 3 || (d->strategy == Z_FILTERED && best <= 5) ||
      (best == 3 && *distance > 4096)) {
    return 0;
  }
  return best;
}

static inline void __c_zalign(__c_zip_Writer *w) {
  if (w->count) {
    *w->p++ = w->pending;
    w->pending = w->count = 0;
  }
}

static inline void __c_zstored(__c_zip_Writer *w, const Bytef *data, unsigned n,
                               int final) {
  __c_zip_send_bits(w, final, 3);
  __c_zalign(w);
  *w->p++ = n;
  *w->p++ = n >> 8;
  *w->p++ = ~n;
  *w->p++ = (~n) >> 8;
  if (n) {
    memcpy(w->p, data, n);
    w->p += n;
  }
}

static inline void __c_zcode_block(struct __c_deflater *d, __c_zip_Writer *w,
                                   int final) {
  unsigned start = d->history, end = start + d->size;
  if (d->level) {
    __c_zip_Writer saved = *w;
    __c_zip_send_bits(w, final ? 3 : 2, 3);
    memset(d->head, 0, sizeof d->head);
    for (unsigned j = 0; j < start && j + 2 < end; j++) {
      __c_zindex(d, j);
    }
    for (unsigned i = start; i < end;) {
      unsigned distance = 0;
      unsigned n = __c_zfind(d, i, end, &distance);
      if (i + 2 < end) {
        __c_zindex(d, i);
      }
      if (n && n < d->lazy) {
        unsigned next = 0;
        if (__c_zfind(d, i + 1, end, &next) > n) {
          n = 0;
        }
      }
      if (n) {
        __c_zip_match_code(w, n, distance);
        for (unsigned j = i + 1; j < i + n && j + 2 < end; j++) {
          __c_zindex(d, j);
        }
        i += n;
      } else {
        __c_zip_fixed_code(w, d->data[i++]);
      }
    }
    __c_zip_fixed_code(w, 256);
    /* Stored blocks put a hard ceiling on expansion of incompressible input. */
    if ((size_t)(w->p - saved.p) + (w->count != 0) <= d->size + 5) {
      return;
    }
    *w = saved;
  }
  __c_zstored(w, d->data + start, d->size, final);
}

static inline int __c_ztype(const Bytef *p, unsigned length) {
  int type = Z_BINARY;
  for (unsigned i = 0; i < length; i++) {
    unsigned c = p[i];
    if (c < 32 && ((0xf3ffc07fu >> c) & 1)) {
      return Z_BINARY;
    }
    if (c == 9 || c == 10 || c == 13 || c >= 32) {
      type = Z_TEXT;
    }
  }
  return type;
}

#include <__ztrees.h>

static inline void __c_zblock(z_streamp s, struct __c_deflater *d, int flush) {
  __c_zip_Writer w = {d->queue, d->hold, d->count};
  int last = flush == Z_FINISH;
  if (d->size || last) {
    if (s->data_type == Z_UNKNOWN && d->level) {
      s->data_type = __c_ztype(d->data + d->history, d->size);
    }
    __c_zcode_block(d, &w, last);
    __c_zremember(d);
  }
  if (flush == Z_PARTIAL_FLUSH) {
    __c_zip_send_bits(&w, 2, 3);
    __c_zip_fixed_code(&w, 256);
  } else if (flush == Z_SYNC_FLUSH || flush == Z_FULL_FLUSH) {
    __c_zstored(&w, NULL, 0, 0);
    if (flush == Z_FULL_FLUSH) {
      d->history = 0;
    }
  } else if (last) {
    __c_zalign(&w);
    d->finished = 1;
  }
  d->pending = w.p - d->queue;
  d->hold = w.pending;
  d->count = w.count;
}

static inline int __c_zfinish(z_streamp s, struct __c_deflater *d) {
  if (d->finished == 1) {
    if (d->wrap == 1) {
      __c_zbe(d->queue, s->adler);
      d->pending = 4;
    } else if (d->wrap == 2) {
      __c_zip_write32(d->queue, s->adler);
      __c_zip_write32(d->queue + 4, s->total_in);
      d->pending = 8;
    }
    d->finished = 2;
    __c_zdrain(s, d);
  }
  return d->pending ? Z_OK : Z_STREAM_END;
}

static inline int __c_zrank(int flush) {
  return flush == Z_BLOCK ? 1 : flush * 2;
}

static inline int deflate(z_streamp s, int flush) {
  struct __c_deflater *d = __c_encoder(s);
  if (!d || flush < 0 || flush > Z_BLOCK) {
    return Z_STREAM_ERROR;
  }
  if (!s->next_out || (!s->next_in && s->avail_in) ||
      (d->finished && flush != Z_FINISH)) {
    return __c_zfail(s, Z_STREAM_ERROR);
  }
  if (!s->avail_out || (d->finished && s->avail_in)) {
    return __c_zfail(s, Z_BUF_ERROR);
  }
  if (d->count >= 8) {
    _tr_flush_bits(s->state);
  }
  int drained = d->pending != 0;
  if (drained) {
    __c_zdrain(s, d);
    if (!s->avail_out) {
      return Z_OK;
    }
  }
  if (d->finished) {
    return __c_zfinish(s, d);
  }
  if (!d->started) {
    int status = __c_zheader(s, d);
    if (status) {
      return status;
    }
    __c_zdrain(s, d);
    if (!s->avail_out) {
      return Z_OK;
    }
  } else if (!s->avail_in && __c_zrank(flush) <= __c_zrank(d->last_flush)) {
    return drained ? Z_OK : __c_zfail(s, Z_BUF_ERROR);
  }
  while (s->avail_in) {
    unsigned n = __C_ZBLOCK - d->size;
    if (n > s->avail_in) {
      n = s->avail_in;
    }
    if (n) {
      memcpy(d->data + d->history + d->size, s->next_in, n);
      if (d->wrap == 1) {
        s->adler = adler32(s->adler, s->next_in, n);
      }
      if (d->wrap == 2) {
        s->adler = crc32(s->adler, s->next_in, n);
      }
      d->size += n;
      s->next_in += n;
      s->total_in += n;
      s->avail_in -= n;
    }
    if (s->avail_in) {
      __c_zblock(s, d, Z_NO_FLUSH);
      __c_zdrain(s, d);
      if (!s->avail_out) {
        d->last_flush = -1;
        return Z_OK;
      }
    }
  }
  d->last_flush = flush;
  if (flush != Z_NO_FLUSH) {
    __c_zblock(s, d, flush);
    __c_zdrain(s, d);
    if (!s->avail_out) {
      return Z_OK;
    }
  }
  return d->finished ? __c_zfinish(s, d) : Z_OK;
}

static inline int __c_zmode(int level) {
  return !level ? 0 : level <= 3 ? 1 : 2;
}

static inline int deflateParams(z_streamp s, int level, int strategy) {
  struct __c_deflater *d = __c_encoder(s);
  if (level == Z_DEFAULT_COMPRESSION) {
    level = 6;
  }
  if (!d || level < 0 || level > 9 || strategy < 0 || strategy > Z_FIXED) {
    return Z_STREAM_ERROR;
  }
  if (d->started &&
      (d->strategy != strategy || __c_zmode(d->level) != __c_zmode(level))) {
    int status = deflate(s, Z_BLOCK);
    if (status == Z_STREAM_ERROR) {
      return status;
    }
    if (s->avail_in || d->size) {
      return Z_BUF_ERROR;
    }
  }
  __c_zlevel(d, level, strategy);
  return Z_OK;
}
#endif
