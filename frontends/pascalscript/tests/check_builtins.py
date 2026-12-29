"""Run Pascal Script builtin fixtures through source and saved ZX execution."""
from pathlib import Path
import subprocess
import tempfile

fixtures = Path(__file__).resolve().parent
ziran = fixtures.parents[4] / 'ziran'


def run(*args, error=None):
    result = subprocess.run([ziran, *args], capture_output=True, text=True, timeout=120)
    if error is None:
        assert result.returncode == 0, result
    else:
        assert result.returncode and error in result.stderr, result
    return result.stdout


with tempfile.TemporaryDirectory(prefix='ps-builtins-') as scratch:
    root = Path(scratch)
    for group in ('conversions', 'strings', 'math'):
        source = fixtures / f'builtin-{group}.ps'
        image = root / f'{group}.zx'
        expected = f'{group} ok\n'
        actual = run('run', source)
        assert actual == expected, (source, actual)
        run('build', source, '-o', image)
        actual = run('run', image)
        assert actual == expected, (image, actual)
        print(group, image.stat().st_size, 'bytes, source and ZX passed')

    invalid = root / 'invalid.ps'
    cases = [
        ('WriteLn(Round())', 'missing argument'),
        ("WriteLn(Copy('abc', 2))", 'missing argument'),
        ('WriteLn(Sqrt(1, 2))', 'too many arguments'),
        ("WriteLn(Pos('a', 2))", 'incompatible types'),
        ("WriteLn(Copy('abc', 1.5, 2))", 'incompatible types'),
        ('WriteLn(StrToInt(42))', 'incompatible types'),
        ('WriteLn(IntToStr(1.5))', 'incompatible types'),
        ("WriteLn(Power(2, '3'))", 'expected numeric'),
        ('WriteLn(Length(False))', 'expected string or array'),
        ("Delete('abc', 1, 2)", 'writable string variable'),
        ("Insert('x', 'abc', 1)", 'writable string variable'),
        ("WriteLn(Delete('abc', 1, 1))", 'procedure has no result'),
    ]
    for statement, diagnostic in cases:
        invalid.write_text(f'begin {statement} end.')
        run('check', invalid, error=diagnostic)
    print(len(cases), 'diagnostics passed')

    invalid.write_text("begin WriteLn(StrToInt('12x')) end.")
    image = root / 'invalid.zx'
    run('build', invalid, '-o', image)
    for path in (invalid, image):
        run('run', path, error='invalid integer')
    print('invalid integer rejected in source and ZX')
