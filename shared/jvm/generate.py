"""Build the shared JVM index from the pinned SDK inventories."""
import argparse
from collections import Counter
from types import SimpleNamespace
from hashlib import sha256
import json
import math
from pathlib import Path
import runpy
import struct
import sys
import subprocess
import zipfile
from tempfile import NamedTemporaryFile

HERE = Path(__file__).resolve().parent
COVERAGE = HERE.parents[3] / 'tests/coverage'


def jdk_types():
    java = COVERAGE / 'java'
    data = subprocess.check_output(['java', '-Xmx384m', '--add-modules', 'ALL-SYSTEM',
                                    str(java / 'PublicApi.java'), '--metadata'], text=True)
    rows = []
    for line in data.splitlines():
        binary, flags = line.split('\t')
        canonical = binary.replace('$', '.')
        # Java 21 preview APIs require a different source contract.
        if canonical.startswith(('java.lang.foreign.', 'java.lang.ScopedValue',
                                 'java.lang.StringTemplate', 'java.util.concurrent.StructuredTaskScope')):
            continue
        if canonical in {'com.sun.source.tree.AnyPatternTree', 'java.lang.runtime.TemplateRuntime',
                         'java.util.FormatProcessor', 'java.util.concurrent.StructureViolationException'}:
            continue
        rows.append((canonical, binary, int(flags)))
    return sorted(rows)


def callback_records(api, types):
    interfaces, shared, java = api.interface_sets(types)
    additional = [row for _, rows in api.additional_sets(types) for row in rows]
    interfaces = interfaces + shared + java + api.boot_sets(types) + additional
    classes = api.xml_sets(types) + api.framework_sets(types)
    # Emit named contracts for listeners that also appear as parameters or
    # return values. The dependency list includes cycles (DOM Node/Document)
    # and is independent of import order and simple-name collisions.
    kinds = [(owner, methods, 0) for owner, methods in interfaces]
    kinds += [(owner, methods, 1) for owner, methods in classes]
    contracts = {'L' + owner + ';' for owner, _, _ in kinds}
    refs = {t for _, methods, _ in kinds for t in api.references(methods)}
    symbols = {t: '$sdk_' + api.reference_name(t).replace('.', '_') for t in refs & contracts}
    if len(set(symbols.values())) != len(symbols):
        raise ValueError('Duplicate Android callback type symbol')

    def member_type(t):
        if t in symbols:
            return symbols[t] + '|null'
        if t.startswith('[') and t[1:] in symbols:
            return '(' + member_type(t[1:]) + ')[]'
        return api.storage(t)

    records = {}
    for owner, methods, kind in kinds:
        overloads = []
        parts = []
        names = Counter(name for name, _, _, _ in methods)
        shapes = Counter((name, len(args)) for name, _, args, _ in methods)
        slots = set()
        for name, _, args, result in methods:
            params = ','.join(f'p{i}:{member_type(t)}' + ('|null' if t.startswith('[') and api.reference(t[1:]) else '')
                              for i, t in enumerate(args))
            if names[name] > 1:
                # Distinct arities need no type selection. Equal arities use
                # the complete static Java signature, including array rank.
                parameter = ''
                if shapes[name, len(args)] > 1:
                    parameter = ','.join(api.java_type(t, qualified=True) for t in args)
                overloads.extend((name, api.java_type(result), str(len(args)), parameter))
                suffix = parameter.replace('.', '$').replace(',', '$$').replace('[]', '$array')
                name += '$$' + (suffix or f'arity{len(args)}')
            if name in slots:
                raise ValueError(f'Duplicate dispatch slot {owner}.{name}')
            slots.add(name)
            parts.append(('abstract ' if kind else '') + f'{name}({params}):{member_type(result)};')
        canonical = owner.replace('/', '.').replace('$', '.')
        symbol = symbols.get('L' + owner + ';', '')
        edges = [api.reference_name(t) for t in api.references(methods) if t in symbols]
        records['!C' + canonical] = (''.join(parts), symbol, str(kind), *edges, '', *overloads, '')
    for t, method in api.FUNCTIONS.items():
        records['!C' + api.reference_name(t)] = (method, '', '0', '', '')
    for t in refs - symbols.keys() - api.FUNCTIONS.keys():
        records['!R' + api.reference_name(t)] = (api.storage(t),)
    for t in api.ENUM_VALUES:
        records['!M' + api.reference_name(t)] = (api.enum_marker(t),)
    return records


