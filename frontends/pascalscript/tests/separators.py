"""Check Pascal Script block boundaries, controlled bodies and source locations."""
from pathlib import Path
import subprocess
import tempfile

ziran = Path(__file__).resolve().parents[5] / 'ziran'

with tempfile.TemporaryDirectory(prefix='ps-separators-') as scratch:
    root = Path(scratch)
    source = root / 'main.ps'
    part = root / 'steps.inc'
    image = root / 'main.zx'
    part.write_text('x := x + 2 { comment } Inc(x)')
    source.write_text('''var x, i: Integer;
procedure Step;
begin
  x := 1
  {$I steps.inc}
  for i := 1 to 2 do Inc(x);
  repeat Inc(x) Inc(x) until x >= 10
end;
begin
  Step WriteLn(x)
  begin x := 0 end x := x +
    2 if x = 2 then WriteLn(x) else WriteLn(0)
end.''')
    subprocess.run([ziran, 'build', source, '-o', image], check=True, timeout=120)
    assert subprocess.check_output([ziran, 'run', image], text=True, timeout=120) == '10\n2\n'
    image.unlink()
    source.write_text('var x: Integer; begin {$I steps.inc} end.')
    for statement, diagnostic in [
        ('if true then x := 1\nx := 2', "expected ';'"),
        ('while false do x := 1\nx := 2', "expected ';'"),
        ('for x := 1 to 2 do WriteLn(x)\nWriteLn(x)', "expected ';'"),
        ('repeat if true then x := 1\nuntil true', "expected ';'"),
        ('x := 1\n2', "expected ';'"),
        ('x := 1\nx + 2', "expected ':='"),
        ('case x of 1: x := 1\n2: x := 2 end', "expected ';'"),
    ]:
        part.write_text(statement)
        result = subprocess.run([ziran, 'build', source, '-o', image], text=True,
                                capture_output=True, timeout=120)
        assert result.returncode == 1 and not image.exists(), result
        assert f'{part}:2:' in result.stderr and diagnostic in result.stderr, result
    print('Pascal Script adjacent statements and seven invalid boundaries passed')
