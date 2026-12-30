"""Check native and portable JVM table lookup without modifying installed data."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
HOST = ROOT / 'build/ziran-compile'
TABLE = Path('src/compiler/shared/jvm/constants.bin')
PROGRAMS = {
    'Main.java': '''import static android.graphics.Color.*;
class Main { public static void main(String[] args) {
  System.out.println(RED); System.out.println(Integer.MAX_VALUE);
} }
''',
    'main.kt': 'fun main() { println(android.graphics.Color.RED) }\n',
    'Plain.java': '''class Plain { static int twice(int x) { return x + x; }
  public static void main(String[] args) { int y = twice(2); } }
''',
    'main.c': 'int main(void) { return 0; }\n',
}


def check(work, guest):
    data = (ROOT / TABLE).read_bytes()
    bad = work / 'sdk'
    target = bad / TABLE
    target.parent.mkdir(parents=True)
    # The direct runner resolves host services beside itself, independently
    # of the guest SDK. It passes the image name as argv[1] (the command).
    (work / 'build').symlink_to(guest)
    (bad / 'modules').symlink_to(ROOT / 'modules', target_is_directory=True)
    for name, text in PROGRAMS.items():
        source = work / name
        source.write_text(text)
        needs = name in ('Main.java', 'main.kt')
        reference = None
        for label, command in [('native', [HOST]), ('portable', [HOST, 'run', guest, '--'])]:
            image = work / f'{name}-{label}.zx'
            args = [*command, 'build', source, '--target', 'zx', '-o', image]
            trace = work / 'opens'
            subprocess.run(['strace', '-f', '-qq', '-e', 'openat', '-P', ROOT / TABLE,
                            '-o', trace, *args], env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                           cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
            assert trace.read_text().count('openat(') == int(needs), (name, label, trace.read_text())
            actual = image.read_bytes()
            if reference is not None:
                assert reference == actual, (name, label)
            reference = actual
            if not needs:
                continue
            image.unlink()
            if label == 'portable':
                args = [ROOT / 'build/ziran-run', *args[len(command):]]
            for fixture, error in [(None, 'cannot open'), (b'ZJVM0000' + data[8:80], 'incompatible'),
                                   (data[:8] + b'0' * 64 + data[72:80], 'incompatible'),
                                   (data[:79], 'corrupt'), (data[:-1] + b'!', 'corrupt')]:
                if fixture is None:
                    target.unlink(missing_ok=True)
                else:
                    target.write_bytes(fixture)
                result = subprocess.run(args, cwd=work, env=dict(os.environ, ZIRAN_ROOT=str(bad)),
                                        capture_output=True, text=True)
                assert result.returncode and error + ' Java SDK constants' in result.stderr, (name, label, result.stderr)
                assert not image.exists()
        print(name, 'passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('guest', type=Path)
    with tempfile.TemporaryDirectory(prefix='jvm-tables-') as directory:
        check(Path(directory), parser.parse_args().guest.resolve())
