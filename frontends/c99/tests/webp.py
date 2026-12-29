"""Compare the same C consumers against libwebp and saved ZX images."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import random
import re
import struct
import subprocess as sp
import tempfile

root = Path(__file__).resolve().parents[5]
driver = root / 'build/ziran-compile'
source = Path(__file__).resolve().with_suffix('.c')
NATIVE = ['-lwebp', '-lwebpdemux', '-lwebpmux']


def fields(stream):
    at = 0
    while at < len(stream):
        size = struct.unpack('>I', stream[at:at+4])[0]
        yield stream[at+4:at+4+size]
        at += 4 + size


def pack(files):
    return b''.join(struct.pack('>I', len(f)) + f for f in files)


def chunk(name, body):
    return name + struct.pack('<I', len(body)) + body + b'\0' * (len(body) & 1)


def riff(*chunks):
    body = b'WEBP' + b''.join(chunks)
    return b'RIFF' + struct.pack('<I', len(body)) + body


def split(webp):
    at = 12
    while at + 8 <= len(webp):
        size = struct.unpack('<I', webp[at+4:at+8])[0]
        yield [webp[at:at+4], bytearray(webp[at+8:at+8+size])]
        at += 8 + size + (size & 1)


def truncated(files, count, rng):
    """Cut files, some with sizes that hide the cut."""
    for k in range(count):
        webp = bytearray(rng.choice(files))
        if k % 3 == 0:
            webp = webp[:len(webp) - rng.randrange(12)]
        elif k % 3 == 1:
            webp = webp[:rng.randrange(len(webp) + 1)]
        else:
            webp = webp[:rng.randrange(20, len(webp) + 1) & ~1]
            webp[4:8] = struct.pack('<I', len(webp) - 8)
            if webp[12:15] == b'VP8' and webp[15:16] != b'X':
                webp[16:20] = struct.pack('<I', len(webp) - 20)
        yield bytes(webp)


def damaged(files, count, rng):
    for k in range(count):
        webp = bytearray(rng.choice(files))
        limit = len(webp) if k % 2 else min(len(webp), 80)
        for _ in range(rng.randrange(1, 4)):
            at = rng.randrange(limit)
            webp[at] = rng.randrange(256) if rng.randrange(2) else webp[at] ^ 1 << rng.randrange(8)
        # libwebp's muxer aborts on a chunk whose name is four zero bytes.
        if b'\0\0\0\0' not in [bytes(name) for name, _ in split(webp)]:
            yield bytes(webp)


def rearranged(files, count, rng):
    """Move, repeat, drop and shorten whole chunks, and change the flags."""
    for _ in range(count):
        parts = list(split(rng.choice(files)))
        for _ in range(rng.randrange(1, 4)):
            name, body = part = rng.choice(parts)
            what = rng.randrange(6)
            if what == 0:
                rng.shuffle(parts)
            elif what == 1:
                parts.insert(rng.randrange(len(parts) + 1), [name, bytearray(body)])
            elif what == 2 and len(parts) > 1:
                parts.remove(part)
            elif what == 3 and body:
                del body[rng.randrange(len(body)):]
            elif what == 4:
                parts.insert(rng.randrange(len(parts) + 1),
                             [rng.choice((b'teST', b'EXIF', b'ALPH', b'VP8X')),
                              bytearray(b'x' * 11)])
            elif name == b'VP8X' and body:
                body[0] ^= 1 << rng.randrange(8)
        yield riff(*(chunk(n, bytes(b)) for n, b in parts))


def suites(make):
    """Yield a name and files, in parts that can run side by side."""
    made = {kind: list(fields(sp.check_output([make, kind, str(count)])))
            for kind, count in (('lossy', 780), ('lossless', 600), ('animation', 150))}
    for kind, files in made.items():
        yield kind, files
        small = [f for f in files if len(f) < 3000]
        for name, change, count in (('truncated', truncated, 6000), ('damaged', damaged, 12000),
                                    ('rearranged', rearranged, 6000)):
            if name != 'rearranged' or kind == 'animation':
                yield f'{name} {kind}', list(change(small, count, random.Random(kind + name)))


def compare(actual, expected, files, what):
    a, b = actual.split(b'\n--\n'), expected.split(b'\n--\n')
    for k, (one, two) in enumerate(zip(a, b)):
        if one != two:
            raise SystemExit(f'{what} {k} {files[k][:400].hex() if k < len(files) else ""}\n'
                             f'ours\n{one[:1500].decode()}\nlibwebp\n{two[:1500].decode()}')
    assert len(a) == len(b) == len(files) + 1, (what, len(a), len(b))


def check(tmp, run_reader, run_writer, native_reader, native_writer, native_make):
    def one(job):
        number, (name, files) = job
        path = tmp/f'files{number}'
        path.write_bytes(pack(files))
        expected = sp.run([native_reader], stdin=path.open('rb'), stdout=sp.PIPE,
                          check=True).stdout
        compare(run_reader(path), expected, files, name)
        return f'{len(files)} {name}', expected.count(b' pixels '), expected.count(b' rejected')

    def written():
        ours, theirs = (list(fields(s)) for s in (run_writer(), sp.check_output([native_writer])))
        assert len(ours) == len(theirs)
        for k in range(0, len(ours), 3):
            assert ours[k:k+2] == theirs[k:k+2], (ours[k], theirs[k])
        files = ours[2::3], theirs[2::3]
        # libwebp must see the same pixels and metadata in both files. The
        # places and sizes of the images and of the files may differ.
        seen = []
        for part in files:
            text = sp.run([native_reader], input=pack(part), stdout=sp.PIPE, check=True).stdout
            seen.append([re.sub(rb' at \d+ \d+', b'', line) for line in text.split(b'\n')
                         if line[:5] not in (b'again', b'edite', b'plain', b'with ')])
        assert seen[0] == seen[1], next(x for x in zip(*seen) if x[0] != x[1])
        count = sum(len(f) > 0 for f in files[0])
        assert b' '.join(seen[0]).count(b'pixels') >= 2 * count
        same = sum(len(f) > 0 and f == g for f, g in zip(*files))
        return (f'wrote {count} files of {sum(map(len, files[0]))} bytes, libwebp '
                f'{sum(map(len, files[1]))}; {same} are the same')

    with ThreadPoolExecutor(4) as pool:
        last = pool.submit(written)
        results = list(pool.map(one, enumerate(suites(native_make))))
    for text, accepted, rejected in results:
        print(f'{text}: {accepted} images decoded, {rejected} rejected')
    print(last.result())


if __name__ == '__main__':
    os.chdir(root)
    os.environ['ZIRAN_ROOT'] = str(root)
    with tempfile.TemporaryDirectory(prefix='webp-') as directory:
        tmp = Path(directory)
        writer, make = (source.with_name(f'webp_{name}.c') for name in ('write', 'make'))
        for file, out in ((source, 'reader'), (writer, 'writer'), (make, 'make')):
            sp.run(['cc', file, *NATIVE, '-o', tmp/out], check=True)
            if file != make:
                sp.run([driver, 'build', file, '--target', 'zx', '-o', tmp/f'{out}.zx'],
                       check=True)
                sp.run([root/'spec/zx-spec/build/zx01-check', tmp/f'{out}.zx'], check=True)

        def run(name, path=os.devnull):
            with open(path, 'rb') as stream:
                return sp.run([driver, 'run', tmp/name], stdin=stream, stdout=sp.PIPE,
                              check=True, timeout=300).stdout

        check(tmp, lambda path: run('reader.zx', path), lambda: run('writer.zx'),
              tmp/'reader', tmp/'writer', tmp/'make')
