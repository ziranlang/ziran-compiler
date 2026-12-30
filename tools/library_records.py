"""Generate compiler-private SDK records by lowering ordinary programs before link."""
import argparse
import fcntl
import hashlib
import json
import os
import re
import runpy
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
HOST = ROOT / 'build/ziran-compile'
DEFAULT = ROOT / 'build/library-records'
LUA = {
    'total.lua': ('local function total(t) local n = 0; for _,v in ipairs(t) do n = n + v end; '
                  'return n end; print("sum: " .. total({2,3,5})); print("count: " .. #{"a","b"})'),
    'families.lua': 'print(type(_G))',
}
PROBES = {
    'operands.ts': ('function sum(a: number[]) { let n = 0; for (const v of a) n += v; return n } '
                    'console.log("sum: " + sum([2,3,5])); console.log("count: " + ["a","b"].length);'),
    'console.ts': 'function plus(a: any,b: any){return a+b} console.log(plus("3",4), +"2.3e4", (plus("3",4) & 7), [1,2].join("-"));',
    'simple.ts': 'function show(a: any){console.log(a)} show({x: 1});',
}


def generate_group(output, probes):
    output.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_PRELINK_WRITE=str(output.resolve()))
    env.pop('ZIRAN_PRELINK_READ', None)
    with tempfile.TemporaryDirectory(prefix='library-probes-') as directory:
        for name, text in probes.items():
            source = Path(directory) / name
            source.write_text(text + '\n')
            subprocess.run([HOST, 'build', source, '--target', 'zx', '-o', source.with_suffix('.zx')],
                           env=env, check=True, stdout=subprocess.DEVNULL)


# Dynamic Lua pulls in two JavaScript helpers with globals already owned by
# number_format.c. Always produce those helpers independently for replay.
BASE = {'parents.ts': 'let a: any = {}; a.toString();'}
SHARED = ('parents', 'string-number')
JS = ('operands', 'operators', 'json', 'console', 'console-no-json')
LUA_UNITS = ('lua', 'state', 'number_format', 'location', 'number_parse', 'base', 'text',
             'bit', 'coroutine', 'debug', 'ffi', 'io', 'jit', 'os', 'package', 'string', 'table')
COMPILER = ROOT / 'src/compiler'
PYTHON = {
    'python': ('printable', 'floats', 'os', 'builtin_io', 'exceptions', 'exception_registry',
               'awaiting', 'buffers', 'format', 'dictionary', 'edge', 'special_math',
               'json_strings', 'json_errors', 'slices', 'strings', 'string_methods', 'system'),
    'python-pathlib': ('os_path',),
    'python-codecs': ('codecs',),
    'python-struct': ('struct',),
    'json': ('reader',),
    'javascript': ('object', 'reflect', 'string-number', 'regexp', 'regexp-pattern',
                   'operands', 'operators', 'parents'),
}
EXTRA = {
    'python': ({'imports.py': ('import importlib, math, sys, os, struct\n'
                               'async def wait(x): await x\n'
                               'print(bytearray([1]), [1,2][1:])\n'
                               'print(__import__("json").dumps([1]))')},
               {'python-' + name: ROOT / 'modules' / package / (name + '.c')
                for package, names in PYTHON.items() for name in names}),
}
INCLUDE = re.compile(rb'^\s*#\s*include\s*([<"])([^">]+)[">]', re.MULTILINE)


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def dependencies(paths):
    # Follow SDK quoted includes relative to the including file, and angle
    # includes through the host compiler's portable headers, never /usr/include.
    pending = list(paths)
    inputs = {}
    while pending:
        path = Path(os.path.normpath(pending.pop()))
        name = str(path.relative_to(ROOT))
        if name in inputs:
            continue
        data = path.read_bytes()
        inputs[name] = hashlib.sha256(data).hexdigest()
        for delimiter, spelling in INCLUDE.findall(data):
            header = spelling.decode()
            local = path.parent / header
            if delimiter == b'"' and local.is_file():
                pending.append(local)
            else:
                pending.append(ROOT / 'src/compiler/frontends/c99/include' / header)
    return inputs


def inputs(group, probes, units, extra=()):
    modules = ROOT / 'modules'
    paths = [modules / 'javascript' / (name + '.c') for name in SHARED]
    if isinstance(units, dict):
        paths.extend(units.values())
    paths.extend(extra)
    if group == 'javascript':
        paths.extend(modules / 'javascript' / (name + '.c') for name in JS if name != 'console-no-json')
    if group == 'lua':
        paths.extend(modules / 'lua' / (name + '.c') for name in LUA_UNITS)
    return dict(host=digest(HOST), generator=digest(Path(__file__)),
                probes=probes, sources=dependencies(paths))


