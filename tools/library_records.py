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
SHARED = {name: ROOT / 'modules/javascript' / (name + '.c') for name in ('parents', 'string-number')}
COMPILER = ROOT / 'src/compiler'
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


def inputs(probes, units, extra=()):
    paths = [*SHARED.values(), *units.values(), *extra]
    return dict(host=digest(HOST), generator=digest(Path(__file__)),
                probes=probes, units={name: str(path.relative_to(ROOT)) for name, path in units.items()},
                sources=dependencies(paths))


def record_names(units):
    return [name + '.c.zlib' for name in units]


def check_owners(groups):
    # Groups lock independently. Two manifests must never publish the same file.
    owners = {}
    for group, spec in groups.items():
        for name in record_names(spec[1]):
            if name in owners:
                raise ValueError(f'duplicate library record {name} in {owners[name]} and {group}')
            owners[name] = group


def check_inputs(group, before, after, stage):
    if before == after:
        return
    changed = []
    for key in before.keys() | after.keys():
        old, new = before.get(key), after.get(key)
        if isinstance(old, dict) and isinstance(new, dict):
            changed.extend(f'{key}/{name}' for name in old.keys() | new.keys()
                           if old.get(name) != new.get(name))
        elif old != new:
            changed.append(key)
    detail = ', '.join(sorted(changed)[:5])
    raise RuntimeError(f'{group} library inputs changed {stage}: {detail}')


def update(output, group, probes, units, extra=()):
    names = record_names(units)
    manifest = output / (group + '.json')
    with (output / (group + '.lock')).open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        initial = inputs(probes, units, extra)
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
            check_inputs(group, initial, inputs(probes, units, extra), 'during generation')
            stamp = staging / manifest.name
            stamp.write_text(json.dumps(dict(inputs=initial, records=records), sort_keys=True))
            for name in names:
                (staging / name).replace(output / name)
            stamp.replace(manifest)
            return initial


def groups_for(languages, *, portable=True):
    selected = set()
    providers = set()
    pending = list(languages)
    while pending:
        name = pending.pop()
        if name in selected:
            continue
        manifest = runpy.run_path(str(COMPILER / 'frontends' / name / 'package.py'))
        selected.add(name)
        pending.extend(manifest['PORTABLE_REQUIRES' if portable else 'REQUIRES'])
        providers.update(manifest.get('RECORD_PROVIDERS', ()))
    groups = {'shared': (BASE, SHARED)} if providers else {}
    for provider in sorted(providers):
        for group, spec in runpy.run_path(str(provider))['GROUPS'].items():
            if group in groups:
                raise ValueError(f'duplicate library group {group} in {provider}')
            groups[group] = spec
    check_owners(groups)
    return groups


def ensure(languages, output=DEFAULT, *, portable=True):
    groups = groups_for(languages, portable=portable)
    if not groups:
        return
    output.mkdir(parents=True, exist_ok=True)
    snapshots = {group: update(output, group, *spec) for group, spec in groups.items()}
    # A host rebuild or header edit between groups must not mix SDK revisions.
    for group, snapshot in snapshots.items():
        check_inputs(group, snapshot, inputs(*groups[group]), 'while preparing the SDK')


def generate(output):
    ensure((path.parent.name for path in (COMPILER / 'frontends').glob('*/package.py')), output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-o', '--output', type=Path, default=DEFAULT)
    generate(parser.parse_args().output)
