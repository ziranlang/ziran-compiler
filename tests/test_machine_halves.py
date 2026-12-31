#!/usr/bin/env python3
"""Check structs that go from function to function in registers, and accesses to unions,
against the host compiler."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#define A __attribute__((noinline))
typedef struct { int type; union { double number; void *heap; uint64_t word; }; } V;
typedef struct { float x, y, z; } F3; typedef struct { double a; int b; } DI; typedef struct { int b; double a; } ID; typedef struct { char c[5]; short s; } C7; typedef struct { double x, y; } DD; typedef struct { unsigned char r, g, b; } RGB; typedef struct { long a, b, c; } Big; typedef struct { float f; } F1; typedef struct {short a; signed char b; int c;} SB; typedef struct { long a; float f; } LF; typedef struct { _Bool y; } B1;
A V num(double d) { V v; v.type = 3; v.number = d; return v; }
A V heap(void *p) { V v; v.type = 5; v.heap = p; return v; }
A V same(V v) { return v; }
A V add(V a, V b) { if (a.type != 3) return b; return num(a.number + b.number); }
A V pick(V a, V b, int n) { V r = a; if (n & 1) r = b; if (n & 2) r.type++; if (n & 4) r = add(r, same(a)); return r; }
A V many(int a, V x, int b, V y, int c, V z, V w) { V r = num(a + 10 * b + 100 * c); r = add(r, x); r = add(r, y); r = add(r, z); return add(r, w); }
A V load(const V *p, int n) { V s = num(0); for (int i = 0; i < n; i++) { V t = p[i]; if (t.type == 3) s = add(s, t); else s = same(s); } return s; }
A void store(V *p, int i, V v) { p[i] = v; p[i + 1] = same(p[i]); }
A F3 f3(F3 a, F3 b) { F3 r = {a.x + b.y, a.y * b.z, a.z - b.x}; return r; }
A DI di(DI a, ID b) { DI r = {a.a + b.a, a.b - b.b}; return r; } A ID id(ID b, DI a) { ID r = {a.b + b.b, a.a * b.a}; return r; }
A C7 c7(C7 a, int i) { C7 r = a; r.c[i % 5] += 3; r.s ^= i; return r; } A DD dd(DD a, DD b) { DD r = {a.x + b.y, a.y - b.x}; return r; }
A RGB rgb(RGB a) { RGB r = {a.g, a.b, a.r}; return r; } A Big big(Big a, V v) { a.b += v.type; a.c ^= a.a; return a; }
A F1 f1(F1 a) { a.f *= 2; return a; } A SB sb(SB a) { a.a--; a.b = -a.b; a.c += a.b; return a; } A LF lf(LF a, float k) { a.f += k; a.a *= 3; return a; } A B1 b1(B1 a, B1 b) { B1 r = {a.y != b.y}; return r; }
A double list(int n, ...) { va_list l; va_start(l, n); double s = 0; for (int i = 0; i < n; i++) { V v = va_arg(l, V); DD d = va_arg(l, DD); s += v.number + d.x * d.y + va_arg(l, int); } va_end(l); return s; }
A V delayed(int n) { V y = num(1), s = num(0); for (int i = 0; i < n; i++) { V x = num(i); if (i) s = add(s, y); if (i % 3) y = x; } return s; }
A V recur(V v, int n) { if (!n) return v; v.number += n; return recur(add(v, num(1)), n - 1); }
A int bits(V v) { return (int)(v.word >> 52) + v.type; }
typedef V (*Two)(V, V); A V through(Two f, V a, V b) { return f(b, a); }
A V address(V v) { V *p = &v; if (v.type == 3) p->number += 1; return *p; }
A V nothing(V v, int n) { V u; if (n) u = v; if (n > 1) u.type = 9; return n ? u : v; }
/* unions */
typedef union { int i; float f; } IF; typedef union { long l; double d; void *p; } LD; typedef union { int part[2]; double d; } Mixed; typedef struct { unsigned a, b; union { double k; unsigned w[2]; }; } Step;
A void set(V *regs, const Step *s) { regs[s->a].number = s->k; regs[s->a].type = 7; regs[s->b].word += s->w[1]; regs[s->b].type = (int)s->b; }
A float same_size(IF *p, IF *q) { p->i = 0x40000000; q->f = 3; p->i += 1 << 23; return q->f; }
A long same_place(LD *p, LD *q) { p->d = 1; q->l ^= 1; return p->l; } A int mixed(Mixed *p, int *q) { q[0] = 5; p->d = 2; return p->part[1] + p->part[0]; }
A double nested(struct { union { struct { int lo, hi; } half; double d; } u; } *p, int n) { for (int i = 0; i < n; i++) { p->u.d += 1; p->u.half.hi ^= 1 << 31; } return p->u.d; }
int main(void) {
  V a[40]; memset(a, 0, sizeof a);
  for (int i = 0; i < 30; i++) {
    V x = num(i * 1.5), y = num(3 - i); store(a, i, i % 4 ? x : heap(0));
    V r = pick(x, y, i); printf("%d %g ", r.type, r.number); r = many(i, x, i + 1, y, i + 2, r, x); printf("%g ", r.number);
    printf("%g ", load(a, i + 2).number); F3 q = f3((F3){i, 2, 3}, (F3){4, i, 6}); printf("%g %g %g ", q.x, q.y, q.z);
    DI d = di((DI){i, 5}, (ID){7, i * 2}); ID e = id((ID){i, 2}, d); printf("%g %d %d %g ", d.a, d.b, e.b, e.a);
    C7 c = c7((C7){{'a', 'b', 'c', 'd', 'e'}, 77}, i); printf("%.5s %d ", c.c, c.s); DD w = dd((DD){i, 1}, (DD){2, i}); printf("%g %g ", w.x, w.y);
    RGB g = rgb((RGB){i, 200, 255}); printf("%d %d %d ", g.r, g.g, g.b); Big b = big((Big){i, 2, 3}, r); printf("%ld %ld ", b.b, b.c);
    printf("%g ", f1((F1){i}).f); SB s = sb((SB){-i, i, 100000}); printf("%d %d %d ", s.a, s.b, s.c); LF l = lf((LF){i, 2}, 0.5f); printf("%ld %g %d ", l.a, l.f, b1((B1){i & 1}, (B1){1}).y);
    printf("%g ", list(3, x, w, i, y, w, 2, x, w, 3)); printf("%g %g %d ", delayed(i).number, recur(x, i).number, bits(x));
    r = through(i & 1 ? add : nothing == 0 ? add : add, x, y); printf("%g %g ", r.number, address(r).number); { Step s = {i % 40, (i * 3) % 40, {.k = i * 2.5}}; V regs[40]; memset(regs, 0, sizeof regs); set(regs, &s); printf("%d %g %d %g ", regs[s.a].type, regs[s.a].number, regs[s.b].type, regs[s.b].number); }
    { IF u; LD v = {.l = i}; Mixed m; double o = i; printf("%g ", same_size(&u, &u)); printf("%ld ", same_place(&v, &v)); printf("%d ", mixed(&m, m.part)); printf("%g ", nested((void *)&o, i)); }
    r = nothing(x, i % 3); printf("%d %g\n", r.type, r.number);
  }
}
'''


COPIES = r'''
#include <stdio.h>
typedef struct { int type; union { double number; void *heap; unsigned long word; }; } V; typedef struct { float x, y, z; } P; typedef struct { int a; char b[3]; } Q; typedef struct { double x; int n; } M; typedef struct { char t[16]; } C;
#define A __attribute__((noinline))
A V mk(int n) { return (V){n, {n * 1.5}}; } A P mp(int n) { return (P){n, n + 1, n + 2}; } A Q mq(int n) { return (Q){n, {n, n + 1, 3}}; } A M mm(int n) { return (M){n, -n}; } A C mc(int n) { C c = {{0}}; c.t[n & 15] = 'x'; c.t[15] = n; return c; }
A void use(void *p, int n) { for (int i = 0; i < n; i++) ((unsigned char *)p)[i] ^= 1; }
A double pv(V v, V w) { V *p = &v; use(p, 4); w.type += 1; use(&w, 8); return v.type * 1000 + v.number + w.type + w.number; }
A float pp(P v, P w) { use(&v, 0); use(&w, 0); return v.x + v.y * 2 + v.z * 3 + w.z; }
A int pq(Q v, int k, Q w) { use(&v, 7); use(&w, 1); return v.a + v.b[k] * 7 + v.b[2] + w.a; }
A double pm(M v, C c, long a, long b, long d, C e) { use(&v, 9); use(&c, 16); use(&e, 3); return v.x + v.n + c.t[15] + c.t[1] + a + b + d + e.t[15]; }
A void put(V *r, int i, int j) { r[i] = mk(j); r[mk(i).type + 1] = mk(j + i); }
A void putp(P *r, int i) { r[i] = mp(i); } A void putq(Q *r, int i) { r[i] = mq(i); } A void putm(M *r, int i) { r[i] = mm(i); } A void putc_(C *r, int i) { r[i] = mc(i); }
A V twice(V v, V *out) { *out = v; use(out, 1); return v; }
A V order(V *p) { V old = *p; *p = mk((int)p->number + 1); return old; }
int main(void) {
  V r[9] = {{0}}; P p[9]; Q q[9]; M m[9]; C c[9];
  for (int i = 0; i < 8; i++) { put(r, i, i * 3); putp(p, i); putq(q, i); putm(m, i); putc_(c, i); V o, t = twice(r[i], &o), z = order(r + i);
    printf("%d %g %d %g %d %g %d %g ", r[i].type, r[i].number, o.type, o.number, t.type, t.number, z.type, z.number);
    printf("%g %g %d %g %d %d %g ", pv(r[i], t), pp(p[i], p[0]), pq(q[i], i % 3, q[0]), pm(m[i], c[i], 1, 2, 3, c[0]), q[i].b[1], c[i].t[i], m[i].x + m[i].n);
    printf("%g\n", p[i].x * 100 + p[i].y * 10 + p[i].z); }
}
'''


def code_of(root, name):
    text = subprocess.check_output(['objdump', '-d', '-Mintel', '--no-show-raw-insn', '--disassemble=' + name,
                                    'got'], cwd=root, text=True)
    code = re.findall(r'^ +[0-9a-f]+:\t(.*)$', text, re.M)
    assert code, text
    return code


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-halves-') as folder:
        root = Path(folder)
        for name, source in (('copies', COPIES), ('halves', SOURCE)):
            (root / f'{name}.c').write_text(source)
            subprocess.run(['cc', '-O0', '-w', f'{name}.c', '-o', name], cwd=root, check=True)
        for level in ('-O0', '-O1', '-O2', '-O3'):
            for name in ('copies', 'halves'):
                subprocess.run([compiler, 'cc', level, f'{name}.c', '-o', 'got'], cwd=root, check=True)
                if (subprocess.check_output([root / 'got'], timeout=10)
                        != subprocess.check_output([root / name], timeout=10)):
                    raise AssertionError(f'wrong result of {name} with {level}')
            if level != '-O2':
                continue
            for name in ('same', 'num', 'add', 'pick', 'load'):
                stack = [op for op in code_of(root, name) if re.search(r'PTR \[rsp', op)]
                if stack:
                    raise AssertionError(f'{name} uses the stack: {stack}')
    print('PASS structs of 1 to 24 bytes as parameters, arguments and results, and unions')


if __name__ == '__main__':
    main()
