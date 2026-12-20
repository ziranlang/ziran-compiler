"""Offline regression checks. Pass the path to a freshly built ziran-compile."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile


def package(path, name, dependencies):
    path.mkdir(exist_ok=True)
    entries = {'index': {'source': 'index.ts'}}
    manifest = dict(name=name, entries=entries, assets=['asset.txt'], dependencies=dependencies)
    (path / 'index.ts').write_text('export const value = 1;\n')
    (path / 'zx-package.json').write_text(json.dumps(manifest))
    (path / 'asset.txt').write_text(name)


def check(root, compiler):
    app, peer = root / 'app', root / 'peer'
    app.mkdir()
    lock = app / 'ziran.lock'
    (app / 'main.ts').write_text('import { value } from "test/peer";\nexport const result = value;\n')
    (app / 'ziran.local.toml').write_text(
        '[links]\n"test/parent" = "../parent"\n"test/peer" = "../peer"\n')

    def git(*args):
        return subprocess.check_output(['git', '-C', peer, *args], text=True).strip()

    def run(*args, error=None):
        before = lock.read_bytes() if lock.exists() else None
        result = subprocess.run([compiler, *args], cwd=app, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if error is None:
            assert result.returncode == 0, result.stdout
        else:
            assert result.returncode and error in result.stdout, result.stdout
            assert (lock.read_bytes() if lock.exists() else None) == before

    def parent(pin):
        package(root / 'parent', 'test/parent', {'test/peer': pin})

    def requests(*names):
        (app / 'ziran.toml').write_text('[dependencies]\n' + ''.join(
            f'"test/{name}" = "latest"\n' for name in names))

    package(peer, 'test/peer', {})
    git('init', '-q')
    git('add', '.')
    git('-c', 'user.name=Fixture', '-c', 'user.email=fixture@example.org',
        'commit', '-qm', 'peer')
    head = git('rev-parse', 'HEAD')
    parent(head)
    requests('parent')
    package(peer, 'test/wrong', {})
    run('update', error='points to another package')
    package(peer, 'test/peer', {})
    for order in [('parent',), ('peer', 'parent'), ('parent', 'peer')]:
        requests(*order)
        run('update')
        record = json.loads(lock.read_text())['packages']['test/peer']
        assert record['local'] and record['commit'] == head
    run('install', error='linked locally and not published')
    build = ('build', 'main.ts', '-o', 'main.zx')
    run(*build)
    assert (app / 'main.zx').read_bytes()[:4] == b'ZX01'
    extra = peer / 'extra'
    extra.touch()
    run('update', error='is dirty')
    run(*build, error='is dirty')
    extra.unlink()
    (peer / 'asset.txt').write_text('changed')
    run('update', error='is dirty')
    git('add', 'asset.txt')
    run('update', error='is dirty')
    git('-c', 'user.name=Fixture', '-c', 'user.email=fixture@example.org',
        'commit', '-qm', 'move peer')
    moved = git('rev-parse', 'HEAD')
    run('update', error=f'is at {moved}')
    run(*build, error=f'is at {moved}')
    parent(moved + '+' + head)
    run('update', error=f'test/peer@{moved}+{head}')
    parent(moved[:8])
    run('update', error='invalid published version')
    parent(moved)
    requests('parent', 'peer', 'other')
    with (app / 'ziran.local.toml').open('a') as links:
        links.write('"test/other" = "../other"\n')
    package(root / 'other', 'test/other', {'test/peer': head})
    run('update', error=f'test/other requires test/peer@{head}')
    package(root / 'other', 'test/other', {'test/peer': moved})
    run('update')
    parent('latest')
    package(root / 'other', 'test/other', {'test/peer': 'latest'})
    extra.touch()
    run('update')
    assert 'commit' not in json.loads(lock.read_text())['packages']['test/peer']
    extra.unlink()
    with (app / 'ziran.toml').open('w') as manifest:
        manifest.write(f'[dependencies]\n"test/peer" = "{moved}"\n')
    run('update', error='ziran.toml requires test/peer@')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as directory:
        check(Path(directory), Path(sys.argv[1]).resolve())
    print('Package link pin checks passed')
