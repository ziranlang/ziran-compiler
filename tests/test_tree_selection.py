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
    for paths in (units, sources):
        assert 'src/compiler/semantics/types/library.c' in paths
    native = 'build/ziran-compile-c99-tree'
    env = dict(os.environ, ZIRAN_ROOT=str(root))

    def run(*command):
        subprocess.run(command, env=env, check=True, cwd=root)

    run('make', '-s', '-j1', 'FRONTEND_PACKAGES=c99', 'COMPILER_UNITS=' + ' '.join(units),
        'COMPILER_SUFFIX=-c99-tree', 'COMPILER_SELECTION_FLAGS=' + ' '.join(flags), native)
    image = work / 'tree.zx'
    run(bootstrap.HOST, 'build', *sources, *options, '--target', 'zx', '-o', image)
    data = work / 'data.json'
    data.write_text(r'''{
  "nested": {"items": [1, -2.5e1, 0]}, "ok": true, "none": null,
  "title": "a\\b\u0021", "empty": {}, "list": []
}''')
    main = work / 'main.ts'
    main.write_text('import data from "./data.json";\n'
                    'console.log(data.title, data.nested.items[1], data.ok, data.none);\n')
    host = bootstrap.HOST
    output = work / 'main.zx'
    run(host, 'source', main, '-o', output)
    run('spec/zx-spec/build/zx01-check', output)
    assert subprocess.check_output(['build/ziran-run', output], env=env, cwd=root) == b'a\\b! -25 true null\n'
    for label, compiler in [('full', [bootstrap.HOST]), ('native', [native]),
                            ('portable', [bootstrap.HOST, 'run', image, '--'])]:
        output = work / (label + '.zx')
        run(*compiler, 'build', 'examples/hello-world/main.c', '--target', 'zx', '-o', output)
        assert output.read_bytes() == (work / 'full.zx').read_bytes(), label
        module = work / (label + '-json.zx')
        run(*compiler, 'build', data, '--target', 'zx', '-o', module)
        run(bootstrap.READER, module)
        assert module.read_bytes() == (work / 'full-json.zx').read_bytes(), label

    data.write_text('{"items": [false,]}')
    rejected = subprocess.run([native, 'source', data, '-o', work / 'bad.zx'],
                              env=env, cwd=root, capture_output=True, text=True)
    assert rejected.returncode and 'invalid JSON' in rejected.stderr, rejected.stderr
    assert not (work / 'bad.zx').exists()


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='tree-selection-') as directory:
        check(Path(directory))
