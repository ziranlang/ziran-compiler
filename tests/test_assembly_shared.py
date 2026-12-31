#!/usr/bin/env python3
"""Load two saved ZX images as independent Linux DSOs. See test_assembly_pic for sysroots."""
import json
import re
from pathlib import Path
import tempfile

from test_assembly_pic import dynamic_link
from test_assembly_runtime import CLANG, EXPORTS, ZIRAN, assemble, run, runtime_objects

SOURCE = '#define ZX_FIXTURE 1\n' + Path(__file__).with_name('assembly_mixed.h').read_text() + '''
typedef float (*Single)(PARAMS);
typedef double (*Wide)(PARAMS);
double wide(PARAMS) {
  return a - b + n + c + (double)w - d + e - m + f - g + h - i + j - k + l - o
      + p - q + (double)r - s + SCALE;
}
float single(PARAMS) { return (float)wide(ARGS); }
double indirect(Wide fn, PARAMS) { return fn(ARGS); }
float narrow(Single fn, PARAMS) { return fn(ARGS); }

typedef double (*Fn)(double, int);
double add(double x, int i) { return x + i * SCALE; }
double sub(double x, int i) { return x - i * SCALE; }
static Fn table[] = {add, sub};
static int calls;
double evaluate(double x, int i) {
  ++calls;
  return add(table[i & 1](x, i), calls);
}
int main(void) { return (int)evaluate(4, 2); }
'''


def check(work):
    images = []
    for i, scale in enumerate(('1.25', '3.75')):
        src = work / 'main.c'
        src.write_text(SOURCE.replace('SCALE', scale))
        image = work / f'app{i}.zx'
        run(ZIRAN, 'build', src, '-o', image)
        src.unlink()
        info = json.loads(run(ZIRAN, 'inspect', image, '--details').stdout)
        ids = {}
        for name in ('evaluate', 'wide', 'single', 'indirect', 'narrow'):
            wrapper, body = [j for j, f in enumerate(info['functionTable']) if f['name'] == name]
            ids[name] = wrapper, body
        images.append((image, ids))
    hosts = {}
    libraries = {}
    for target, arch in EXPORTS.items():
        if arch not in hosts:
            flags, objects = runtime_objects(arch, work)
            runner, libs = dynamic_link(arch, flags)
            common = [CLANG, *flags, '-fuse-ld=lld-19', '-Wl,-z,text,-z,now,-z,relro,--gc-sections']
            host = work / (arch + '-host')
            runtime = [o for o in objects if not o.name.endswith('-compiled.o')]
            run(*common, '-O2', '-fomit-frame-pointer', '-fPIE', '-pie', '-rdynamic',
                Path(__file__).with_name('assembly_shared.c'), *runtime, *libs, '-ldl', '-o', host)
            binder = work / (arch + '-binder.o')
            run(CLANG, *flags, '-DZIRAN_AOT', '-fPIC', '-fvisibility=hidden', '-c',
                ZIRAN.parent / 'src/zx/compiled.c', '-o', binder)
            hosts[arch] = runner, host, common, binder, libs
        runner, host, common, binder, libs = hosts[arch]
        args = []
        for image, ids in images:
            listing = work / f'{target}-{image.stem}.s'
            run(ZIRAN, 'build', image, '--target', 'asm', '--arch', target, '-o', listing)
            obj = listing.with_suffix('.o')
            assemble(arch, listing, obj)
            library = listing.with_suffix('.so')
            text = listing.read_text()
            defines = []
            for name in ('wide', 'single', 'indirect', 'narrow'):
                # Function pointers receive boxed long longs through the C adapter.
                callback, index = ids[name]
                entry = callback if name in ('wide', 'single') else index
                defines.append(f'-D{name.upper()}_ID={entry}')
                if name in ('wide', 'single'):
                    symbol, = re.findall(rf'^(zx_tu_[0-9a-f]+_{index}):', text, re.M)
                    defines.append(f'-D{name.upper()}={symbol}')
            run(*common, '-shared', '-fPIC', *defines, Path(__file__).with_name('assembly_mixed.c'),
                binder, obj, *libs, '-o', library)
            if b'TEXTREL' in run('readelf', '-dW', library).stdout:
                raise AssertionError(f'{library} requires text relocations')
            args.extend((image, library, str(ids['evaluate'][1])))
        libraries[target] = args
        run(*runner, host, *args, expected=0)
        print(target, '256 mixed calls per path (external, ZX, reentrant), isolation and reload passed', flush=True)

    # ARM and Thumb interwork within each ABI. Unload and reopen each mode
    # while a library in the other instruction set remains bound and live.
    for arm, thumb in [('arm32', 'thumb2'), ('armel', 'thumb2-soft')]:
        runner, host, *_ = hosts[arm]
        for first, second in [(arm, thumb), (thumb, arm)]:
            run(*runner, host, *libraries[first][:3], *libraries[second][3:], expected=0)
            print(first, second, 'mixed-mode shared calls and reload passed', flush=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
