"""Exercise Pascal Script imports and event exports with the built compiler and runner."""
import os
from pathlib import Path
import subprocess
import tempfile

sdk = Path(__file__).resolve().parents[5]
compiler = sdk / 'build/ziran-compile'
runner = sdk / 'build/ziran-run'
env = dict(os.environ, ZIRAN_ROOT=str(sdk))
env.pop('ZIRAN_PS_BINDINGS', None)


def run(*args, error=None):
    result = subprocess.run(args, env=env, capture_output=True, text=True, timeout=30)
    if error is None:
        assert result.returncode == 0, result
    else:
        assert result.returncode and error in result.stderr, result
    return result.stdout


with tempfile.TemporaryDirectory(prefix='ps-bindings-') as directory:
    root = Path(directory)
    script = root / 'sample.ps'
    descriptor = root / 'sample.ps.bindings'
    consumer = root / 'consumer.ts'
    image = root / 'sample.zx'
    provider = root / 'provider.c'
    provider.write_text('''#include <zx.h>
static Value scale(Value input) {
  return zxv_number(3 * zx_number(input));
}
static void zx_module_init(void) {
  zxv_export("scaleValue", zxv_callback(scale));
}
''')
    (root / 'device.ts').write_text('''
export function adjust(label: string, active: boolean, cell: {v: number}): void {
  if (label === "input" && active) cell.v += 2;
}
''')
    descriptor.write_text('''
import Sensor.Scale(Integer):Integer = ./provider.c#scaleValue
import Sensor.Adjust(String, Boolean, var Integer) = ./device.ts#adjust
export OnSample(Integer,var Integer):Integer
export OnReset()
''')
    script.write_text('''
function onsample(n: Integer; var total: Integer): Integer;
begin
  total := SENSOR.Scale(n);
  Sensor.Adjust('input', true, total);
  Result := total + 1
end;
begin end.
''')
    consumer.write_text('''
import {print} from 'ziran';
import {OnSample} from './sample.ps';
const cell = {v: 0};
print(OnSample(4, cell));
print(cell.v);
''')
    run(compiler, 'build', consumer, '-o', image)
    assert run(runner, image) == '15\n14\n'
    print('ZX event export, C provider, typed provider and var writeback passed')

    shared = descriptor.rename(root / 'shared.bindings')
    shared.write_text(shared.read_text().replace("./provider.c", str(provider)))
    env['ZIRAN_PS_BINDINGS'] = str(shared)
    script.write_text('begin WriteLn(Sensor.Scale(7)) end.')
    run(compiler, 'build', script, '-o', image)
    assert run(runner, image) == '21\n'
    cases = [
        ('begin Sensor.Scale(true) end.', 'incompatible types'),
        ("begin Sensor.Adjust('input', true, 0) end.", 'var argument'),
        ('begin Sensor.Scale(1,2) end.', "expected ')'"),
        ('begin Sensor.Scale end.', 'missing arguments'),
        ("begin Sensor.Adjust(1, true, 0) end.", "incompatible types"),
        ("procedure OnSample(n: Integer; var total: Integer); begin end; begin end.", "event signature mismatch"),
        ('procedure OnReset(n: Integer); begin end; begin end.', 'event'),
        ('function OnSample(n: Integer; total: Integer): Integer; begin end; begin end.', 'event'),
    ]
    for program, diagnostic in cases:
        script.write_text(program)
        run(compiler, 'check', script, error=diagnostic)
    shared.unlink()
    run(compiler, 'check', script, error='cannot open bindings')
    print('shared descriptor, missing descriptor and', len(cases), 'type diagnostics passed')
