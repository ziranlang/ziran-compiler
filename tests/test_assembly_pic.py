#!/usr/bin/env python3
"""Link saved ZX with real function pointer relocations in a Linux PIE.

In addition to test_assembly_runtime dependencies, install the Debian
libc6-armhf-cross, libc6-armel-cross and libc6-arm64-cross runtime libraries under the cross
sysroot or set ZIRAN_CROSS_LIB_ROOT to their extraction directory.
"""
import json
import os
from pathlib import Path
import re
import tempfile

from test_assembly_runtime import CLANG, EXPORTS, TARGETS, ZIRAN, assemble, run, runtime_objects

SOURCE = '''
typedef double (*Fn)(double, int);
double rise(double x, int n) { return x + n * 1.25; }
double fall(double x, int n) { return x - n * 0.5; }
static Fn table[] = {rise, fall};
double mixed(double x, int i) {
  if ((i & 3) == 2) {
    Fn save = table[0];
    table[0] = table[1];
    table[1] = save;
  }
  Fn f = table[i & 1];
  int n = (int)f(x, i);
  int d = i - 71;
  return rise(n, i + 3) + table[(i + 1) & 1](x, i - 5)
         + n / d + n % d + (unsigned)n / (unsigned)(i + 7) + (unsigned)n % (unsigned)(i + 7);
}
int main(void) { return (int)mixed(3, 2); }
'''


def dynamic_link(arch, flags):
    triple, runner, _ = TARGETS[arch]
    libs = ['-lm', '-pthread']
    if arch != 'x86_64':
        sysroot, = [f.split('=', 1)[1] for f in map(str, flags) if f.startswith('--sysroot=')]
        root = Path(os.environ.get('ZIRAN_CROSS_LIB_ROOT', sysroot)) / 'usr' / triple.replace('armv7-', 'arm-')
        libs = ['-nodefaultlibs', root / 'lib/libm.so.6', root / 'lib/libc.so.6',
                '-lc_nonshared', '-lgcc', '-lgcc_eh']
        runner = [*runner, '-L', root]
    return runner, libs


def check(work):
    src = work / 'main.c'
    image = work / 'app.zx'
    src.write_text(SOURCE)
    run(ZIRAN, 'build', src, '-o', image)
    src.unlink()
    info = json.loads(run(ZIRAN, 'inspect', image, '--details').stdout)
    bodies = {}
    for name in ('rise', 'fall', 'mixed'):
        _, bodies[name] = [i for i, f in enumerate(info['functionTable']) if f['name'] == name]
    runtimes = {}
    for target, arch in EXPORTS.items():
        listing = work / (target + '.s')
        run(ZIRAN, 'build', image, '--target', 'asm', '--arch', target, '-o', listing)
        obj = listing.with_suffix('.o')
        assemble(arch, listing, obj)
        # The platform runtime itself uses libgcc, so check the export before linking it.
        imports = run('nm', '-u', obj).stdout.decode()
        if re.search(r'__aeabi_\w*div', imports):
            raise AssertionError(f'{target} depends on ARM division helpers: {imports}')
        if arch not in runtimes:
            runtimes[arch] = runtime_objects(arch, work)
        flags, objects = runtimes[arch]
        runner, libs = dynamic_link(arch, flags)
        text = listing.read_text()
        defines = [f'-DMIXED={bodies["mixed"]}', f'-DTHUMB={int(target in ("thumb2", "thumb2-soft"))}']
        for name in ('rise', 'fall'):
            index = bodies[name]
            symbol, = re.findall(rf'^(zx_tu_[0-9a-f]+_{index}):', text, re.M)
            defines.append(f'-D{name.upper()}={symbol}')
        exe = work / target
        run(CLANG, *flags, '-fPIE', '-pie', '-fuse-ld=lld-19', '-Wl,-z,text,-z,relro,-z,now,--gc-sections',
            *defines, Path(__file__).with_name('assembly_pic.c'), obj, *objects, *libs, '-o', exe)
        dynamic = run('readelf', '-dW', exe).stdout
        if b'PIE' not in dynamic or b'TEXTREL' in dynamic or b'RELATIVE' not in run('readelf', '-rW', exe).stdout:
            raise AssertionError(f'{target} expected a PIE with relative data relocations')
        run(*runner, exe, expected=0)
        print(target, '127 mixed PIE calls, pointer swaps and zero trap passed', flush=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
