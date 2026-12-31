"""Compare complete programs across independent source and prelink builds."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from test_tree_boundaries import OBJECT_CASES
from library_records import check_inputs, check_owners, ensure, generate, groups_for, SHARED

ROOT = Path(__file__).resolve().parents[3]
PROBES, JS = groups_for({'typescript'})['javascript']
LUA, LUA_FILES = groups_for({'lua'})['lua']


def build(source, output, *, error=None, **options):
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_COMPILER_PROFILE='1',
               ZIRAN_DUMP_TYPES='1')
    for key in ('ZIRAN_PRELINK_WRITE', 'ZIRAN_PRELINK_READ'):
        env.pop(key, None)
    env.update(options)
    run = subprocess.run([ROOT / 'build/ziran-compile', 'build', source, '--target', 'zx',
                          '-o', output], env=env, text=True, capture_output=True)
    if error:
        assert run.returncode and error in run.stderr, run.stderr[:240]
        return
    assert run.returncode == 0, run.stderr[:240]
    diagnostics = [line for line in run.stderr.splitlines() if not line.startswith('{"compiler_profile":')]
    report = next(json.loads(line) for line in run.stderr.splitlines()
                  if line.startswith('{"compiler_profile":'))
    assert not report['incomplete']
    records = report['records']
    libraries = [r for r in records if '/modules/' in r['module'] and r['phase'].startswith('c99.')]
    parsed = [Path(r['module']).name for r in libraries if r['phase'] == 'c99.parse']
    counts = {r['phase']: r['count'] for r in records if r['phase'].startswith('library.')}
    # Include compiler-owned helpers outside modules/ as well as SDK libraries.
    counts['c99.modules.parsed'] = sum(r['count'] for r in records if r['phase'] == 'c99.modules.parsed')
    return parsed, diagnostics, counts


def execute(path):
    return subprocess.run([ROOT / 'build/ziran-run', path], check=True, capture_output=True).stdout


def check_cache(folder):
    try:
        check_inputs('probe', {'host': 'old', 'sources': {'main.h': 'old'}},
                     {'host': 'new', 'sources': {}}, 'during generation')
    except RuntimeError as error:
        assert str(error).endswith('host, sources/main.h')
    else:
        raise AssertionError('a changed host and deleted header must invalidate generation')
    try:
        check_owners({'lua': ({}, {'lua-state': Path('state.c')}), 'other': ({}, {'lua-state': Path('state.c')})})
    except ValueError as error:
        assert 'lua-state.c.zlib in lua and other' in str(error)
    else:
        raise AssertionError('overlapping library groups can overwrite each other')
    ensure({'c99'}, folder)
    assert not list(folder.iterdir())
    with ThreadPoolExecutor(max_workers=3) as pool:
        list(pool.map(lambda _: ensure({'lua'}, folder), range(3)))
    shared = {'parents.c.zlib', 'string-number.c.zlib'}
    assert {p.name for p in folder.glob('*.zlib') if not p.name.startswith('lua-')} == shared
    lua = json.loads((folder / 'lua.json').read_text())['inputs']['sources']
    assert 'modules/lua/state.c' in lua and 'modules/lua/library.h' in lua
    assert 'modules/javascript/console.c' not in lua
    before = {p: p.stat().st_mtime_ns for p in folder.glob('*.zlib')}
    ensure({'kotlin'}, folder)
    calendar = json.loads((folder / 'calendar.json').read_text())['inputs']['sources']
    assert 'src/compiler/shared/jvm/calendar.c' in calendar
    assert 'modules/javascript/regexp-pattern.c' in calendar
    assert (folder / 'jvm-operators.c.zlib').is_file()
    assert not (folder / 'jvm-numeric.c.zlib').exists()
    ensure({'java'}, folder)
    assert (folder / 'jvm-numeric.c.zlib').is_file()
    generate(folder)
    assert all(p.stat().st_mtime_ns == stamp for p, stamp in before.items())
    manifest = folder / 'javascript.json'
    info = json.loads(manifest.read_text())
    sources = info['inputs']['sources']
    assert not any(name.startswith('modules/lua/') for name in sources)
    assert 'src/compiler/frontends/c99/include/ziran_value.h' in sources
    # Simulate stamps from a different SDK without changing the shared checkout.
    for section, key in [('sources', 'modules/json/reader.h'), ('sources', 'modules/javascript/console.c'),
                         ('units', 'console-no-json'), (None, 'host'), (None, 'generator')]:
        stale = json.loads(manifest.read_text())['inputs']
        target = stale[section] if section else stale
        assert target[key]
        target[key] = 'outdated'
        manifest.write_text(json.dumps(dict(info, inputs=stale)))
        ensure({'go', 'typescript'}, folder)
        assert json.loads(manifest.read_text()) == info
    record = folder / 'console-no-json.c.zlib'
    original = record.read_bytes()
    record.write_bytes(original[:-1])
    ensure({'typescript'}, folder)
    assert record.read_bytes() == original
    record.unlink()
    ensure({'typescript'}, folder)
    assert record.read_bytes() == original


def check_declarations(folder):
    # These packages use explicit C type declarations. Replay must bind the
    # saved nodes and preserve both the checked types and the linked program.
    groups = groups_for({'typescript'})
    for group, record in [('schedule', 'process-schedule'), ('text', 'text-utf8')]:
        for name, text in groups[group][0].items():
            source = folder / name
            source.write_text(text)
            baseline, replay = folder / 'written.zx', folder / 'replayed.zx'
            parsed, types, before = build(source, baseline, ZIRAN_PRELINK_WRITE=str(folder))
            data = (folder / (record + '.c.zlib')).read_bytes()
            assert b'export declare ' not in data, name
            remaining, restored, after = build(source, replay, ZIRAN_PRELINK_READ=str(folder))
            assert parsed and not remaining and not after['c99.modules.parsed'], name
            assert before['c99.modules.parsed'] == after['library.records.read'], name
            assert types == restored and baseline.read_bytes() == replay.read_bytes(), name
    source.write_text('import { byteLength } from "ziran/text/utf8"; byteLength(42);')
    build(source, folder / 'bad.zx', error='TS2345', ZIRAN_PRELINK_READ=str(folder))


def check_object_layouts(folder):
    for name, text in OBJECT_CASES.items():
        source = folder / name
        source.write_text(text)
        baseline, replay = folder / 'source.zx', folder / 'read.zx'
        parsed, types, before = build(source, baseline)
        remaining, restored, after = build(source, replay, ZIRAN_PRELINK_READ=str(folder))
        assert 'object.c' in parsed and 'string-number.c' in parsed, (name, parsed)
        number_first = parsed.index('string-number.c') < parsed.index('object.c')
        assert number_first == (name == 'number-first.js'), name
        assert 'console.c' in parsed and ('json.c' in parsed) == (name == 'object-json.ts'), name
        assert not remaining and not after['c99.modules.parsed'], name
        assert before['c99.modules.parsed'] == after['library.records.read'], name
        assert types == restored and baseline.read_bytes() == replay.read_bytes(), name
        assert execute(replay) == execute(baseline), name


def main(folder):
    with tempfile.TemporaryDirectory(prefix='declarations-') as tmp:
        check_declarations(Path(tmp))
    check_cache(folder)
    check_object_layouts(folder)
    # Lua and JavaScript both export json.c, with distinct records and symbols.
    source = folder / 'decode.lua'
    source.write_text(groups_for({'lua'})['lua-json'][0]['decode.lua'] + '\n')
    baseline, replay = folder / 'decode-native.zx', folder / 'decode-records.zx'
    parsed, types, _ = build(source, baseline)
    remaining, restored, counts = build(source, replay, ZIRAN_PRELINK_READ=str(folder))
    assert 'json.c' in parsed and not remaining and not counts['c99.modules.parsed']
    assert types == restored and baseline.read_bytes() == replay.read_bytes()
    assert execute(replay) == b'1.25\n'
    # Exercise real imports even when a language's Hello World uses no C.
    for fixture in ('python/tests/main.py', 'pascalscript/tests/branches.ps',
                    'pascalscript/tests/pointers.ps', 'go/tests/bytes.go',
                    'kotlin/tests/BinaryInput.kt', 'kotlin/tests/Background.kt',
                    'kotlin/tests/Format.kt', 'kotlin/tests/Selectors.kt', 'kotlin/tests/Sets.kt'):
        source = ROOT / 'src/compiler/frontends' / fixture
        baseline, replay = folder / 'source.zx', folder / 'read.zx'
        parsed, types, before = build(source, baseline)
        remaining, restored, after = build(source, replay, ZIRAN_PRELINK_READ=str(folder))
        assert parsed and not remaining, (fixture, parsed, remaining)
        assert before['c99.modules.parsed'] == after['library.records.read'], (fixture, before, after)
        assert after['c99.modules.parsed'] == 0, (fixture, after)
        assert types == restored and baseline.read_bytes() == replay.read_bytes(), fixture
        print(fixture, before['c99.modules.parsed'], '-> 0', flush=True)
    sources = [ROOT / 'examples/hello-world' / ('main.' + ext) for ext in ('java', 'ts', 'py', 'lua')]
    # Keep the corruption probe on a program that actually imports helpers.
    for ext, text in [('kt', 'fun main() { val message = "Hello World"; println(message) }'),
                      ('go', 'package main\nimport "fmt"\nfunc main() { fmt.Println("Hello World") }'),
                      ('js', 'function plus(a,b){return a+b} console.log(plus("3",4), +"2.3e4", (plus("3",4) & 7), [1,2].join("-"))')]:
        path = folder / ('main.' + ext)
        path.write_text(text + '\n')
        sources.append(path)
    go = folder / "calc.go"
    go.write_text('package main\nimport "fmt"\nfunc main() { x := []int{2,3}; fmt.Println(x[0]+x[1]) }\n')
    sources.append(go)
    sources.extend(ROOT / "examples/lua-total" / ("main." + ext) for ext in ("ts", "py", "lua"))
    java = folder / "Main.java"
    java.write_text('class Main { public static void main(String[] args) { int x = 3; System.out.println("x=" + x); } }\n')
    sources.append(java)
    ts = folder / 'operators.ts'
    ts.write_text('function add(a: any, b: any) { return a + b; } console.log(add("a", 3), add("3", 4) & 7, [1, 2].join("-"));\n')
    sources.append(ts)
    for name, text in {**PROBES, 'families.lua': LUA['families.lua']}.items():
        path = folder / name
        path.write_text(text + '\n')
        sources.append(path)
    targets = {name + '.c' for name in (*SHARED, *JS, 'regexp', 'regexp-pattern', 'temporal-state')
               if name != 'console-no-json'}
    lua = {path.name for path in LUA_FILES.values()}
    targets.update(lua)
    seen = set()
    for source in sources:
        baseline = folder / 'source.zx'
        replay = folder / 'read.zx'
        parsed, types, _ = build(source, baseline)
        selected = targets.intersection(parsed)
        # One producer, multiple consumers with different pools and function bases.
        if selected:
            for name in selected:
                prefix = 'lua-' if name in lua else ''
                package = 'lua' if name in lua else 'javascript'
                data = (folder / (prefix + name + '.zlib')).read_bytes()
                assert f'package://ziran/{package}/{name}'.encode() in data
                if name == 'string-number.c':
                    assert b'stringNumber' in data and b'string_number' in data
                if name == 'parents.c':
                    assert b'listParent' in data and b'textParent' in data
                if name == 'operators.c':
                    assert b'bit_and' in data and b'bitAnd' in data
            seen.update(selected)
        remaining, restored, counts = build(source, replay, ZIRAN_PRELINK_READ=str(folder))
        assert remaining == [name for name in parsed if name not in selected], remaining
        assert counts['c99.modules.parsed'] == 0, (source, counts)
        assert counts.get('library.records.read', 0) == len(selected), counts
        if selected:
            assert counts['library.functions.restored'] and counts['library.initializers.restored']
        assert types == restored, source
        assert baseline.read_bytes() == replay.read_bytes(), source
        if source.suffix in (".kt", ".js"):
            actual = execute(replay)
            expected = b"Hello World\n" if source.suffix == ".kt" else b"34 23000 2 1-2\n"
            assert execute(baseline) == actual == expected, actual
            print(actual)
        print(source.suffix, baseline.stat().st_size, parsed, '->', remaining, counts)
    assert seen == targets, targets - seen
    record = folder / 'string-number.c.zlib'
    producer = folder / 'main.kt'
    record.write_bytes((folder / 'parents.c.zlib').read_bytes())
    build(producer, replay, error='different library identity', ZIRAN_PRELINK_READ=str(folder))
    record.write_bytes(record.read_bytes()[:-1])
    build(producer, replay, error='damaged library record', ZIRAN_PRELINK_READ=str(folder))


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='prelink-') as directory:
        main(Path(directory))
