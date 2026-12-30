"""Link the tree pipeline without the TypeScript parser in both compiler builds."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import bootstrap


def check(work):
    root = bootstrap.ROOT
    selected = {'c99'}
    # No translator is parser-independent yet. Exercise the real tree objects
    # and the C entry point together, without modifying the frontend package.
    package = bootstrap.TOOLS['load_package']('c99')
    package.USES_TREE = True
    with patch.dict(bootstrap.TOOLS, load_package=lambda name: package):
        inventory = (bootstrap.COMPILER / 'tools/sources.list').read_text().splitlines()
        units = bootstrap.language_sources(['src/compiler/' + p for p in inventory], selected)
        flags = bootstrap.selection_flags(selected)
        sources = bootstrap.sources(selected)
        options = bootstrap.portable_options(selected)
    assert not any('/frontends/typescript/' in path for path in units + sources)
    assert 'src/compiler/codegen/lower.c' in units and 'src/compiler/codegen/lower.c' in sources
    native = 'build/ziran-compile-c99-tree'
    env = dict(os.environ, ZIRAN_ROOT=str(root))

    def run(*command):
        subprocess.run(command, env=env, check=True, cwd=root)

    run('make', '-s', '-j1', 'FRONTEND_PACKAGES=c99', 'COMPILER_UNITS=' + ' '.join(units),
        'COMPILER_SUFFIX=-c99-tree', 'COMPILER_SELECTION_FLAGS=' + ' '.join(flags), native)
    image = work / 'tree.zx'
    run(bootstrap.HOST, 'build', *sources, *options, '--target', 'zx', '-o', image)
    for label, compiler in [('full', [bootstrap.HOST]), ('native', [native]),
                            ('portable', [bootstrap.HOST, 'run', image, '--'])]:
        output = work / (label + '.zx')
        run(*compiler, 'build', 'examples/hello-world/main.c', '--target', 'zx', '-o', output)
        assert output.read_bytes() == (work / 'full.zx').read_bytes(), label


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='tree-selection-') as directory:
        check(Path(directory))
