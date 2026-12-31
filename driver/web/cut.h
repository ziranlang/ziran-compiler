/* Specialize linked Wasm using ZX_PART_MARK stores and ZX_PART_ASK loads.
 * Track a suffix of the operand stack. An unknown stack prefix is never
 * rewritten. A side effect prevents removing earlier expressions. */
#ifndef ZIRAN_DRIVER_WEB_CUT_H
#define ZIRAN_DRIVER_WEB_CUT_H
#include "engine.h"

enum { WEB_MARK = 0x5a000000, WEB_ASK = 0x5a800000, WEB_MAKES = 0x400000 };

typedef struct {
  size_t at;
  int32_t value;
  int known, pure, condition;
} WebOperand;

typedef struct {
  unsigned op;
  int reached, otherwise, known;
} WebFrame;

typedef struct {
  WebOperand *values;
  WebFrame *frames;
  size_t n, depth, capacity, frame_capacity;
} WebStack;

static void web_push(WebStack *s, size_t at, int known, int32_t value) {
  s->values = wasm_grow(s->values, &s->capacity, s->n + 1, sizeof(WebOperand));
  s->values[s->n++] = (WebOperand){at, value, known, 1, 0};
}

static void web_frame(WebStack *s, unsigned op, int known) {
  s->frames = wasm_grow(s->frames, &s->frame_capacity, s->depth + 1, sizeof(WebFrame));
  s->frames[s->depth++] = (WebFrame){op, 0, 0, known};
}

static void web_branch(WebStack *s, size_t depth) {
  if (depth >= s->depth) {
    zx_error("invalid web engine branch");
  }
  WebFrame *target = &s->frames[s->depth - depth - 1];
  if (target->op != 3) {
    target->reached = 1;
  }
}

static void web_changes(WebStack *s, size_t pop) {
  s->n = s->n > pop ? s->n - pop : 0;
  for (size_t i = 0; i < s->n; i++) {
    s->values[i].pure = 0;
  }
}

static void web_combine(WebStack *s, size_t count, int condition) {
  if (s->n < count) {
    s->n = 0;
    return;
  }
  WebOperand *first = s->values + s->n - count;
  for (size_t j = 1; j < count; j++) {
    first->pure &= first[j].pure;
  }
  first->known = 0;
  first->condition = condition;
  s->n -= count - 1;
}

static void web_forget(WebStack *s, WasmBuffer *out) {
  WebOperand entry = s->values[--s->n];
  if (entry.pure) {
    out->n = entry.at;
  } else {
    wasm_put(out, 0x1a);
  }
}

static void web_constant(WasmBuffer *out, int32_t value) {
  wasm_put(out, 0x41);
  wasm_signed(out, value);
}

static int web_holds(WebEngine *e, uint32_t first, uint32_t more) {
  int builtin = (first >> 12) == 1;
  if (builtin && e->known[0x1fff]) {
    return 1;
  }
  for (uint32_t i = 0; i <= more; i++) {
    if (e->known[first + i]) {
      return 1;
    }
  }
  for (uint32_t i = 0; i <= more; i++) {
    wasm_add(&e->refused, first + i);
  }
  if (builtin) {
    wasm_add(&e->refused, 0x1fff);
  }
  return 0;
}

static uint32_t web_memory(WasmReader *r) {
  if (wasm_u(r) & 64) {
    wasm_skip(r);
  }
  return wasm_u(r);
}

static int web_unary(unsigned op) {
  return op == 0x50 || (op >= 0x67 && op <= 0x69) || (op >= 0x79 && op <= 0x7b) ||
         (op >= 0x8b && op <= 0x91) || (op >= 0x99 && op <= 0x9f) ||
         (op >= 0xa7 && op <= 0xc4) || op == 0xd1;
}

static int web_relocation(WebEngine *e, const unsigned char *at) {
  size_t offset = at - e->bytes, lo = 0, hi = e->addresses.n;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (e->addresses.items[mid] < offset) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo < e->addresses.n && e->addresses.items[lo] == offset;
}

static int web_is_value(const WebOperand *v, int value) {
  return v && v->known && v->value == value;
}

