"""Check native and portable JVM table lookup without modifying installed data."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
HOST = ROOT / 'build/ziran-compile'
TABLE = Path('src/compiler/shared/jvm/tables.bin')
PROGRAMS = {
    'Main.java': '''import static android.graphics.Color.*;
class Main { public static void main(String[] args) {
  System.out.println(RED); System.out.println(Integer.MAX_VALUE);
} }
''',
    'main.kt': 'fun main() { println(android.graphics.Color.RED) }\n',
    'Types.java': '''import java.util.Map;
class Types { public static void main(String[] args) {
  System.out.println(Map.Entry.class.getName());
  System.out.println(java.lang.annotation.RetentionPolicy.RUNTIME.ordinal());
} }
''',
    'types.kt': 'fun main() { println(android.view.View.OnClickListener::class.java.name) }\n',
    'Click.java': '''import android.content.DialogInterface.OnClickListener;
import android.content.DialogInterface;
import android.view.View;
public class Click implements OnClickListener, DialogInterface {
    int total;
    public void cancel() { total = total + 1; }
    public void dismiss() { total = total + 2; }
    public void onClick(DialogInterface dialog, int which) {
        if (dialog != null && which == 7) dialog.cancel();
    }
    public static void main(String[] args) {
        Click instance = new Click();
        OnClickListener listener = instance;
        listener.onClick(instance, 7);
        System.out.println(instance.total == 1);
    }
}
''',
    'Plain.java': '''class Plain { static int twice(int x) { return x + x; }
  public static void main(String[] args) { int y = twice(2); } }
''',
    'Local.java': '''class Local { static int x = 9;
  public static void main(String[] args) { int y = Local.x; } }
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
        needs = name not in ('Plain.java', 'Local.java', 'main.c')
        reference = None
        for label, command in [('native', [HOST]), ('portable', [ROOT / 'build/ziran-run'])]:
            image = work / f'{name}-{label}.zx'
            args = [*command, 'build', source, '--target', 'zx', '-o', image]
            trace = work / 'opens'
            subprocess.run(['strace', '-f', '-qq', '-e', 'openat', '-P', ROOT / TABLE,
                            '-o', trace, *args], env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                           cwd=work, check=True, stdout=subprocess.DEVNULL)
            assert trace.read_text().count('openat(') == int(needs), (name, label, trace.read_text())
            actual = image.read_bytes()
            if reference is not None:
                assert reference == actual, (name, label)
            reference = actual
            if not needs:
                continue
            image.unlink()
            for fixture, error in [(None, 'cannot open'), (b'ZJVM0000' + data[8:80], 'incompatible'),
                                   (data[:8] + b'0' * 64 + data[72:80], 'incompatible'),
                                   (data[:79], 'corrupt'), (data[:-1] + b'!', 'corrupt')]:
                if fixture is None:
                    target.unlink(missing_ok=True)
                else:
                    target.write_bytes(fixture)
                result = subprocess.run(args, cwd=work, env=dict(os.environ, ZIRAN_ROOT=str(bad)),
                                        capture_output=True, text=True)
                assert result.returncode and error + ' Java SDK tables' in result.stderr, (name, label, result.stderr)
                assert not image.exists()
        print(name, 'passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('guest', type=Path)
    with tempfile.TemporaryDirectory(prefix='jvm-tables-') as directory:
        check(Path(directory), parser.parse_args().guest.resolve())
