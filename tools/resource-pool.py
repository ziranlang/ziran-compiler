"""Check the ZX01 Bytes and Resources tables from a supplied ziran-compile."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile


def check(compiler, root, payloads):
    # Distinct MIME types keep even byte-identical imports distinct at link time.
    kinds = [('bin', 'application/octet-stream'), ('ttf', 'font/ttf'),
             ('otf', 'font/otf'), ('wav', 'audio/wav')]
    imports = []
    for i, data in enumerate(payloads):
        name = f'asset{i}.{kinds[i][0]}'
        (root / name).write_bytes(data)
        imports.append(f'import item{i} from "./{name}";')
    exports = ', '.join(f'item{i}' for i in range(len(payloads)))
    (root / 'main.ts').write_text('\n'.join(imports) + f'\nexport {{ {exports} }};\n')
    subprocess.run([compiler, 'build', 'main.ts', '-o', 'main.zx'], cwd=root, check=True)
    image = (root / 'main.zx').read_bytes()
    assert image[:4] == b'ZX01'
    # The compiler's checked reader locates each resource's payload in the
    # current layout; this check keeps no second copy of the table format.
    details = json.loads(subprocess.check_output(
        [compiler, 'inspect', 'main.zx', '--details'], cwd=root))
    resources = details['resources']
    rows = [(r['mime'], image[r['offset']:r['offset'] + r['size']]) for r in resources]
    assert rows == [(kinds[i][1], data) for i, data in enumerate(payloads)], rows
    # Equal payloads share one pool entry; different payloads never do.
    for a, first in zip(payloads, resources):
        for b, second in zip(payloads, resources):
            same = first['offset'] == second['offset']
            assert same == (a == b) or not a and not b and first['size'] == 0, (a, b)
    return len(image)


if __name__ == '__main__':
    compiler = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        a, b = b'\x80\0abc', b'\x80\0abd'
        different = check(compiler, root, [a, b])
        identical = check(compiler, root, [a, a])
        # A repeated payload is stored once, so the image shrinks.
        assert identical < different, (different, identical)
        check(compiler, root, [b'', b'', b'\0', b'\0\0'])
        check(compiler, root, [a, b, a, a + b'\0\0\0'])
        # A length of 64 samples every third byte. Force a hash collision and
        # then reuse each payload, including the one behind the bucket head.
        x, y = bytes(64), b'\0\xff' + bytes(62)
        check(compiler, root, [x, y, x, y])
        print(f'ZX01 resources passed: {different} -> {identical} bytes for a 5-byte duplicate')
