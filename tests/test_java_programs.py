"""Small Java programs that print the same with Ziran as with the JDK."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
PROGRAMS = ROOT / 'src/compiler/frontends/java/tests/programs'
ARGUMENTS = {'Arguments': ['12', 'two words', 'é']}


def outputs(command, env=None):
    done = subprocess.run(command, env=env, capture_output=True, text=True, timeout=120)
    return done.stdout, done.stderr, done.returncode


def check(source, compiler, runner, work):
    name = source.stem
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT))
    image = work / f'{name}.zx'
    subprocess.run([compiler, 'build', source, '-o', image], env=env, check=True,
                   stdout=subprocess.DEVNULL, timeout=120)
    words = ARGUMENTS.get(name, [])
    wanted = outputs(['java', '-cp', work, name, *words])
    found = outputs([runner, image, *words], env)
    if not wanted[0] or found != wanted:
        return f'{name}:\nJDK   {wanted}\nZiran {found}'


def main():
    options = argparse.ArgumentParser(description=__doc__)
    options.add_argument('--compiler', default=ROOT / 'build/ziran-compile')
    options.add_argument('--runner', default=ROOT / 'build/ziran-run')
    options.add_argument('names', nargs='*')
    given = options.parse_args()
    sources = [p for p in sorted(PROGRAMS.glob('*.java'))
               if not given.names or p.stem in given.names]
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        subprocess.run(['javac', '-nowarn', '-Xlint:none', '-d', work, *sources], check=True,
                       stderr=subprocess.DEVNULL)
        with ThreadPoolExecutor(2) as pool:
            failed = list(filter(None, pool.map(
                lambda p: check(p, given.compiler, given.runner, work), sources)))
    if failed:
        raise SystemExit('\n'.join(failed))
    print(f'{len(sources)} Java programs print what the JDK prints')


if __name__ == '__main__':
    main()
