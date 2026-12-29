"""Check source execution, standalone image execution and compiler diagnostics."""
from pathlib import Path
import subprocess
import tempfile

fixtures = Path(__file__).resolve().parent
ziran = fixtures.parents[4] / 'ziran'


def run(*args, error=None):
    result = subprocess.run([ziran, *args], capture_output=True, text=True, timeout=120)
    if error is not None:
        assert result.returncode and error in result.stderr, result
    else:
        assert result.returncode == 0, result
    return result.stdout


with tempfile.TemporaryDirectory(prefix='ps-zx-') as scratch:
    root = Path(scratch)
    for file, expected in [('loops.ps', 'sum=14, fact=120\n-2/-1\n'),
                           ('open-array.ps', '0/1/true\ntrue\n'),
                           ('division.ps', '3/-3/3.5/3.5\nzero\n'),
                           ('fields.ps', '-1/1\n8/1/queen\n'),
                           ('procedural.ps', '12\n'),
                           ('cleanup.ps', '1\n2\nnormal\ncleanup\n5\ncleanup\n11\nearly\ninner\nouter\ncaught\n'),
                           ('events.script', 'tick 3\n'),
                           ('branches.ps', 'edge\n1\n3\nfour\nedge\n'),
                           ('dispatch.ts', 'direct\nfirst\nsecond\n15\n1:25\n'),
                           ('caller.ts', '2\ntrue\n4\nfalse\n')]:
        source = fixtures / file
        image = root / (source.stem + '.zx')
        assert run('run', source) == expected
        run('build', source, '-o', image)
        assert run('run', image) == expected
        print(file, image.stat().st_size, 'bytes, source and image passed')

    callbacks = root / 'callbacks.zx'
    run('build', fixtures / 'callbacks.Script', '-o', callbacks)
    metadata = run('inspect', callbacks)
    assert 'OnTick' in metadata and 'OnChange' in metadata, metadata[:500]
    assert 'OnUnused' not in metadata
    print('callback exports passed')

    invalid = root / 'invalid.ps'
    cases = [
        ('var x: array[1..2] of Boolean; procedure P(a: array of Integer); '
         'begin end; begin P(x) end.', 'incompatible types'),
        ('var x: array[1..2] of Integer; procedure P(var a: array of Integer); '
         'begin SetLength(a, 3) end; begin P(x) end.', 'incompatible types'),
        ('var x: Integer; begin x := 7.0 / 2 end.', 'incompatible types'),
        ('var x: Integer; begin x := 3 mod 2.0 end.', 'incompatible types'),
        ('begin try WriteLn(1) end end.', 'expected finally or except'),
        ('begin try except on E: Exception do Exit end end.', 'typed exception handlers'),
        ('begin with 1 do Exit end.', 'with requires a record'),
        ('var a: array of Integer; begin a := [true] end.', 'incompatible types'),
        ('var f: procedure; procedure A(n: Integer); begin end; begin f := @A end.',
         'incompatible types'),
        ('{$event evtTick:Absent} begin end.', 'expected callback procedure'),
        ('{$cmd ping:Go} procedure Go; begin end;', 'integer player parameter'),
        ('{$event evtTick:Step} {$event evtTick:Step} procedure Step; begin end;',
         'duplicate callback registration'),
        ('{$event evtTick:Step} procedure OnTick; begin end; procedure Step(i: Integer); begin end;',
         'event signature mismatch'),
        ('procedure P; forward; begin end.', 'unresolved forward'),
        ('procedure P(i: Integer); forward; procedure P(i: Boolean); begin end; begin end.',
         'forward signature mismatch'),
        ("begin case 3 of 'x': exit end end.", 'incompatible types'),
        ('var x: Integer; begin x := true end.', 'incompatible types'),
        ('begin if 1 then Exit end.', 'incompatible types'),
        ('const x = 1; begin x := 2 end.', 'writable variable'),
        ('procedure P(var a: Integer); begin end; begin P(2) end.', 'var argument'),
        ('begin Actions.Foo(1) end.', 'host binding required for actions'),
        ('begin WriteLn(42) end. extra', 'unexpected text'),
        ('begin Break end.', 'outside loop'),
    ]
    for program, diagnostic in cases:
        invalid.write_text(program)
        run('check', invalid, error=diagnostic)
    print(len(cases), 'diagnostics passed')
