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

    env.pop('ZIRAN_PS_BINDINGS')
    descriptor.write_text('''
type TPoint = record X,Y: Integer; end;
type TPoints = array of TPoint;
type TNumbers = array of Integer;
type TPair = array[1..2] of Integer;
type TFlags = set of Byte;
type TArgs = array of const;
import Device.Move(var TPoint, TNumbers):TPoints = ./device.ts#move
import Device.Flags(TFlags):TFlags = ./device.ts#flags
import Device.Tags(TArgs):String = ./device.ts#tags
import Device.First(TPair):Integer = ./provider.c#first
import Device.Double(var TPoint,var TPoint) = ./device.ts#twice
export OnSample(var TPoint):TPoints
''')
    provider.write_text('''#include <zx.h>
static Value first(Value items) { return zx_get(items, 0); }
static void zx_module_init(void) { zxv_export("first", zxv_callback(first)); }
''')
    (root / 'device.ts').write_text('''
type Point = {x:number,y:number};
export function move(p:{v:Point}, steps:number[]):Point[] {
  p.v.x += steps[0];
  return [p.v, {x:steps[1],y:p.v.y}];
}
export function twice(p:{v:Point}, q:{v:Point}):void { p.v.x++; q.v.x++; }
export function flags(f:boolean[]):boolean[] { f[255] = true; return f; }
export function tags(a:{tag:string,v:any}[]):string {
  return a[0].tag+a[1].tag+a[2].tag+a[3].tag+a[3].v;
}
''')
    script.write_text('''
function OnSample(var p:TPoint):TPoints;
var flags:TFlags; pair:TPair;
begin
  pair[1] := 11;
  Device.Double(p,p);
  Result := Device.Move(p, [Device.First(pair), 9]);
  flags := [0];
  if (255 in Device.Flags(flags)) and not (255 in flags) then
    WriteLn(Device.Tags([1,1.0,true,'!']))
end;
''')
    consumer.write_text('''
import {print} from 'ziran';
import {OnSample} from './sample.ps';
const point = {v:{x:3,y:5}};
const points = OnSample(point);
print(point.v.x); print(points[0].x); print(points[1].x); print(points[1].y);
''')
    run(compiler, 'build', consumer, '-o', image)
    actual = run(runner, image)
    assert actual == 'ifbs!\n16\n16\n9\n5\n', actual
    print('ZX arrays, record var aliasing, sets and tagged array of const passed')
    for program, diagnostic in [
        ('var p:TPoint; begin Device.Move(p,[true]) end.', 'incompatible types'),
        ('begin Device.First([1]) end.', 'wrong array length'),
        ('var p:TPoint; begin Device.Tags([p]) end.', 'requires scalar elements'),
        ('var a:TPoints; begin Device.Move(a,[1]) end.', 'incompatible types'),
        ('var p:TPoint; begin Device.Move(p,[1,2]); p.Z:=0 end.', 'unknown record field'),
    ]:
        script.write_text(program)
        run(compiler, 'check', script, error=diagnostic)
    print('5 aggregate diagnostics passed')
