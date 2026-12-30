"""Choose frontend tests from compiler paths, including nested repository pins."""
import argparse
from pathlib import Path
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
FRONTENDS = sorted({path.split('/')[1] for path in (ROOT / 'tools/sources.list').read_text().splitlines()
                    if path.startswith('frontends/')})


def git(repo, *args):
    return subprocess.check_output(['git', '-C', repo, *args], text=True).strip()


def changes(repo, base, head=None):
    names = git(repo, 'diff', '--name-only', '--no-renames', '--ignore-submodules=none',
                base, *([head] if head else []), '--').splitlines()
    if not head:
        names += git(repo, 'ls-files', '--others', '--exclude-standard').splitlines()
    return names


def affected(paths):
    selected = set()
    for path in paths:
        parts = path.split('/')
        if parts[:2] == ['shared', 'jvm']:
            selected.update(('java', 'kotlin'))
        elif len(parts) >= 2 and parts[0] == 'frontends' and parts[1] in FRONTENDS:
            selected.add(parts[1])
        else:
            return None  # Includes the driver, core, build rules and package contracts.
    if not selected:
        return None
    # A parser pin affects every consumer, including indirect consumers. A
    # partial checkout cannot establish the graph, so request the shared checks.
    consumers = {name: set() for name in FRONTENDS}
    for name in FRONTENDS:
        manifest = ROOT / 'frontends' / name / 'package.py'
        if not manifest.is_file():
            return None
        package = runpy.run_path(str(manifest))
        for dependency in (*package['REQUIRES'], *package['PORTABLE_REQUIRES']):
            if dependency not in consumers:
                return None
            consumers[dependency].add(name)
    pending = list(selected)
    while pending:
        added = consumers[pending.pop()] - selected
        selected.update(added)
        pending.extend(added)
    return sorted(selected)


def local_changes(repo):
    paths = changes(repo, 'HEAD')
    return paths or changes(repo, 'HEAD^', 'HEAD')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base')
    parser.add_argument('--list', action='store_true')
    args, flags = parser.parse_known_args()
    selected = affected(changes(ROOT, args.base) if args.base else local_changes(ROOT))
    if args.list:
        print(' '.join(selected or ['all']))
        return
    choices = [arg for name in selected or [] for arg in ('--frontend', name)]
    subprocess.run([sys.executable, '-B', ROOT / 'tools/standalone.py', '--check', *choices, *flags],
                   check=True)


if __name__ == '__main__':
    main()
