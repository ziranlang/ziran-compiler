#ifndef ZIRAN_C_ZTREES_H
#define ZIRAN_C_ZTREES_H

/* Build canonical DEFLATE codes. The two sorted queues hold leaves and
 * merged nodes respectively. Raise the minimum weight if the depth would
 * exceed the bit budget of this alphabet. */
struct __c_ztree {
  unsigned freq[286], code[286];
  Bytef length[286];
};

static unsigned __c_ztake(unsigned *weight, unsigned *leaf, unsigned *branch,
                          unsigned end, unsigned next) {
  if (*leaf < end && (*branch == next || weight[*leaf] <= weight[*branch])) {
    return (*leaf)++;
  }
  return (*branch)++;
}

static unsigned __c_zbuild(struct __c_ztree *tree, unsigned n, unsigned limit) {
  unsigned order[286], count = 0, used = 0;
  for (unsigned i = 0; i < n; i++) {
    if (tree->freq[i]) {
      unsigned j = count++;
      while (j && tree->freq[order[j - 1]] > tree->freq[i]) {
        order[j] = order[j - 1];
        j--;
      }
      order[j] = i;
      used = i + 1;
    }
  }
  /* Two leaves make the tree complete even for an unused distance alphabet. */
  while (count < 2) {
    unsigned i = used < 2 ? used : 0;
    if (i >= used) {
      used = i + 1;
    }
    if (count) {
      order[1] = order[0];
    }
    order[0] = i;
    count++;
  }
  unsigned weight[572], parent[572], depth[572];
  for (unsigned floor = 1;; floor *= 2) {
    for (unsigned i = 0; i < count; i++) {
      unsigned f = tree->freq[order[i]];
      weight[i] = f < floor ? floor : f;
    }
    unsigned leaf = 0, branch = count, root = 2 * count - 2;
    for (unsigned i = count; i <= root; i++) {
      unsigned a = __c_ztake(weight, &leaf, &branch, count, i);
      unsigned b = __c_ztake(weight, &leaf, &branch, count, i);
      weight[i] = weight[a] + weight[b];
      parent[a] = parent[b] = i;
    }
    depth[root] = 0;
    unsigned longest = 0;
    for (unsigned i = root; i; i--) {
      unsigned d = depth[parent[i - 1]] + 1;
      depth[i - 1] = d;
      if (d > longest) {
        longest = d;
      }
    }
    if (longest <= limit) {
      break;
    }
  }
  unsigned next[16] = {0};
  for (unsigned i = 0; i < count; i++) {
    tree->length[order[i]] = depth[i];
    next[depth[i]]++;
  }
  unsigned first = 0;
  for (unsigned i = 1; i <= limit; i++) {
    unsigned size = next[i];
    next[i] = first;
    first = (first + size) * 2;
  }
  for (unsigned i = 0; i < used; i++) {
    unsigned bits = tree->length[i];
    if (bits) {
      tree->code[i] = __c_zip_reverse(next[bits]++, bits);
    }
  }
  return used;
}

struct __c_ztrees {
  struct __c_ztree lit, dist, meta;
  unsigned literals, distances, sizes, runs;
  Bytef sym[316], extra[316];
};

static const Bytef __c_zorder[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                     11, 4,  12, 3, 13, 2, 14, 1, 15};

static unsigned __c_zrepeat_bits(unsigned sym) {
  return sym == 18 ? 7 : sym == 17 ? 3 : sym == 16 ? 2 : 0;
}

static void __c_zrun(struct __c_ztrees *t, unsigned sym, unsigned extra) {
  t->sym[t->runs] = sym;
  t->extra[t->runs++] = extra;
  t->meta.freq[sym]++;
}

static void __c_zruns(struct __c_ztrees *t, const Bytef *length, unsigned n) {
  for (unsigned i = 0; i < n;) {
    unsigned value = length[i++], count = 1;
    while (i < n && length[i] == value) {
      count++;
      i++;
    }
    if (value) {
      __c_zrun(t, value, 0);
      count--;
    }
    while (count >= 3) {
      unsigned cap = value ? 6 : count >= 11 ? 138 : 10;
      unsigned take = count < cap ? count : cap;
      __c_zrun(t, value ? 16 : take >= 11 ? 18 : 17, take - (take >= 11 ? 11 : 3));
      count -= take;
    }
    while (count) {
      __c_zrun(t, value, 0);
      count--;
    }
  }
}

static unsigned __c_zcost(const struct __c_ztree *tree, unsigned n) {
  unsigned bits = 0;
  for (unsigned i = 0; i < n; i++) {
    bits += tree->freq[i] * tree->length[i];
  }
  return bits;
}