def record_names(group, units):
    prefix = 'lua-' if group == 'lua' else ''
    return [prefix + name + '.c.zlib' for name in units]


def check_owners(groups):
    # Groups lock independently. Two manifests must never publish the same file.
    owners = {}
    for group, spec in groups.items():
        for name in record_names(group, spec[1]):
            if name in owners:
                raise ValueError(f'duplicate library record {name} in {owners[name]} and {group}')
            owners[name] = group


def update(output, group, probes, units, extra=()):
    names = record_names(group, units)
    manifest = output / (group + '.json')
    with (output / (group + '.lock')).open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        initial = inputs(group, probes, units, extra)
        try:
            saved = json.loads(manifest.read_bytes())
            if saved == dict(inputs=initial, records={name: digest(output / name) for name in names}):
                return initial
        except (FileNotFoundError, ValueError):
            pass
        with tempfile.TemporaryDirectory(dir=output, prefix=group + '-') as directory:
            staging = Path(directory)
            generate_group(staging, probes)
            records = {name: digest(staging / name) for name in names}
            if initial != inputs(group, probes, units, extra):
                raise RuntimeError(f'{group} library inputs changed during generation')
            stamp = staging / manifest.name
            stamp.write_text(json.dumps(dict(inputs=initial, records=records), sort_keys=True))
            for name in names:
                (staging / name).replace(output / name)
            stamp.replace(manifest)
            return initial


def ensure(languages, output=DEFAULT):
    selected = set()
    providers = set()
    pending = list(languages)
    while pending:
        name = pending.pop()
        if name in selected:
            continue
        manifest = runpy.run_path(str(COMPILER / 'frontends' / name / 'package.py'))
        selected.add(name)
        pending.extend(manifest['REQUIRES'])
        providers.update(manifest.get('RECORD_PROVIDERS', ()))
    groups = {}
    if 'typescript' in selected or 'lua' in selected:
        groups['shared'] = BASE, SHARED
    if 'typescript' in selected:
        groups['javascript'] = PROBES, JS
        # The order of the imports determines which unit owns shared globals.
        modules = ROOT / 'modules'
        js = modules / 'javascript'
        mixed = ('export function sum(x:number[]){return x[0]+x[1]} '
                 'export function add(a:any,b:any){return a+b}')
        operators = {name: js / (name + '.c') for name in ('operands', 'operators')}
        groups['operands-first'] = (
            {'mixed.ts': mixed},
            {'operands-string-number': js / 'string-number.c',
             'operands-operators': js / 'operators.c'}, (js / 'operands.c',))
        groups['intl'] = (
            {'intl.ts': 'new Intl.NumberFormat().format(1);' + mixed},
            {'intl': js / 'intl.c', 'temporal-state': js / 'temporal-state.c',
             'number-operands': js / 'operands.c'}, (js / 'operators.c',))
        groups['schedule'] = (
            {'schedule.ts': 'import * as timers from "ziran/process/schedule";'},
            {'process-schedule': modules / 'process/schedule.c'})
        for package, entry, units in [('text', 'utf8', ('utf8', 'text')),
                                      ('bytes', 'hex', ('bytes',))]:
            paths = {name: modules / package / (name + '.c') for name in units}
            paths.update(operators)
            groups[package] = (
                {package + '.ts': f'import * as lib from "ziran/{package}/{entry}";' + mixed},
                {package + '-' + name: path for name, path in paths.items()},
                (modules / package / 'zx-package.json',) +
                ((modules / 'bytes/hex.ts',) if package == 'bytes' else ()))
    if 'lua' in selected:
        groups['lua'] = LUA, LUA_UNITS
    if 'python' in selected:
        groups['python'] = EXTRA['python']
    for provider in sorted(providers):
        for group, spec in runpy.run_path(str(provider))['GROUPS'].items():
            if group in groups:
                raise ValueError(f'duplicate library group {group} in {provider}')
            groups[group] = spec
    if not groups:
        return
    check_owners(groups)
    output.mkdir(parents=True, exist_ok=True)
    snapshots = {group: update(output, group, *spec) for group, spec in groups.items()}
    # A host rebuild or header edit between groups must not mix SDK revisions.
    for group, snapshot in snapshots.items():
        if snapshot != inputs(group, *groups[group]):
            raise RuntimeError(f'{group} library inputs changed while preparing the SDK')


def generate(output):
    ensure((path.parent.name for path in (COMPILER / 'frontends').glob('*/package.py')), output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-o', '--output', type=Path, default=DEFAULT)
    generate(parser.parse_args().output)
