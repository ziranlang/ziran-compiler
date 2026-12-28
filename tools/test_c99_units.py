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
        entry.write_text('int compiler_profile_enabled(void);\n'
                         'int main(void) { return compiler_profile_enabled(); }\n')
        invoke('build', entry, ROOT / 'src/compiler/core/profile.c', '--target', 'zx', '-o', 'profile.zx')
        invoke('run', 'profile.zx')
    print('C translation units, overlays, diagnostics and compiler profile linkage passed')


if __name__ == '__main__':
    main()
