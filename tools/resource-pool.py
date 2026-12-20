"""Check the ZX01 Bytes and Resources tables from a supplied ziran-compile."""

from pathlib import Path
import struct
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
    pos = 16

    def word():
        nonlocal pos
        value, = struct.unpack_from('<I', image, pos)
        pos += 4
        return value

    def blob(width):
        nonlocal pos
        size = width * word()
        data = image[pos:pos + size]
        pos += size
        padding = -size % 4
        assert image[pos:pos + padding] == bytes(padding)
        pos += padding
        return data

    text = [blob(2).decode('utf-16-le') for _ in range(word())]
    pool = [blob(1) for _ in range(word())]
    # The writer ends with the resource vector, three entry words and no locations.
    pos = len(image) - 4 * (5 + 2 * len(payloads))
    assert word() == len(payloads)
    rows = [(text[word()], pool[word()]) for _ in payloads]
    assert rows == [(kinds[i][1], data) for i, data in enumerate(payloads)], rows
    assert pool == list(dict.fromkeys(payloads)), pool
    return len(image)


if __name__ == '__main__':
    compiler = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        a, b = b'\x80\0abc', b'\x80\0abd'
        different = check(compiler, root, [a, b])
        identical = check(compiler, root, [a, a])
        assert different - identical == 12
        check(compiler, root, [b'', b'', b'\0', b'\0\0'])
        check(compiler, root, [a, b, a, a + b'\0\0\0'])
        # A length of 64 samples every third byte. Force a hash collision and
        # then reuse each payload, including the one behind the bucket head.
        x, y = bytes(64), b'\0\xff' + bytes(62)
        check(compiler, root, [x, y, x, y])
        print(f'ZX01 resources passed: {different} -> {identical} bytes for a 5-byte duplicate')
