"""Exercise multi-file C discovery through the SDK compiler driver."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / 'build/ziran-compile'


def main():
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=directory,
                   ZIRAN_COMPILER_PROFILE='0')

        def invoke(*args, error=None, overlay=None):
            result = subprocess.run([COMPILER, *args], cwd=work, env=env, text=True,
                                    input=overlay, capture_output=True, timeout=30)
            if error is None:
                assert result.returncode == 0, result.stderr[:1000]
            else:
                assert result.returncode != 0 and error in result.stderr, result.stderr[:1000]

        entry = work / 'main.c'
        # Ordinary escapes and conditional operators precede the first real
        # trigraph. The resulting backslash splices across a CRLF boundary.
        entry.write_bytes(b'const char *s = 1 ? "a\\n" : "b";\n'
                          b'??=define SUM 10 ??/\r\n+ 5\n'
                          b'%:define JOIN(a,b) a %:%: b\n'
                          b'int main(void) <% int JOIN(va,l)<:1:> = <%SUM%>;\n'
                          b'int n = val<:0:>; n <<= 2; n >>= 1; n %= 19; n *= 3; n /= 3;\n'
                          b'n += 2; n -= 2; n |= 4; n &= 15; n ^= 4; ++n; --n;\n'
                          b'return !(n == 11 && n >= 1 && n <= 12 && n != 0) || s[1] != 10; %>')
        invoke('build', entry, '-o', 'punctuation.zx')
        invoke('run', 'punctuation.zx')
        # Exercise every ASCII continuation, raw UTF-8 and universal names
        # at both ends of a token. A neighbouring operator ends the name.
        name = 'nABCDEFGHIJKLMNOPQRSTUVWXYZ_abcdefghijklmnopqrstuvwxyz0123456789'
        entry.write_text(rf"""int main(void) {{
    int {name}=17, café9=11, \u03B1_beta=3;
    return {name}+caf\u00E99-α_beta!=25;
}}
""")
        invoke('build', entry, '-o', 'names.zx')
        invoke('run', 'names.zx')
        # Cross multiple spelling buffers and retain tokens for # and ##.
        values = ','.join(f'{i}u' for i in range(750))
        entry.write_text('#define SHOW(x) #x\n#define JOIN(x, y) x ## y\n'
                         '#define EARLY 987654321U\n'
                         'static unsigned values[] = {' + values + r"""};
int main(void) {
    for (unsigned i = 0; i < 750u; i++) if (values[i] != i) return 1;
    if (EARLY != 987654321 || JOIN(123456789, 0) != 1234567890) return 2;
    if (sizeof(SHOW(123456789u)) != 11 || SHOW(123456789U)[9] != 'U') return 3;
    if (0u - 1 != 4294967295U || 999999999U - 1000000000 != 4294967295UL) return 4;
    if (010 != 8 || 010U != 8 || 0x10 != 16 || 12L != 12 || 7ULL != 7) return 5;
    return .5 + 1.5 != 2 || 10e-1 != 1 || 13.f != 13 || 123456789 != 123456789L;
}
""")
        invoke('build', entry, '-o', 'numbers.zx')
        invoke('run', 'numbers.zx')
        # Put the first translation at every byte of the second scan word.
        # A trigraph or a spliced newline can end beyond that word.
        for marker in (b'??/\r\n', b'\\\n', b'\\\r\n'):
            for offset in range(8):
                entry.write_bytes(b' ' * (2 + offset) + b'int ma' + marker +
                                  b'in(void){return 0;} // ??')
                invoke('build', entry, '-o', 'splice.zx')
                invoke('run', 'splice.zx')
        # Resume scanning beyond multiple splices and a long unchanged span.
        # Source lines after the joined directive and function must survive.
        entry.write_bytes(b'??=define TOTAL 1 + \\\n2 + ??/\r\n3\n' +
                          b'/*' + b' abcdefgh' * 64 + b' */\n' +
                          b'int ma\\\nin(void){\n'
                          b'  return TOTAL != 6 || __LINE__ != 7;\n}\n')
        invoke('build', entry, '-o', 'continued.zx')
        invoke('run', 'continued.zx')
        # Typedef lookahead must respect a shadowing object in grouped expressions.
        entry.write_text(r'''typedef unsigned T;
struct point { int x; };
enum offset { delta = 3 };
int main(void) {
    T n = (T)(2 + delta * 4);
    struct point p = (struct point){(int)n};
    { int T = 5; if ((T) * 3 != 15 || sizeof(T) != sizeof(int)) return 1; }
    if (((T)(p.x - 2)) / 3 % 3 != 1 || (n << 1 + 1) != 56) return 2;
    if ((n >> 1) != 7 || (1 | 6 ^ 3 & 1) != 7) return 3;
    return !(n > 1 && n >= 14 && n <= 14 && n < 15 && n == 14 || n == 0);
}
''')
        invoke('build', entry, '-o', 'precedence.zx')
        invoke('run', 'precedence.zx')
        # Exercise exactly eight operand words and larger calls. An aggregate
        # result adds a hidden address, and variadic arguments use one area.
        entry.write_text(r"""#include <stdarg.h>