static void web_cut_body(WebEngine *e, WebBody *body, WebStack *s) {
  WasmReader r = body->code;
  WasmBuffer *out = &body->output;
  out->n = body->calls.n = e->makes.n = e->refused.n = s->depth = s->n = 0;
  wasm_copy(out, body->locals.at, wasm_left(body->locals));
  web_frame(s, 2, 0);
  int dead = 0;
  size_t inside = 0;
  while (r.at < r.end) {
    if (!s->depth) {
      zx_error("unexpected web engine instruction after end");
    }
    const unsigned char *start = r.at;
    unsigned op = wasm_byte(&r);
    WebOperand *top = dead || !s->n ? NULL : s->values + s->n - 1;
    int leaves = 0;
    switch (op) {
    case 2:
    case 3:
    case 4:
    case 6:
    case 0x1f: /* block, loop, if, try, try_table */
      wasm_skip(&r);
      if (dead) {
        inside++;
      } else if (op == 4 && top && top->known) {
        int take = top->value != 0;
        web_forget(s, out);
        s->n = 0;
        wasm_put(out, 2);
        wasm_copy(out, start + 1, r.at - start - 1);
        web_frame(s, 2, take ? 1 : -1);
        dead = !take;
        continue;
      } else {
        web_frame(s, op, 0);
      }
      s->n = 0;
      if (op == 0x1f) {
        for (uint32_t n = wasm_u(&r); n; n--) {
          if (wasm_byte(&r) < 2) {
            wasm_skip(&r);
          }
          uint32_t depth = wasm_u(&r);
          if (!dead) {
            web_branch(s, (size_t)depth + 1);
          }
        }
      }
      break;
    case 7:
    case 0x19:
    case 5: { /* catch, catch_all, else */
      if (op == 7) {
        wasm_skip(&r);
      }
      if (dead && inside) {
        break;
      }
      WebFrame *frame = s->frames + s->depth - 1;
      frame->reached |= !dead;
      frame->otherwise = 1;
      s->n = 0;
      dead = frame->known == 1;
      if (frame->known) {
        continue;
      }
      break;
    }
    case 0x18:
    case 0x0b: { /* delegate, end */
      if (op == 0x18) {
        wasm_skip(&r);
      }
      if (dead && inside) {
        inside--;
        break;
      }
      WebFrame frame = s->frames[--s->depth];
      int skipped = (frame.op == 4 || frame.known < 0) && !frame.otherwise;
      int reached = !dead || frame.reached || skipped;
      dead = 0;
      s->n = 0;
      wasm_copy(out, start, r.at - start);
      if (!reached && s->depth) {
        wasm_put(out, 0);
        dead = 1;
      }
      continue;
    }
    case 0x0c:
    case 0x0d: { /* br, br_if */
      uint32_t depth = wasm_u(&r);
      if (dead) {
        break;
      }
      leaves = op == 0x0c;
      if (!leaves && top) {
        if (!top->known) {
          s->n--;
        } else {
          web_forget(s, out);
          if (top->value) {
            web_branch(s, depth);
            wasm_put(out, 0x0c);
            wasm_unsigned(out, depth);
            dead = 1;
          }
          continue;
        }
      }
      web_branch(s, depth);
      break;
    }
    case 0x0e:
      for (uint32_t n = wasm_u(&r);; n--) {
        uint32_t depth = wasm_u(&r);
        if (!dead) {
          web_branch(s, depth);
        }
        if (!n) {
          break;
        }
      }
      leaves = 1;
      break;
    case 0:
    case 0x0f:
    case 0x0a:
      leaves = 1;
      break;
    case 8:
    case 9:
      wasm_skip(&r);
      leaves = 1;
      break;
    case 0x10:
    case 0x12:
    case 0xd2: {
      uint32_t target = wasm_u(&r);
      if (!dead) {
        wasm_add(&body->calls, target);
      }
      s->n = 0;
      leaves = op == 0x12;
      break;
    }
    case 0x11:
    case 0x13:
      wasm_skip(&r);
      wasm_skip(&r);
      s->n = 0;
      leaves = op == 0x13;
      break;
    case 0x1c:
      wasm_chunk(&r);
      s->n = 0;
      break;
    case 0x1b: /* select */
      if (s->n > 2 && top && top->known && top->pure) {
        WebOperand *first = top - 2, *second = top - 1;
        if (top->value && second->pure) {
          out->n = second->at;
          s->n -= 2;
          continue;
        }
        if (!top->value && first->pure) {
          size_t length = top->at - second->at, at = first->at;
          memmove(out->bytes + at, out->bytes + second->at, length);
          out->n = at + length;
          *first = *second;
          first->at = at;
          s->n -= 2;
          continue;
        }
      }
      web_combine(s, 3, 0);
      break;
    case 0x1a:
      web_changes(s, 1);
      break;
    case 0x41: {
      int32_t value = wasm_s(&r);
      if (dead) {
        break;
      }
      if (value >= WEB_MARK && value < WEB_ASK && web_is_value(top, 0) &&
          wasm_left(r) >= 3 && r.at[0] == 0x36 && !r.at[2]) {
        wasm_byte(&r);
        web_memory(&r);
        web_forget(s, out);
        uint32_t first = (value >> 8) & 0x3fff, more = value & 255;
        if (first + more >= WEB_FACTS) {
          zx_error("invalid web engine part range");
        }
        if (value & WEB_MAKES) {
          for (uint32_t i = 0; i <= more; i++) {
            wasm_add(&e->makes, first + i);
          }
        } else if (!web_holds(e, first, more)) {
          web_constant(out, value - WEB_MARK);
          wasm_put(out, 0x10);
          wasm_unsigned(out, e->missing);
          wasm_put(out, 0);
          wasm_add(&body->calls, e->missing);
          dead = 1;
        }
        continue;
      }
      if (value >= WEB_TABLE_BASE && web_relocation(e, start)) {
        uint32_t target = web_element(e, value - WEB_TABLE_BASE);
        unsigned next = r.at < r.end ? *r.at : 0;
        /* A computed offset before the base can select any table entry. */
        if (value == WEB_TABLE_BASE && next == 0x6a) {
          for (size_t slot = 1; slot < e->elements.n; slot++) {
            uint32_t index = web_element(e, slot);
            wasm_add(&e->makes, WEB_ADDRESS + index);
            wasm_add(&body->calls, index);
          }
        }
        if (top && (next == 0x46 || next == 0x47)) {
          if (!web_holds(e, WEB_ADDRESS + target, 0)) {
            r.at++;
            web_forget(s, out);
            web_push(s, out->n, 1, next == 0x47);
            web_constant(out, next == 0x47);
            continue;
          }
        } else {
          wasm_add(&e->makes, WEB_ADDRESS + target);
          wasm_add(&body->calls, target);
        }
        web_push(s, out->n, 0, 0);
        web_constant(out, value - WEB_TABLE_BASE + 1);
        continue;
      }
      if (body->relative && value > 0 && (size_t)value < e->elements.n) {
        uint32_t target = web_element(e, value);
        wasm_add(&e->makes, WEB_ADDRESS + target);
        wasm_add(&body->calls, target);
      }
      web_push(s, out->n, 1, value);
      break;
    }
    case 0x42:
    case 0x20:
    case 0x23:
    case 0xd0:
      wasm_skip(&r);
      web_push(s, out->n, 0, 0);
      break;
    case 0x43:
    case 0x44:
      wasm_take(&r, op == 0x43 ? 4 : 8);
      web_push(s, out->n, 0, 0);
      break;
    case 0x21:
    case 0x24:
    case 0x22:
      wasm_skip(&r);
      web_changes(s, op != 0x22);
      break;
    case 0x45:
      if (top && top->known && top->pure) {
        out->n = top->at;
        top->value = !top->value;
        web_constant(out, top->value);
        continue;
      }
      web_combine(s, 1, 1);
      break;
    case 0x71:
    case 0x72: {
      WebOperand *under = top && s->n >= 2 ? top - 1 : NULL;
      if (under && top->pure && under->pure) {
        WebOperand *zero = web_is_value(under, 0) ? under
                           : web_is_value(top, 0) ? top
                                                  : NULL;
        WebOperand *one = web_is_value(under, 1) ? under
                          : web_is_value(top, 1) ? top
                                                 : NULL;
        WebOperand *other = under == (zero ? zero : one) ? top : under;
        if (op == 0x71 && zero) {
          out->n = under->at;
          s->n -= 2;
          web_push(s, out->n, 1, 0);
          web_constant(out, 0);
          continue;
        }
        if (op == 0x71 ? one && other->condition : zero != NULL) {
          size_t length = (other == top ? out->n : top->at) - other->at, at = under->at;
          memmove(out->bytes + at, out->bytes + other->at, length);
          out->n = at + length;
          *under = *other;
          under->at = at;
          s->n--;
          continue;
        }
      }
      web_combine(s, 2, under && top->condition && under->condition);
      break;
    }
    case 0x25:
    case 0x26:
    case 0x3f:
    case 0x40:
      wasm_skip(&r);
      s->n = 0;
      break;
    case 0xfc: {
      unsigned which = wasm_u(&r);
      if (which >= 8) {
        wasm_skip(&r);
        if (which != 9 && which != 11 && which != 13 && which < 15) {
          wasm_skip(&r);
        }
      }
      s->n = 0;
      break;
    }
    case 0xfe: {
      unsigned which = wasm_u(&r);
      if (which == 3) {
        wasm_skip(&r);
      } else if (which <= 2 || (which >= 0x10 && which <= 0x4e)) {
        web_memory(&r);
      } else {
        zx_error("unexpected web engine atomic instruction");
      }
      s->n = 0;
      break;
    }
    default:
      if (op >= 0x28 && op <= 0x35) {
        int64_t at = (int64_t)web_memory(&r) + (top && top->known ? top->value : 0);
        if (op == 0x2d && at >= WEB_ASK && at < WEB_ASK + 0x3000) {
          if (!dead) {
            if (!top || !top->known || !top->pure) {
              zx_error("invalid web engine part query");
            }
            uint32_t fact = at - WEB_ASK;
            if (fact < 0x1000) {
              fact += 0x3000;
            }
            out->n = top->at;
            top->value = web_holds(e, fact, 0);
            web_constant(out, top->value);
          }
          continue;
        }
        web_combine(s, 1, 0);
      } else if (op >= 0x36 && op <= 0x3e) {
        web_memory(&r);
        web_changes(s, 2);
      } else if (web_unary(op)) {
        web_combine(s, 1, 0);
      } else if (op >= 0x46 && op <= 0xc4) {
        web_combine(s, 2, op <= 0x66);
      } else if (op != 1) {
        zx_error("unexpected web engine instruction 0x%x", op);
      }
    }
    if (!dead) {
      wasm_copy(out, start, r.at - start);
      dead = leaves;
    }
  }
  if (s->depth || inside) {
    zx_error("incomplete web engine function");
  }
}
#endif