static unsigned __c_zprepare(struct __c_ztrees *t) {
  t->literals = __c_zbuild(&t->lit, 286, 15);
  t->distances = __c_zbuild(&t->dist, 30, 15);
  __c_zruns(t, t->lit.length, t->literals);
  __c_zruns(t, t->dist.length, t->distances);
  __c_zbuild(&t->meta, 19, 7);
  t->sizes = 19;
  while (t->sizes > 4 && !t->meta.length[__c_zorder[t->sizes - 1]]) {
    t->sizes--;
  }
  unsigned bits = 14 + 3 * t->sizes + __c_zcost(&t->meta, 19);
  for (unsigned i = 16; i < 19; i++) {
    bits += t->meta.freq[i] * __c_zrepeat_bits(i);
  }
  return bits + __c_zcost(&t->lit, t->literals) + __c_zcost(&t->dist, t->distances);
}

static void __c_zemit(__c_zip_Writer *w, const struct __c_ztree *tree,
                      unsigned symbol) {
  __c_zip_send_bits(w, tree->code[symbol], tree->length[symbol]);
}

static void __c_zdescribe(__c_zip_Writer *w, const struct __c_ztrees *t) {
  __c_zip_send_bits(w, t->literals - 257, 5);
  __c_zip_send_bits(w, t->distances - 1, 5);
  __c_zip_send_bits(w, t->sizes - 4, 4);
  for (unsigned i = 0; i < t->sizes; i++) {
    __c_zip_send_bits(w, t->meta.length[__c_zorder[i]], 3);
  }
  for (unsigned i = 0; i < t->runs; i++) {
    unsigned sym = t->sym[i];
    __c_zemit(w, &t->meta, sym);
    if (sym >= 16) {
      __c_zip_send_bits(w, t->extra[i], __c_zrepeat_bits(sym));
    }
  }
}

/* Tokens are a little-endian distance and either a byte or length minus 3. */
static unsigned __c_zdistance(unsigned d) {
  return _dist_code[d < 256 ? d : 256 + (d >> 7)];
}

static unsigned __c_zmeasure(struct __c_ztrees *t, const Bytef *p, unsigned count,
                             unsigned *extra) {
  unsigned fixed = 7;
  t->lit.freq[256] = 1;
  for (unsigned i = 0; i < count; i++) {
    unsigned distance = p[0] + 256u * p[1], value = p[2];
    if (distance) {
      unsigned l = _length_code[value], d = __c_zdistance(distance - 1);
      t->lit.freq[257 + l]++;
      t->dist.freq[d]++;
      fixed += l < 23 ? 12 : 13;
      *extra += (l >= 8 && l < 28 ? l / 4 - 1 : 0) + (d >= 4 ? d / 2 - 1 : 0);
    } else {
      t->lit.freq[value]++;
      fixed += value < 144 ? 8 : 9;
    }
    p += 3;
  }
  return fixed;
}

static void __c_zsend_tokens(__c_zip_Writer *w, const struct __c_ztrees *t,
                             const Bytef *p, unsigned count) {
  for (unsigned i = 0; i < count; i++) {
    unsigned distance = p[0] + 256u * p[1], value = p[2];
    if (!t) {
      if (distance) {
        __c_zip_match_code(w, value + 3, distance);
      } else {
        __c_zip_fixed_code(w, value);
      }
    } else if (!distance) {
      __c_zemit(w, &t->lit, value);
    } else {
      unsigned l = _length_code[value], d = __c_zdistance(distance - 1);
      __c_zemit(w, &t->lit, 257 + l);
      if (l >= 8 && l < 28) {
        unsigned bits = l / 4 - 1;
        __c_zip_send_bits(w, value & ((1u << bits) - 1), bits);
      }
      __c_zemit(w, &t->dist, d);
      if (d >= 4) {
        unsigned bits = d / 2 - 1;
        __c_zip_send_bits(w, (distance - 1) & ((1u << bits) - 1), bits);
      }
    }
    p += 3;
  }
  if (t) {
    __c_zemit(w, &t->lit, 256);
  } else {
    __c_zip_fixed_code(w, 256);
  }
}

/* Keep the token bytes after the deflater so a stream copy can duplicate
 * both in one allocation without sharing mutable state. */
static inline void _tr_init(struct internal_state *state) {
  struct __c_deflater *d = state->encoder;
  d->symbols = d->hold = d->count = 0;
}