struct pair { int x, y; };
static int sum(int a, int b, int c, int d, int e, int f, int g) {
    return a + b + c + d + e + f + g;
}
static struct pair large(int a, int b, int c, int d, int e, int f, int g, int h) {
    struct pair p = {sum(a, b, c, d, e, f, g), h};
    return p;
}
static int more(int a, int b, int c, int d, int e, int f, int g, ...) {
    va_list args;
    va_start(args, g);
    int last = va_arg(args, int);
    va_end(args);
    return sum(a, b, c, d, e, f, g) + last;
}
int main(void) {
    struct pair (*fn)(int, int, int, int, int, int, int, int) = large;
    struct pair p = fn(1, 2, 3, 4, 5, 6, 7, 8);
    struct pair q = large(7, 6, 5, 4, 3, 2, 1, p.y);
    return p.x != 28 || q.x != 28 || q.y != 8 || more(1, 2, 3, 4, 5, 6, 7, q.y) != 36;
}
""")
        invoke('build', entry, '-o', 'call-operands.zx')
        invoke('run', 'call-operands.zx')
        # Dispatch order must not change source fallthrough or evaluate x twice.
        cases = ''.join(f'case {i}: return {i + 100};\n' for i in range(31, -33, -1))
        entry.write_text("""static int pick(int x) { switch (x) {
        """ + cases + """ default: return 0; } }
        static int wide(unsigned long long x) {
            int n = 0;
            switch (x++) {
            case 0xffffffffffffffffULL: ++n;
            case 0x100000001ULL: n += 2; break;
            case 1: case 2: case 3: case 4: case 5:
                switch (x) { case 2: return 7; default: return 8; }
            }
            return n;
        }
        int main(void) {
            for (int i = -35; i <= 35; ++i)
                if (pick(i) != (i >= -32 && i < 32 ? i + 100 : 0)) return 1;
            return wide(-1) != 3 || wide(0x100000001ULL) != 2 || wide(1) != 7
                || wide(5) != 8 || wide(6) != 0;
        }""")
        invoke('build', entry, '-o', 'switch.zx')
        invoke('run', 'switch.zx')
        entry.write_text('int main(void) { switch (0u) { case -1: case 0xffffffffU: return 1; } }')
        invoke('build', entry, '-o', 'duplicate.zx', error='duplicate case value')
        # Jump over a plain helper and recursive activations of the same site.
        entry.write_text(r'''#include <setjmp.h>
static jmp_buf targets[4];
struct item { int tag, value; };
static int value_or(struct item *p, int other) { return p ? p->value : other; }
static int matches(struct item *p) { return p && p->tag == 3 && p->value == 12; }
static int boundary(int i) { return i == 3 || i == 5 || i == 7 || i == 9; }
static int next(int i) { return i + 1; }
static void transfer(int i) { longjmp(targets[i], 7); }
static int visit(int level) {
    if (setjmp(targets[level])) return 10 + level;
    if (boundary(level)) transfer(1);
    return next(visit(next(level)));
}
int main(void) {
    struct item items[2] = {{3, visit(0)}, {0, 12}};
    struct item *p = items;
    if (value_or(0, 7) != 7 || value_or(p++, 0) != 12 || p != items + 1) return 1;
    p = items;
    return matches(0) || !matches(p++) || p != items + 1 || matches(p);
}
''')
        invoke('build', entry, '-o', 'recursive-jump.zx')
        invoke('run', 'recursive-jump.zx')
        # Binary comparisons include embedded NULs and compare unsigned bytes.
        entry.write_text(r'''#include <string.h>
int main(void) {
    unsigned char a[] = {9, 0, 255}, b[] = {9, 0, 1};
    int (*compare)(const void *, const void *, size_t) = memcmp;
    unsigned n = 2;
    if (memcmp(a, b, n++) || n != 3 || memcmp(a, b, n) <= 0) return 1;
    return compare(b, a, n) >= 0 || memcmp(a + 3, b + 3, 0) || memcmp(a, a, n);
}
''')
        invoke('build', entry, '-o', 'compare.zx')
        invoke('run', 'compare.zx')
        # The first two spellings collide at 0x33147883 in the byte index.
        # Force several growths, then look up the first literal again in code.
        literals = ','.join(f'"item{i:04d}"' for i in range(1024))
        entry.write_text(r'''static const char *const table[] = {
    "1579dc015cab", "088e89d4f506", "a\0b", "a\0c", ''' + literals + r'''};
int main(void) {
    const char *first = "1579dc015cab";
    const int *wide = L"A";
    const char *bytes = "A\0\0\0";
    return table[0] != first || table[0][0] != '1' || table[1][0] != '0' ||
           table[2][2] != 'b' || table[3][2] != 'c' || table[1027][7] != '3' ||
           wide[0] != 65 || wide[1] || (const void *)wide == (const void *)bytes;
}
''')
        invoke('build', entry, '-o', 'strings.zx')
        invoke('run', 'strings.zx')
        # Only strings with the same users may share a function's copy span.
        entry.write_text(r'''static int choose(int i) {
    const char *a = "abc\0x", *b = "second", *c = "third";
    return i == 0 ? a[4] : i == 1 ? b[5] : c[0];
}
int main(void) {
    const char *a = "fourth", *b = "fifth";
    return choose(0) != 'x' || choose(1) != 'd' || choose(2) != 't' ||
           a[5] != 'h' || b[2] != 'f' || b[5];
}
''')
        invoke('build', entry, '-o', 'adjacent.zx')
        invoke('run', 'adjacent.zx')
        # Adjacent static literals cross the bulk-copy boundary, with an
        # independently used name, a shared spelling and a padded array.
        rows = ','.join(f'"row{i:05d}\\0suffix"' for i in range(4600))
        entry.write_text(r'''static const char *const names[] = {''' + rows + r'''};
static const char *const peer[] = {"row00002\0suffix", "extra"};
static char padded[][9] = {"a", "b\0c", "123456789"};
static const int wide[][4] = {L"A", L"B"};
int main(void) {
    for (int i = 0; i < 4600; ++i) {
        const char *s = names[i];
        if (s[7] != '0' + i % 10 || s[8] || s[9] != 's' || s[15]) return 1;
    }
    padded[0][0] = 'z';
    return names[2] != peer[0] || names[1] != "row00001\0suffix" ||
           padded[1][2] != 'c' || padded[1][8] || padded[2][8] != '9' ||
           wide[0][1] || wide[1][0] != 66 || wide[1][3];
}
''')
        invoke('build', entry, '-o', 'tables.zx')
        invoke('run', 'tables.zx')
        # Pack repeated pointer columns across padded records. A late null in
        # another table must leave all its rows on the ordinary initializer.
        records = ','.join(f'{{"word{i:03}", {i}, "shared"}}' for i in range(512))
        unused = ','.join(f'"unused-marker-{i}"' for i in range(64))
        entry.write_text('''typedef struct { const char *a; short n; const char *b; } Row;
static const char *const dead[] = {''' + unused + '''};
static const Row rows[] = {''' + records + '''};
static Row mixed[] = {''' + records + ''', {"last", 512, 0}};
int main(void) {
    for (int i = 0; i < 512; i++) {
        if (rows[i].a[6] != '0' + i % 10 || rows[i].n != i ||
            rows[i].b != "shared" || mixed[i].a != rows[i].a) return 1;
    }
    return mixed[512].b != 0 || mixed[512].a[0] != 'l';
}
''')
        invoke('build', entry, '-o', 'records.zx')
        invoke('run', 'records.zx')
        assert b'unused-marker-' not in (work / 'records.zx').read_bytes()
        # A negative entry late in a dense table must not force scalar stores.
        # Check sign extension and unsigned wrap before widening to 64 bits.
        values = ','.join(str(256 - i) for i in range(512))
        wide = ','.join(['-1, -1u, ~0u, -4294967297LL'] * 16)
        entry.write_text('''static const int offsets[] = {''' + values + '''};
static const long long bits[] = {''' + wide + '''};
int main(void) {
    for (int i = 0; i < 512; ++i) if (offsets[i] != 256 - i) return 1;
    for (int i = 0; i < 64; i += 4)
        if (bits[i] != -1 || bits[i+1] != 4294967295LL ||
            bits[i+2] != 4294967295LL || bits[i+3] != -4294967297LL) return 2;
    return 0;
}
''')
        invoke('build', entry, '-o', 'signed.zx')
        invoke('run', 'signed.zx')
        assert (work / 'signed.zx').stat().st_size < 8192
        # Header declarations alone must not load JavaScript prototype makers.
        for live in (False, True):
            entry.write_text('#include <stdio.h>\n#include <ziran_value.h>\n'
                             'static zx_value parent(void) { return zxv_kind_parent(zxv_number(2)); }\n'
                             'int main(void) { ' + ('parent(); ' if live else '') +
                             'printf("%u\\n", 42u); return 0; }\n')
            result = subprocess.run([COMPILER, 'build', entry, '-o', 'probe.zx'], cwd=work,
                                    env=dict(env, ZIRAN_COMPILER_PROFILE='1'), text=True,
                                    capture_output=True, check=True)
            records = json.loads(result.stderr)['records']
            assert any(r['module'].endswith('/javascript/parents.c') for r in records) == live
            invoke('run', 'probe.zx')
        entry.write_text('''#define LOCAL 3
static __attribute__((noinline, unused)) int local(void) { return LOCAL; }
extern int data __attribute__((unused));
int add(int);
int main(void) { int ignored __attribute__((unused)); return add(local()) + data != 42; }
''')
        unit = work / 'add.c'
        unit.write_text('''#ifdef LOCAL
#error macro leaked from entry
#endif
#define LOCAL 7
static int local(void) { return LOCAL; }
int from_peer(void);
int add(int n) { return local() + n + from_peer(); }
''')
        source = work / 'source'
        source.mkdir()
        peer = source / 'peer.c'
        peer.write_text('#include "value.h"\nint data = VALUE; int from_peer(void) { return 2; }\n')
        (work / 'value.h').write_text('#define VALUE 30\n')
        (work / 'peer.c').symlink_to(peer)
        files = ['main.c', 'add.c', 'peer.c']
        invoke('check', *files)
        invoke('build', *files, '--target', 'zx', '-o', 'app.zx')
        if os.name == 'posix':
            image = work / 'app.zx'
            original = image.read_bytes()
            published = {p: p.stat().st_ino for p in work.glob('app.zx*')}
            invoke('build', *files, '--target', 'zx', '-o', 'app.zx')
            assert published == {p: p.stat().st_ino for p in work.glob('app.zx*')}
            # Same size and timestamp cannot certify an unchanged image.
            stamp = image.stat()
            image.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
            os.utime(image, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
            invoke('build', *files, '--target', 'zx', '-o', 'app.zx')
            assert image.read_bytes() == original
            alias = work / 'linked.zx'
            os.link(image, alias)
            invoke('build', *files, '--target', 'zx', '-o', 'app.zx')
            assert not image.samefile(alias) and alias.read_bytes() == original
        invoke('run', 'app.zx')
        invoke('encode', *files, '-o', 'encoded.zx')
        assert (work / 'encoded.zx').read_bytes() == (work / 'app.zx').read_bytes()
        invoke('build', *files, '--overlay-stdin', '--target', 'zx', '-o', 'edited.zx',
               overlay=json.dumps({str(peer): 'int data=29; int from_peer(void){ return 3; }'}))
        invoke('run', 'edited.zx')
        assert (work / 'edited.zx').read_bytes() != (work / 'app.zx').read_bytes()
        for hint, diagnostic in [('packed', 'unsupported C attribute packed'),
                                 ('unused(1)', "expected ')'"), ('unused,', 'attribute name')]:
            payload = entry.read_text().replace('noinline, unused', hint)
            invoke('encode', *files, '--overlay-stdin', '-o', 'bad.zx', error=diagnostic,
                   overlay=json.dumps({str(entry): payload}))
        invoke('check', *files, './main.c', error='repeated C entry')
        invoke('check', *files, 'missing.c', error='cannot resolve C source')
        invoke('build', *files, '-o', 'add.c', error='overwrite source')
        invoke('check', 'main.c', 'add.c', error='undefined reference')
        (work / 'duplicate.c').write_text('int add(int a) { return a; }\n')
        invoke('check', *files, 'duplicate.c', error='multiple definitions')
        # Reuse a recursive record across calls, then compare a different
        # partner with the same layout and an incompatible nested member.
        record = 'struct Node { struct Node *next; int value; };\n'
        entry.write_text(record + '''int first(struct Node *);
int second(struct Node *);
int third(struct Node *);
int main(void) {
    struct Node n = {0, 7};
    return first(&n) + second(&n) + third(&n) != 21;
}
''')
        unit.write_text(record + '''int first(struct Node *n) { return n->value; }
int second(struct Node *n) { return n->value; }
''')
        third = work / 'third.c'
        third.write_text(record + 'int third(struct Node *n) { return n->value; }\n')
        invoke('build', entry, unit, third, '-o', 'records.zx')
        invoke('run', 'records.zx')
        third.write_text(third.read_text().replace('int value', 'unsigned value'))
        invoke('check', entry, unit, third, error="incompatible declaration of 'third'")
        # Revisit recursive types across more units than the linker retains.
        # An incomplete nested tag can match either layout, but cannot make
        # two different complete definitions compatible with each other.
        outer = 'struct Leaf; struct Box { struct Box *next; struct Leaf *leaf; };\n'
        complete = 'struct Leaf { int value; };\n'
        peers = [work / f'peer{i}.c' for i in range(132)]
        names = [f'visit{i}' for i in range(len(peers))]
        entry.write_text(outer + complete + ''.join(
            f'int {name}(struct Box *);\n' for name in names) +
            'int main(void) { struct Box b = {0, 0}; return ' +
            ' + '.join(f'{name}(&b)' for name in names * 2) + '; }\n')
        for i, (partner, name) in enumerate(zip(peers, names)):
            partner.write_text(outer + (complete if i % 3 else '') +
                               f'int {name}(struct Box *p) {{ return p->next != 0; }}\n')
        invoke('build', entry, *peers, '-o', 'partners.zx')
        invoke('run', 'partners.zx')
        peers[-1].write_text(peers[-1].read_text().replace('int value', 'unsigned value'))
        invoke('check', entry, *peers, error="incompatible declaration of 'visit131'")
        entry.write_text('''#if !defined(EMPTY) || FEATURE != 1
#error missing definitions
#endif
#undef FEATURE
int peer(void);
int main(void) { return EMPTY peer() != EXPECTED || LABEL[0] != 'Z'; }
''')
        unit.write_text('int peer(void) { return FEATURE + 41; }\n')
        options = ['-DFEATURE', '-D', 'EMPTY=', '-DEXPECTED=0', '-DEXPECTED=(40 + 2)',
                   '-DLABEL="ZX"']
        invoke('build', entry, unit, *options, '--target', 'zx', '-o', 'defines.zx')
        invoke('run', 'defines.zx')
        invoke('check', entry, unit, error='missing definitions')
        for option in ('-D1BAD', '-DX-Y=1', '-D=', '-D', '-DX=1\n#error bad'):
            invoke('check', entry, option, error='-D')
        invoke('check', entry, '-D__STDC__=0', error='cannot redefine predefined macro')
        entry.write_text('''typedef struct { int a[3]; int b; } Row;
typedef struct { Row rows[2]; int end; } Table;
static Row sparse[] = {[2].a[1] = 5, 6, 7, [0].b = 1};
int main(void) {
  Table t = {.rows[1].a[1] = 8, 9, 10, 11, .rows[1].a[0] = 2, .rows[0].b = 3};
  return sizeof sparse != 3 * sizeof(Row) || sparse[2].a[1] != 5 ||
         sparse[2].a[2] != 6 || sparse[2].b != 7 || sparse[0].b != 1 ||
         t.rows[1].a[0] != 2 || t.rows[1].a[1] != 8 || t.rows[1].a[2] != 9 ||
         t.rows[1].b != 10 || t.end != 11 || t.rows[0].b != 3 || t.rows[0].a[1];
}
''')
        invoke('build', entry, '--target', 'zx', '-o', 'nested.zx')
        invoke('run', 'nested.zx')
        for path, diagnostic in [('a[3]', 'exceeds the array'), ('a[-1]', 'negative'),
                                 ('unknown', 'no member named'), ('b.x', 'requires a struct'),
                                 ('b[0]', 'requires an array')]:
            payload = entry.read_text().replace('a[0] = 2', path + ' = 2')
            invoke('encode', entry, '--overlay-stdin', '-o', 'bad.zx', error=diagnostic,
                   overlay=json.dumps({str(entry): payload}))
        entry.write_text("""int main(void) {
  int result = 0;
  if (result == 0) { goto sibling; }
  else { sibling: result = 42; goto done; }
  { done: return result != 42; }
}
""")
        invoke('build', entry, '--target', 'zx', '-o', 'labels.zx')
        invoke('run', 'labels.zx')
        entry.write_text('int main(void) { goto missing; }\n')
        invoke('check', entry, error="no visible label 'missing'")
        entry.write_text('int main(void) { { again: return 0; } { again: return 1; } }\n')
        invoke('check', entry, error="duplicate label 'again'")
        entry.write_text("""int main(void) {
  return 2.718281828459045 != 0x1.5bf0a8b145769p1 ||
         0.6931471805599453 != 0x1.62e42fefa39efp-1 ||
         1.7976931348623157e308 != 0x1.fffffffffffffp1023 ||
         2.2250738585072014e-308 != 0x1p-1022 || 5e-324 != 0x1p-1074;
}
""")
        invoke('build', entry, '-o', 'rounded.zx')
        invoke('run', 'rounded.zx')
        # These identifiers share a 32-bit FNV-1a hash. Keep both visible
        # across scope growth, member indexing, and nested shadowing.
        entry.write_text('struct Pair { int costarring, liquid; };\n'
                         'int main(void) { int costarring = 3, liquid = 5;\n' +
                         ''.join(f'int local_{i} = {i};\n' for i in range(128)) +
                         'struct Pair p = {costarring, liquid};\n'
                         '{ int liquid = 7; if (costarring + liquid != 10) return 1; }\n'
                         'return p.costarring != 3 || p.liquid != 5 || liquid != 5 || '
                         'local_8 + local_80 != 88; }\n')
        invoke('build', entry, '-o', 'scope-growth.zx')
        invoke('run', 'scope-growth.zx')
        # Cross the short linear-scan threshold. A missing definition and a
        # duplicate still have to be diagnosed after the bucket lookup.
        unit.write_text(''.join(f'int lookup_{i}(void) {{ return {i}; }}\n' for i in range(160)))
        entry.write_text('int lookup_159(void); int lookup_0(void);\n'
                         'int main(void) { return lookup_0() + lookup_159() != 159; }\n')
        invoke('build', entry, unit, '-o', 'many.zx')
        invoke('run', 'many.zx')
        peer.write_text('int lookup_0(void) { return 0; }\n')
        invoke('check', *files, error='multiple definitions')
        entry.write_text('int lookup_160(void); int main(void) { return lookup_160(); }\n')
        invoke('check', entry, unit, error='undefined reference')
        # The first cross-unit reference can be a call, a closure or data.
        # Later references must observe the same initialized, mutable storage.
        unit.write_text('int counter = 40; int bump(void) { return ++counter; }\n')
        for first in ('bump()', 'fp()', '++counter'):
            entry.write_text('extern int counter; int bump(void);\n'
                             'int main(void) { int (*fp)(void); '
                             + ('fp = bump; ' if first == 'fp()' else '')
                             + f'if ({first} != 41) return 1; '
                             'fp = bump; if (fp() != 42 || counter != 42) return 2; '
                             'return bump() != 43 || counter != 43; }\n')
            invoke('build', entry, unit, '-o', 'cross-unit.zx')
            invoke('run', 'cross-unit.zx')
        # Public functions must remain visible by default. A closed program
        # can discard a dead recursive component requiring a host-only API.
        closed = '-DZIRAN_C_WHOLE_PROGRAM'
        entry.write_text("""int start(void);
