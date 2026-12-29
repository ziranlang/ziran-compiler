"""Compile mission aggregate fixtures and compare both execution paths."""
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory

fixtures = Path(__file__).resolve().parent
ziran = fixtures.parents[4] / 'ziran'


def verify(command, source, *args, expected=None, error=None):
    result = run([ziran, command, source, *args], capture_output=True, text=True, timeout=120)
    if error:
        assert result.returncode and error in result.stderr, result
    else:
        assert not result.returncode, result
        if expected is not None:
            assert result.stdout == expected, result


cases = {
    'records': 'original=4/7/10\ncurrent=5/7/13\n',
    'sets': ('original\n1\n2\n3\n64\nunion\n0\n1\n3\n4\n64\n255\n'
             'difference\n1\n64\nintersection\n3\n255\n'),
    'dynamic': '1/0/19/20\n7/9\n19/0\n',
    'bounds': 'team\n99\n8/2\n',
}
with TemporaryDirectory(prefix='mission-aggregates-') as tmp:
    root = Path(tmp)
    for name, output in cases.items():
        source = fixtures / f'mission-{name}.ps'
        image = root / f'{name}.zx'
        verify('run', source, expected=output)
        verify('build', source, '-o', image)
        verify('run', image, expected=output)
        print(name, 'source and ZX passed', flush=True)

    # Large mission tables used to retain gigabytes of intermediate prefixes.
    source = root / 'table.ps'
    image = root / 'table.zx'
    rows = [f"'{i:04d}-{'x' * 120}'" for i in range(8192)]
    source.write_text('var a: array of array of String; begin a := [[], [' +
                      ','.join(rows) + ']]; WriteLn(Length(a[0]), \'/\', Length(a[1]), '
                      "'/', Copy(a[1][8191], 1, 4)) end.")
    verify('build', source, '-o', image)
    verify('run', image, expected='0/8192/8191\n')
    print('large nested array constructor passed', flush=True)

    # Keep long literal runs flat without changing subscript binding or
    # evaluating a set element twice.
    parts = '+'.join(["'abcdefgh'"] * 4096)
    members = ','.join(str(i % 180) for i in range(4096))
    source.write_text(f"""var a: String; s: set of Byte; calls: Integer;
function Next: Integer;
begin calls := calls + 1; Result := 200 + calls end;
begin
  a := 'x'; a := a + {parts} + 'yz'[2];
  WriteLn(Length(a), '/', Copy(a, 32768, 3));
  WriteLn('can''t' + #10 + 'stop');
  s := [Next, {members}, Next..Next, 255];
  WriteLn(calls, '/', s = [0..179, 201..203, 255])
end.""")
    verify('build', source, '-o', image)
    verify('run', image, expected="32770/ghz\ncan't\nstop\n3/true\n")
    print('long string and set constructors passed', flush=True)

    invalid = root / 'invalid.ps'
    for program, diagnostic in [
        ('var a: array[0..1 div 0] of Integer; begin end.', 'division by zero in array bound'),
        ('var a: array[2..1] of Integer; begin end.', 'invalid array bounds'),
        ('var a: record i: Integer end; begin a.j := 1 end.', 'unknown record field'),
        ('var a: record i: Integer end; begin a.i := true end.', 'incompatible types'),
        ('var a: array of Integer; begin a[true] := 1 end.', 'incompatible types'),
        ('type R = record i: Integer end; procedure P(const x:R); '
         'begin x.i := 1 end; begin end.', 'writable variable'),
        ('type R = record i: Integer end; procedure P(var i:Integer); begin end; '
         'procedure Q(const x:R); begin P(x.i) end; begin end.', 'var argument'),
    ]:
        invalid.write_text(program)
        verify('check', invalid, error=diagnostic)
    for declaration, statement, error in [
        ('array[-1..1] of Integer', 'a[-2] := 0', 'array index out of range'),
        ('array of Integer', 'SetLength(a,1); WriteLn(a[1])', 'array index out of range'),
        ('array of Integer', 'SetLength(a,-1)', 'invalid array length'),
        ('set of Byte', 'a := [256, 1 div 0]', 'set element out of range'),
        ('set of Byte', 'Include(a,256)', 'set element out of range'),
    ]:
        invalid.write_text(f'var a: {declaration}; begin {statement} end.')
        image = root / 'invalid.zx'
        verify('run', invalid, error=error)
        verify('build', invalid, '-o', image)
        verify('run', image, error=error)
    print('type, lvalue and runtime bounds diagnostics passed')