static inline int _tr_tally(struct internal_state *state, unsigned distance,
                            unsigned value) {
  struct __c_deflater *d = state->encoder;
  unsigned limit = (1u << (d->memory + 6)) - 1;
  if (distance > 32768 || value > 255 || d->symbols >= limit) {
    return 1;
  }
  Bytef *p = (Bytef *)(d + 1) + 3 * d->symbols;
  p[0] = distance;
  p[1] = distance >> 8;
  p[2] = value;
  d->symbols++;
  return d->symbols == limit;
}

static inline void __c_zsave_writer(struct __c_deflater *d, __c_zip_Writer *w) {
  d->pending = w->p - d->queue;
  d->hold = w->pending;
  d->count = w->count;
}

static inline void _tr_flush_bits(struct internal_state *state) {
  struct __c_deflater *d = state->encoder;
  __c_zip_Writer w = {d->queue + d->pending, d->hold, d->count};
  __c_zip_send_bits(&w, 0, 0);
  __c_zsave_writer(d, &w);
}

static inline void _tr_align(struct internal_state *state) {
  struct __c_deflater *d = state->encoder;
  if (d->capacity - d->pending < (d->count + 10) / 8) {
    __c_zfail(d->owner, Z_BUF_ERROR);
    return;
  }
  __c_zip_Writer w = {d->queue + d->pending, d->hold, d->count};
  __c_zip_send_bits(&w, 2, 3);
  __c_zip_fixed_code(&w, 256);
  __c_zsave_writer(d, &w);
}

static inline void _tr_stored_block(struct internal_state *state, char *data,
                                    unsigned long n, int last) {
  struct __c_deflater *d = state->encoder;
  if (n > 65535 || n + 4 + (d->count + 10) / 8 > d->capacity - d->pending) {
    __c_zfail(d->owner, Z_BUF_ERROR);
    return;
  }
  __c_zip_Writer w = {d->queue + d->pending, d->hold, d->count};
  __c_zstored(&w, (Bytef *)data, n, last);
  __c_zsave_writer(d, &w);
}

static int __c_zliteral_type(const struct __c_ztree *lit) {
  Bytef literals[256];
  unsigned count = 0;
  for (unsigned c = 0; c < 256; c++) {
    if (lit->freq[c]) {
      literals[count++] = c;
    }
  }
  return __c_ztype(literals, count);
}

static inline void _tr_flush_block(struct internal_state *state, char *data,
                                   unsigned long n, int last) {
  struct __c_deflater *d = state->encoder;
  if (!d->level) {
    _tr_stored_block(state, data, n, last);
    d->symbols = 0;
    return;
  }
  const Bytef *p = (const Bytef *)(d + 1);
  struct __c_ztrees t = {0};
  unsigned extra = 0;
  unsigned fixed = __c_zmeasure(&t, p, d->symbols, &extra);
  if (d->owner->data_type == Z_UNKNOWN) {
    d->owner->data_type = __c_zliteral_type(&t.lit);
  }
  unsigned fixed_bytes = (fixed + extra + 10) / 8;
  unsigned tree_bytes =
      d->strategy == Z_FIXED ? fixed_bytes : (__c_zprepare(&t) + extra + 10) / 8;
  int adaptive = tree_bytes < fixed_bytes;
  unsigned bytes = adaptive ? tree_bytes : fixed_bytes;
  if (data && n <= 65535 && n + 4 <= bytes) {
    _tr_stored_block(state, data, n, last);
    d->symbols = 0;
    return;
  }
  if (bytes + (d->count + 7) / 8 > d->capacity - d->pending) {
    __c_zfail(d->owner, Z_BUF_ERROR);
    return;
  }
  __c_zip_Writer w = {d->queue + d->pending, d->hold, d->count};
  __c_zip_send_bits(&w, (adaptive ? 4 : 2) + last, 3);
  if (adaptive) {
    __c_zdescribe(&w, &t);
  }
  __c_zsend_tokens(&w, adaptive ? &t : NULL, p, d->symbols);
  if (last) {
    __c_zalign(&w);
  } else {
    /* The libz entry point retains the final partial 16-bit word until
     * flush_bits. Our byte writer has already emitted its complete bytes. */
    unsigned emitted = w.p - (d->queue + d->pending);
    unsigned back = emitted % 2 ? 1 : w.count ? 0 : 2;
    while (back) {
      w.p--;
      w.pending = (w.pending << 8) | *w.p;
      w.count += 8;
      back--;
    }
  }
  __c_zsave_writer(d, &w);
  d->symbols = 0;
}
#endif