def metadata(rows, jar, run):
    # A leading ! cannot collide with a Java identifier. Keep separate
    # namespaces for platform-specific class flags and enum order.
    records = {}
    names = set()
    types = [dict(row, modifiers=row['enum_modifiers']) if 'enum_modifiers' in row else row
             for row in rows if 'modifiers' in row or 'enum_modifiers' in row]
    for row in sorted(types, key=lambda r: r['name']):
        # Shared javax and XML literals are handled by the Java type table.
        if row['name'].startswith(('javax.', 'org.xml.', 'org.w3c.')) and not row['name'].startswith('javax.microedition.'):
            continue
        if row['name'] in names:
            raise ValueError(f'Duplicate canonical SDK name: {row["name"]}')
        if row.get('binary_only', False) != (not row['modifiers'] & run.ACC_PUBLIC):
            raise ValueError(f'Unsupported SDK enclosing class visibility: {row["name"]}')
        names.add(row['name'])
        binary = row['id'].replace('/', '.')
        records['!A' + row['name']] = (binary, str(row['modifiers']))
    names = {}
    with zipfile.ZipFile(jar) as sdk:
        for entry in sdk.namelist():
            if not entry.startswith('java/') or not entry.endswith('.class'):
                continue
            info = {}
            access, owner, _, _ = run.parse_class(sdk.read(entry), entry, type_info=info)
            if not run.visible(access):
                continue
            binary = owner.replace('/', '.')
            canonical = binary.replace('$', '.')
            if canonical in names:
                raise ValueError(f'Duplicate SDK type {canonical}')
            names[canonical] = (binary, info['modifiers'])
    for name, (binary, flags) in names.items():
        records['!B' + name] = (binary, str(flags))
    for name, binary, flags in jdk_types():
        records['!J' + name] = (binary, str(flags))
    for row in rows:
        if row.get('member') == 'values':
            records['!E' + row['owner']] = (','.join(row['enum_names']),)
    for line in (COVERAGE / 'java/enums.tsv').read_text().splitlines():
        owner, *members = line.split('\t')
        records['!F' + owner] = (','.join(members),)
    callbacks = SimpleNamespace(**runpy.run_path(str(COVERAGE / 'android/callbacks/generate.py')))
    records.update(callback_records(callbacks, callbacks.read_types(jar)))
    return records


def generate(android, jdk, records):
    for key, kind, value in jdk:
        if isinstance(value, float) and not math.isfinite(value):
            expression = '0.0/0.0' if math.isnan(value) else ('-' if value < 0 else '') + '1.0/0.0'
        else:
            expression = json.dumps(value, allow_nan=False)
        records[key] = (kind, expression)
    for key, fields in android:
        if key in records:
            raise ValueError(f'Conflicting SDK constant: {key}')
        records[key] = fields

    # Versioned magic, ASCII SHA-256 of the entire remaining file, then a
    # little-endian count and absolute offsets. Each field ends in NUL.
    index = bytearray(struct.pack('<I', len(records)))
    start = 8 + 64 + 4 + 4 * len(records)
    data = bytearray()
    for key in sorted(records):
        index.extend(struct.pack('<I', start + len(data)))
        for field in (key, *records[key]):
            if '\0' in field:
                raise ValueError(f'NUL in JVM table record: {key}')
            data.extend(field.encode('ascii') + b'\0')
    payload = index + data
    digest = sha256(payload).hexdigest()
    header = ('/* Generated by shared/jvm/generate.py. */\n'
              f'static const char sdk_digest[] =\n    "{digest}";\n')
    return {'tables.bin': b'ZJVM0002' + digest.encode() + payload,
            'version.h': header.encode()}


def update(rows, supported, literal, check, jar, run):
    java = runpy.run_path(str(COVERAGE / 'java/constants.py'))
    jdk = sorted(java['constants']())
    manifest = ''.join(f"{kind}\t{key.replace('#', '.')}\n" for key, kind, _ in jdk)
    if manifest != (COVERAGE / 'java/constants.tsv').read_text():
        raise SystemExit('JDK inventory changed, regenerate tests/coverage/java/constants.py first')
    android = []
    for row in supported(rows):
        name = f'{row["owner"]}#{row["field"]}'
        access = ('@' + row['access_package'],) if 'access_package' in row else ()
        android.append((name, (*access, row['type'], literal(row))))
    for name, data in generate(android, jdk, metadata(rows, jar, run)).items():
        path = HERE / name
        if path.exists() and path.read_bytes() == data:
            continue
        if check:
            raise SystemExit(f'{name} differs from pinned SDKs, regenerate shared/jvm/generate.py')
        # Replace atomically so an existing native mapping remains valid.
        with NamedTemporaryFile(dir=HERE, delete=False) as output:
            output.write(data)
        Path(output.name).replace(path)
    print(f'{len(android)} Android and {len(jdk)} JDK constants')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    sys.path.insert(0, str(COVERAGE / 'android'))
    android = runpy.run_path(str(COVERAGE / 'android/constants.py'))
    run = android['run']
    pin = run.load_pin()
    jar = run.resolve_jar(pin)
    run.verify(jar, pin)
    update(android['inventory'](jar), android['supported'], android['literal'], args.check, jar, run)
