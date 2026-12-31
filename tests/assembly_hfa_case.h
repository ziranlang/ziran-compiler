#define JOIN_(a, b) a##b
#define JOIN(a, b) JOIN_(a, b)
#define NAME(a) JOIN(a, TYPE)
extern Entry NAME(ENTRY_);
static NAME(Fn) volatile NAME(reference) = NAME(mix);

static TYPE NAME(enter)(TYPE a, TYPE b, TYPE c, TYPE d, TYPE e, double tail) {
  TYPE values[] = {a, b, c, d, e};
  ZxMemory *m = &runtime.memory;
  /* The typed callee owns its argument slots. Keep these separate from
   * the original inputs so mutation of a never aliases the caller. */
  unsigned copy = start + 256;
  memcpy(m->base + copy, values, sizeof values);
  unsigned size = sizeof(TYPE), dest = start + 192;
  if (NAME(ENTRY_)(32, m, NULL, dest, copy, copy + size, copy + 2 * size,
                   copy + 3 * size, copy + 4 * size, tail) != dest) {
    abort();
  }
  TYPE out;
  memcpy(&out, m->base + dest, sizeof out);
  return out;
}

static NAME(Fn) volatile NAME(bridge) = NAME(enter);

static ZxValue NAME(host)(ZxRuntime *rt, ZxValue self, const ZxValue *args,
                          size_t count) {
  if (count != 7) {
    abort();
  }
  TYPE v[5];
  for (unsigned i = 0; i < 7; i++) {
    if (args[i].type != ZX_NUMBER) {
      abort();
    }
    if (i && i <= 5) {
      memcpy(&v[i - 1], rt->memory.base + (unsigned)args[i].number, sizeof(TYPE));
    }
  }
  TYPE out = NAME(reference)(v[0], v[1], v[2], v[3], v[4], args[6].number);
  memcpy(rt->memory.base + (unsigned)args[0].number, &out, sizeof out);
  ++callbacks;
  return args[0];
}

static int NAME(check)(void) {
  ZxMemory *m = &runtime.memory;
  unsigned stack = m->stack, dest = start + 192;
  unsigned ids[] = {NAME(MIX_), NAME(CALL_)};
  for (unsigned i = 0; i < 2; i++) {
    const ZxFunction *f = &runtime.program.functions[ids[i]];
    if (!f->native || f->native == zx_interpret) {
      return 0;
    }
  }
  ZxValue args[8] = {zx_number(dest)};
  ZxRoots roots = {runtime.roots, args, 8};
  runtime.roots = &roots;
  for (int t = 0; t < 64; t++) {
    TYPE v[5];
    for (int i = 0; i < 5; i++) {
      double x = (i + 1) * (t - 31.25);
      v[i] = (TYPE){x, -x * 2 + 1, x * 3 - 4, x * 0.125 + i};
#ifdef FIFTH
      v[i].v = x * 5.5 - t;
#endif
    }
    double tail = t * 0.0625 - 3.5 + 0x1p-30;
    TYPE want = NAME(reference)(v[0], v[1], v[2], v[3], v[4], tail);
    for (int path = 0; path < 3; path++) {
      memset(m->base + start, 0xa5, 256);
      memcpy(m->base + start, v, sizeof v);
      TYPE out;
      if (!path) {
        out = NAME(bridge)(v[0], v[1], v[2], v[3], v[4], tail);
      } else {
        args[1] = path == 1 ? zx_direct_closure(&runtime, NAME(MIX_))
                            : zx_native_closure(&runtime, NAME(host), NULL, 0);
        for (int i = 0; i < 5; i++) {
          args[i + 2] = zx_number(start + i * sizeof(TYPE));
        }
        args[7] = zx_number(tail);
        ZxValue ret = zx_call_direct(&runtime, NAME(CALL_), args, 8);
        if (ret.type != ZX_NUMBER || ret.number != dest) {
          return 0;
        }
        memcpy(&out, m->base + dest, sizeof out);
      }
      if (memcmp(&out, &want, sizeof want) || memcmp(m->base + start, v, sizeof v) ||
          m->base[dest - 1] != 0xa5 || m->base[dest + sizeof out] != 0xa5 ||
          m->stack != stack || runtime.depth || runtime.frame ||
          runtime.roots != &roots) {
        fprintf(stderr, "%s case %d path %d failed\n", __func__, t, path);
        return 0;
      }
    }
  }
  runtime.roots = roots.parent;
  return 1;
}

#undef NAME
#undef JOIN
#undef JOIN_