int main(void) { return start() != 42; }
""")
        unit.write_text("""int callback(void);
static int (*dispatch)(void) = callback;
int start(void) { return dispatch(); }
int host_only(void);
int dead_b(void);
int dead_a(void) { return dead_b(); }
int dead_b(void) { return host_only() + dead_a(); }
""")
        peer.write_text('int callback(void) { return 42; }\n')
        invoke('check', *files, error='host_only')
        invoke('check', *files, '-I', 'ZIRAN_C_WHOLE_PROGRAM', error='host_only')
        invoke('build', *files, closed, '-o', 'closed.zx')
        invoke('run', 'closed.zx')
        entry.write_text('int dead_a(void); int main(void) { return dead_a(); }\n')
        invoke('check', *files, closed, error='host_only')
        (source / 'force.h').write_text('#define START (OFFSET + 1)\n')
        (source / 'next.h').write_text('#ifndef START\n#error wrong order\n#endif\n')
        entry.write_text('#include <value.h>\nint main(void) { return VALUE + START != 42; }\n')
        (source / 'value.h').write_text('#define VALUE 40\n')
        invoke('build', entry, '-include', 'force.h', '-I', 'source', '-DOFFSET=1',
               '-include', 'source/next.h', '-o', 'forced.zx')
        invoke('run', 'forced.zx')
        invoke('check', entry, '-Isource', '-include', 'absent.h', error='absent.h')
        entry.write_text('int compiler_profile_enabled(void);\n'
                         'int main(void) { return compiler_profile_enabled(); }\n')
        invoke('build', entry, ROOT / 'src/compiler/core/profile.c', '--target', 'zx', '-o', 'profile.zx')
        invoke('run', 'profile.zx')
    print('C translation units, overlays, diagnostics and compiler profile linkage passed')


if __name__ == '__main__':
    main()
