"""Compare imported type namespaces with tsc, including declaration-only visits."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

SDK = Path(__file__).resolve().parents[3]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, default=SDK / 'build/ziran-compile')
    parser.add_argument('--runner', type=Path, default=SDK / 'build/ziran-run')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='type-namespace-') as temporary:
        work = Path(temporary)
        env = {key: os.environ[key] for key in ('PATH', 'LANG', 'LC_ALL') if key in os.environ}
        env['ZIRAN_ROOT'] = str(SDK)
        for key in ('HOME', 'XDG_CONFIG_HOME', 'XDG_DATA_HOME', 'XDG_CACHE_HOME'):
            path = work / key.lower()
            path.mkdir()
            env[key] = str(path)
        (work / 'api.ts').write_text('''export interface Library {
  ready(): boolean;
  image(id: string): number;
  name: string;
}
export interface ImageHandle { id: number; }
export type Box<T> = { value: T };
export namespace Nested {
  export interface Point { x: number; }
  interface Hidden { secret: number; }
  namespace HiddenSpace { export interface Point { secret: number; } }
  export namespace Deep { export interface Point { x: number; } }
}
namespace PrivateSpace { export interface Point { secret: number; } }
interface Private { secret: number; }
export const answer = 42;
''')
        (work / 'globals.d.ts').write_text(
            'declare module "ziran" { export function print(...values: unknown[]): void; }\n')

        def command(argv):
            return subprocess.run([str(arg) for arg in argv], cwd=work, env=env,
                                  capture_output=True, text=True, timeout=60)

        def tsc(source):
            return command([SDK / 'node_modules/.bin/tsc', '--strict', '--noEmit',
                            '--target', 'ES2022', '--module', 'ESNext',
                            '--moduleResolution', 'bundler',
                            str(work / 'globals.d.ts'), source])

        for kind in ('type', 'value'):
            prefix = 'import type * as API' if kind == 'type' else 'import * as API'
            provider = work / 'provider.ts'
            provider.write_text(prefix + ''' from "./api";
export type Shared = Omit<API.Library, "image"> & { image(id: string): string; };
export type Readiness = Pick<API.Library, "ready">;
export type Key = keyof API.Library;
export type Point = API.Nested.Point;
export type DeepPoint = API.Nested.Deep.Point;
export type Wrapped = API.Box<number>;
export interface Handle { native?: API.ImageHandle; }
''')
            consumer = work / 'consumer.ts'
            consumer.write_text('''import { print } from "ziran";
import type { Shared, Readiness, Key, Point, DeepPoint, Wrapped, Handle } from "./provider";
function read(lib: Shared, ready: Readiness, p: Point, box: Wrapped, key: Key, h: Handle): number {
  const image: string = lib.image("x");
  const name: string = lib.name;
  if (!lib.ready() || !ready.ready() || image !== "image" || name !== "local" || key !== "name") return 0;
  return p.x + box.value + (h.native?.id || 0);
}
const deep: DeepPoint = { x: 20 };
print(read({ ready: () => true, image: () => "image", name: "local" },
  { ready: () => true }, deep, { value: 21 }, "name", { native: { id: 1 } }));
''')
            oracle = tsc(consumer)
            assert oracle.returncode == 0, oracle.stdout + oracle.stderr
            image = work / 'consumer.zx'
            compiled = command([args.compiler, 'build', consumer, '-o', image])
            assert compiled.returncode == 0, compiled.stdout + compiled.stderr
            executed = command([args.runner, image])
            assert executed.returncode == 0 and executed.stdout.strip() == '42', executed

            direct = work / 'direct.ts'
            direct.write_text(prefix + ''' from "./api";
export const library: API.Library = { ready: () => true, image: () => 1, name: "local" };
''')
            checked = command([args.compiler, 'check', direct])
            assert checked.returncode == 0, checked.stdout + checked.stderr
            if kind == 'value':
                direct.write_text(prefix + ' from "./api";\nimport { print } from "ziran"; print(API.answer);\n')
                compiled = command([args.compiler, 'build', direct, '-o', image])
                assert compiled.returncode == 0, compiled.stdout + compiled.stderr
                executed = command([args.runner, image])
                assert executed.returncode == 0 and executed.stdout.strip() == '42', executed
            else:
                direct.write_text(prefix + ' from "./api";\nexport const value = API.answer;\n')
                oracle = tsc(direct)
                assert oracle.returncode != 0 and 'TS1361' in oracle.stdout + oracle.stderr, oracle
                rejected = command([args.compiler, 'check', direct])
                assert rejected.returncode != 0 and 'TS1361' in rejected.stdout + rejected.stderr, rejected

            for member in ('Missing', 'Private', 'Nested.Missing', 'Nested.Hidden',
                           'Nested.HiddenSpace.Point', 'PrivateSpace.Point'):
                invalid = work / 'invalid.ts'
                invalid.write_text(prefix + f' from "./api";\nexport type Bad = API.{member};\n')
                oracle = tsc(invalid)
                assert oracle.returncode != 0 and 'TS2694' in oracle.stdout + oracle.stderr, oracle
                rejected = command([args.compiler, 'check', invalid])
                assert rejected.returncode != 0 and 'TS2694' in rejected.stdout + rejected.stderr, rejected
            print(kind + ' namespace: declaration chain, nested/generic types, Omit/Pick/keyof, runtime and TS2694 parity passed')


if __name__ == '__main__':
    main()
