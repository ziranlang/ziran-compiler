#!/usr/bin/env python3
"""Load two saved ZX images as independent Linux DSOs. See test_assembly_pic for sysroots."""
import json
from pathlib import Path
import tempfile

from test_assembly_pic import dynamic_link
from test_assembly_runtime import CLANG, EXPORTS, ZIRAN, assemble, run, runtime_objects

SOURCE = '''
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
        _, body = [j for j, f in enumerate(info['functionTable']) if f['name'] == 'evaluate']
        images.append((image, body))
    hosts = {}
    libraries = {}
    for target, arch in EXPORTS.items():
        if arch not in hosts:
            flags, objects = runtime_objects(arch, work)
            runner, libs = dynamic_link(arch, flags)
            common = [CLANG, *flags, '-fuse-ld=lld-19', '-Wl,-z,text,-z,now,-z,relro,--gc-sections']
            host = work / (arch + '-host')
            runtime = [o for o in objects if not o.name.endswith('-compiled.o')]
            run(*common, '-fPIE', '-pie', '-rdynamic', Path(__file__).with_name('assembly_shared.c'),
                *runtime, *libs, '-ldl', '-o', host)
            binder = work / (arch + '-binder.o')
            run(CLANG, *flags, '-DZIRAN_AOT', '-fPIC', '-fvisibility=hidden', '-c',
                ZIRAN.parent / 'src/zx/compiled.c', '-o', binder)
            hosts[arch] = runner, host, common, binder, libs
        runner, host, common, binder, libs = hosts[arch]
        args = []
        for image, body in images:
            listing = work / f'{target}-{image.stem}.s'
            run(ZIRAN, 'build', image, '--target', 'asm', '--arch', target, '-o', listing)
            obj = listing.with_suffix('.o')
            assemble(arch, listing, obj)
            library = listing.with_suffix('.so')
            run(*common, '-shared', binder, obj, *libs, '-o', library)
            if b'TEXTREL' in run('readelf', '-dW', library).stdout:
                raise AssertionError(f'{library} requires text relocations')
            args.extend((image, library, str(body)))
        libraries[target] = args
        run(*runner, host, *args, expected=0)
        print(target, 'shared image binding, isolation and reload passed', flush=True)

    # ARM and Thumb share the hard-float ABI. Unload and reopen each mode
    # while a library in the other instruction set remains bound and live.
    runner, host, *_ = hosts['arm32']
    for first, second in [('arm32', 'thumb2'), ('thumb2', 'arm32')]:
        run(*runner, host, *libraries[first][:3], *libraries[second][3:], expected=0)
        print(first, second, 'mixed-mode shared calls and reload passed', flush=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
