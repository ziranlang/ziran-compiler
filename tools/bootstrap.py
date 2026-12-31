#!/usr/bin/env python3
"""Build Ziran with itself and check two successive portable rebuilds.

Run from the SDK with a freshly built build/ziran-compile and the independent
spec/zx-spec/build/zx01-check reader. Use --check to stop after type checking
and linking the complete source input, or --sources to print the input list.

--languages go,lua -o compiler.zx writes a compiler with only these languages and those
that they need.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import runpy
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
HOST = ROOT / os.environ.get('BUILD_DIR', 'build') / 'ziran-compile'
READER = ROOT / 'spec/zx-spec/build/zx01-check'
COMPILER = ROOT / 'src/compiler'
TOOLS = runpy.run_path(str(COMPILER / 'tools/frontend_package.py'))
# Inventory comes from the same ordered source list as the native compiler.
# Discover names without opening any unselected frontend repositories.
LANGUAGES = sorted({path.split('/')[1] for path in
                   (COMPILER / 'tools/sources.list').read_text().splitlines()
                   if path.startswith('frontends/')})
# The checker and the lowering of trees, which only languages with trees use.
TREES = ('semantics/types/types.c', 'semantics/types/library.c', 'semantics/types/type_operators.c',
         'semantics/types/member_lookup.c', 'semantics/types/object_spread.c',
         'semantics/checking/', 'semantics/binding/bind.c', 'semantics/binding/tree_lexer.c',
         'codegen/lower.c',
         'codegen/regexp.c')


def select(names, *, portable=True):
    chosen = set()
    pending = list(names)
    while pending:
        name = pending.pop()
        if name in chosen:
            continue
        if name not in LANGUAGES:
            raise SystemExit(f'unknown language {name}, choose from {", ".join(LANGUAGES)}')
        package = TOOLS['load_package'](name)
        if package.NAME != name:
            raise SystemExit(f'expected frontend {name}, got {package.NAME}')
        TOOLS['check_contract'](package, COMPILER)
        chosen.add(name)
        pending.extend(package.PORTABLE_REQUIRES if portable else package.REQUIRES)
    return chosen


def uses(languages, feature):
    enabled = False
    for name in languages:
        package = TOOLS['load_package'](name)
        value = getattr(package, feature, None)
        if type(value) is not bool:
            raise ValueError(f'{name} must declare {feature} as a boolean')
        enabled |= value
    return enabled


def selection_flags(languages):
    flags = ['-DZIRAN_WITHOUT_' + name.upper() for name in LANGUAGES if name not in languages]
    if not uses(languages, 'USES_TREE'):
        flags.append('-DZIRAN_WITHOUT_TREE')
    return flags


def language_sources(paths, languages):
    left_out = tuple(f'src/compiler/frontends/{name}/' for name in LANGUAGES
                     if name not in languages)
    if not uses(languages, 'USES_JVM'):
        left_out += ('src/compiler/shared/jvm/',)
    if not uses(languages, 'USES_TREE'):
        left_out += tuple(f'src/compiler/{name}' for name in TREES)
    paths = [path for path in paths if not path.startswith(left_out)]
    paths += [f'src/compiler/core/without_{name}.c' for name in ('typescript', 'c99')
              if name not in languages]
    return paths


def sources(languages=LANGUAGES):
    # Preserve lexical SDK paths, including symlinks, for quoted includes.
    # Use the makefile's actual source selection without invoking a build rule.
    # Native LLVM consumes the host's frame layout. Its ABI deliberately
    # differs from guest C, where size_t is 32 bits and pointers are 64 bits.
    # Read the SDK source variables without including unused host archive rules.
    rule = ('bootstrap-inputs: ; @printf "%s\\n" src/compiler/driver/portable.c '
            '$(filter-out src/compiler/driver/% src/compiler/codegen/native/% src/compiler/gpu/% src/compiler/machine/% src/compiler/../zx/wasm/%,'
            '$(addprefix src/compiler/,$(file <$(COMPILER_LIST)))) '
            'src/compiler/driver/packages/packages.c src/compiler/driver/web/html.c src/compiler/driver/web/website.c '
            '$(HTML_DOCUMENT_SRCS) $(HOST_COMMON) $(ZX_JSON_HOST) '
            '$(filter-out src/zx/launch.c src/zx/execute.c src/zx/async.c src/zx/fiber.c,$(ZX_PORTABLE))')
    paths = subprocess.check_output(
        ['make', '-s', '--no-print-directory', 'SELF=0', 'TCC=0', 'FRONTEND_PACKAGES=',
         '--eval=.PHONY: bootstrap-inputs',
         '--eval=' + rule, 'bootstrap-inputs'], cwd=ROOT, text=True).splitlines()
    if not paths or paths[0] != 'src/compiler/driver/portable.c':
        raise SystemExit('missing portable compiler entry in SDK build inputs')
    paths = language_sources(paths, languages)
    if 'c99' in languages:
        paths += ['modules/asm/ziran_asm.c', 'modules/elf/ziran_elf.c']
    seen = set()
    for path in paths:
        source = ROOT / path
        if source.suffix != '.c' or not source.is_file() or source.resolve() in seen:
            raise SystemExit(f'invalid or duplicate compiler input {path}')
        seen.add(source.resolve())
    return paths


def portable_options(languages=LANGUAGES):
    """What the sources need to become an image."""
    version = (ROOT / 'VERSION').read_text().strip()
    if not re.fullmatch(r'[0-9A-Za-z.+_-]+', version):
        raise SystemExit('invalid SDK VERSION')
    names = ','.join(sorted(languages))
    return ['-DZX_PORTABLE', '-D_GNU_SOURCE', '-DZX_NO_INTERPRETER', '-DZX_NO_ASYNC', '-Isrc',
            '-include', 'src/compiler/frontends/c99/include/zx/runtime.h',
            '-DZIRAN_C_WHOLE_PROGRAM', '-DZIRAN_COMPILER_ZX',
            f'-DZIRAN_SDK_VERSION="{version}"', f'-DZIRAN_LANGUAGES="{names}"',
            *selection_flags(languages)]


def prepare_libraries(languages, *, portable=True):
    if 'c99' not in languages:
        runpy.run_path(str(COMPILER / 'tools/library_records.py'))['ensure'](languages, portable=portable)


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def input_digests(inputs):
    # A shared checkout can change while a portable rebuild is in flight.
    # Track source contents, including local headers, without copying the tree.
    paths = {ROOT / path for path in inputs}
    paths.update((ROOT / 'VERSION', ROOT / 'Makefile', ROOT / 'src/compiler/tools/sources.list'))
    for directory in {path.parent for path in paths}:
        for path in directory.iterdir():
            if path.suffix in ('.h', '.inc', '.def') and path.is_file():
                paths.add(path)
    return {str(path.relative_to(ROOT)): digest(path) for path in paths if path.is_file()}


def check_inputs(inputs, initial):
    current = input_digests(inputs)
    changed = sorted(path for path in initial.keys() | current.keys()
                     if initial.get(path) != current.get(path))
    if changed:
        raise SystemExit('bootstrap inputs changed during the run (' + str(len(changed)) +
                         ' files), rerun with stable sources:\n' + '\n'.join(changed[:12]))


def check_publish(compiler, fixture, work, env):
    original = digest(fixture)
    alias = work / 'alias.zx'
    os.link(fixture, alias)
    for output, reason in [(alias, 'output already exists'), (work / 'missing/out.zx', 'ENOENT')]:
        result = subprocess.run([*compiler, 'build', fixture, '--target', 'zx', '-o', output],
                                cwd=ROOT, env=env, capture_output=True, text=True)
        if not result.returncode or reason not in result.stderr or str(output) not in result.stderr:
            raise SystemExit(f'unexpected output diagnostic for {output}: {result.stderr}')
        if digest(fixture) != original or not alias.samefile(fixture):
            raise SystemExit('portable compiler changed an existing output or source')


def check_gpu(image, options, work, env):
    """Run the same compiler image as GPU-generated native machine code."""
    native = work / 'compiler-native'
    # Force a fresh native build so a cached executable cannot satisfy this check.
    result = subprocess.run([HOST, 'build', image, '--target', 'native', '--gpu', '-o', native],
                            cwd=ROOT, env=dict(env, XDG_CACHE_HOME=str(work / 'cache')),
                            stderr=subprocess.PIPE, text=True)
    print(result.stderr, end='', file=sys.stderr)
    result.check_returncode()
    if not re.search(r'^gpu: machine code for [1-9][0-9]* of ', result.stderr, re.M):
        raise SystemExit('no compiler functions were compiled on the GPU')
    rebuilt = work / 'compiler-gpu.zx'
    subprocess.run([native, 'build', *options, '--target', 'zx', '-o', rebuilt],
                   cwd=ROOT, env=env, check=True)
    subprocess.run([READER, rebuilt], cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
    return digest(rebuilt)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--sources', action='store_true')
    mode.add_argument('--check', action='store_true')
    mode.add_argument('--gpu', action='store_true',
                      help='also rebuild with the GPU-generated native compiler')
    parser.add_argument('--languages', metavar='NAMES', help='separated by commas')
    parser.add_argument('-o', '--output', type=Path)
    args = parser.parse_args()
    if args.gpu and args.output:
        parser.error('--gpu requires the full bootstrap without -o')
    languages = select(LANGUAGES if args.languages is None else args.languages.split(','))
    inputs = sources(languages)
    if args.sources:
        print(*inputs, sep='\n')
        return
    options = [*inputs, *portable_options(languages)]
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_COMPILER_PROFILE='0')
    if args.check:
        subprocess.run([HOST, 'check', *options], cwd=ROOT, env=env, check=True)
        return
    prepare_libraries(languages)
    if args.output:
        output = args.output.absolute()
        subprocess.run([HOST, 'build', *options, '--target', 'zx', '-o', output],
                       cwd=ROOT, env=env, check=True)
        return
    if not os.access(READER, os.X_OK):
        raise SystemExit(f'build the independent reader first: {READER}')
    with tempfile.TemporaryDirectory(prefix='ziran-bootstrap-') as directory:
        work = Path(directory)
        initial = input_digests(inputs)
        compiler = [HOST]
        hashes = []
        for stage in range(1, 4):
            image = work / f'compiler-{stage}.zx'
            result = subprocess.run([*compiler, 'build', *options, '--target', 'zx', '-o', image],
                                    cwd=ROOT, env=env)
            check_inputs(inputs, initial)
            result.check_returncode()
            subprocess.run([READER, image], cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
            hashes.append(digest(image))
            print(f'stage {stage}  {image.stat().st_size} bytes  {hashes[-1]}', flush=True)
            compiler = [HOST, 'run', image, '--']
        if len(set(hashes)) != 1:
            raise SystemExit('compiler images differ between bootstrap stages')
        if args.gpu:
            gpu_hash = check_gpu(image, options, work, env)
            check_inputs(inputs, initial)
            if gpu_hash != hashes[0]:
                raise SystemExit('GPU-generated compiler produced a different compiler image')
            print(f'GPU native rebuild  {gpu_hash}', flush=True)
        # A compiler that merely reproduces its own image cannot pass this check.
        fixture = work / 'main.c'
        fixture.write_text('volatile double limit = 1.7976931348623157e308;\n'
                           'int main(void) { return limit < 1e308 || 6 * 7 != 42; }\n')
        for label, command in [('host', [HOST]), ('guest', compiler)]:
            image = work / f'{label}.zx'
            subprocess.run([*command, 'build', fixture, '--target', 'zx', '-o', image],
                           cwd=ROOT, env=env, check=True)
            subprocess.run([READER, image], cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
        if digest(work / 'host.zx') != digest(work / 'guest.zx'):
            raise SystemExit('portable compiler produced a different smoke-test image')
        subprocess.run([HOST, 'run', work / 'guest.zx'], cwd=ROOT, env=env, check=True)
        check_publish(compiler, fixture, work, env)


if __name__ == '__main__':
    try:
        main()
    except subprocess.CalledProcessError as error:
        raise SystemExit(f'{error.cmd[0]} failed with status {error.returncode}') from None
