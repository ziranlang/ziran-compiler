"""Compare the same C consumers against libpng and saved ZX images."""
from pathlib import Path
import os
import random
import struct
import subprocess as sp
import tempfile
import zlib

root = Path(__file__).resolve().parents[5]
driver = root / 'build/ziran-compile'
source = Path(__file__).resolve().with_suffix('.c')
SIGNATURE = b'\x89PNG\r\n\x1a\n'
EXPAND, SWAP, PASSES, KEEP, KEEP_ALL, SKIP, SMALL = (1 << k for k in range(7))
CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
FORMATS = [(0, 1), (0, 2), (0, 4), (0, 8), (0, 16), (2, 8), (2, 16), (3, 1), (3, 2),
           (3, 4), (3, 8), (4, 8), (4, 16), (6, 8), (6, 16)]
ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4),
         (1, 0, 2, 2), (0, 1, 1, 2)]
rng = random.Random(7)


def chunk(name, data=b'', wrong=0):
    return struct.pack('>I', len(data)) + name + data + struct.pack(
        '>I', zlib.crc32(name + data) ^ wrong)


def header(width, height, depth, color, interlace=0, compression=0, method=0):
    return chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, depth, color,
                                      compression, method, interlace))


def scanlines(width, height, bits, interlace):
    """Random bytes are valid lines under every filter."""
    out = b''
    for left, top, dx, dy in ADAM7 if interlace else [(0, 0, 1, 1)]:
        columns, rows = -(-(width - left) // dx), -(-(height - top) // dy)
        if columns > 0:
            for _ in range(rows):
                size = (columns * bits + 7) // 8
                out += bytes([rng.randrange(5)]) + rng.randbytes(size)
    return out


def data(raw, parts=1, level=6):
    packed = zlib.compress(raw, level)
    step = len(packed) // parts + 1
    return b''.join(chunk(b'IDAT', packed[k:k+step]) for k in range(0, len(packed), step))


def palette(count):
    return chunk(b'PLTE', rng.randbytes(3 * count))


def transparency(color, depth):
    top = (1 << depth) - 1
    if color == 3:
        return chunk(b'tRNS', rng.randbytes(rng.randrange(1, (1 << depth) + 1)))
    return chunk(b'tRNS', b''.join(struct.pack('>H', rng.choice((0, top, 1)))
                                   for _ in range(CHANNELS[color])))


def picture(width, height, depth, color, interlace=0, before=b'', after=b'', parts=1, trns=0):
    body = header(width, height, depth, color, interlace) + before
    if color == 3:
        body += palette(1 << depth)
    if trns:
        body += transparency(color, depth)
    body += data(scanlines(width, height, CHANNELS[color] * depth, interlace), parts)
    return SIGNATURE + body + after + chunk(b'IEND')


def valid():
    exif = b'II*\0\x08\0\0\0\0\0\0\0'
    profile = b'ICC\0\0' + zlib.compress(rng.randbytes(200))
    ends = chunk(b'eXIf', exif) + chunk(b'zzZz', b'after')
    for depth_type in FORMATS:
        color, depth = depth_type
        for interlace in (0, 1):
            for trns in (0, 1) if color in (0, 2, 3) else (0,):
                for width, height in ((1, 1), (5, 3), (17, 13)):
                    png = picture(width, height, depth, color, interlace, b'',
                                  ends if height == 3 else b'', 1 + width % 3, trns)
                    yield (EXPAND | SWAP | PASSES | KEEP,
                           png[:33] + chunk(b'iCCP', profile) + png[33:])
                    for flags in (0, EXPAND, PASSES):
                        yield flags, png
    yield EXPAND | PASSES, picture(300, 200, 8, 6, 1, parts=40)
    yield EXPAND | PASSES, picture(300, 200, 16, 2, 0, parts=2, trns=1)


def metadata():
    """Chunks that are read, checked and dropped, right and wrong."""
    text = b'Title\0'
    packed = zlib.compress(b'words ' * 400)
    good = {
        b'gAMA': [struct.pack('>I', 45455), b'\xff\0\0\0', b'abc'],
        b'cHRM': [b'\0\0\1\0' * 8, b'\x80\0\0\0' + bytes(28), bytes(31)],
        b'sRGB': [b'\0', b'\4', b''],
        b'sBIT': [b'\5\5\5', b'\0\1\1', b'\5', b'\x08' * 4, b'\x09' * 3, b'\1\1', bytes(5)],
        b'cICP': [b'\1\1\0\1', b'\1\1\2\1'],
        b'cLLI': [bytes(8), b'\x80' + bytes(7)],
        b'mDCV': [bytes(24), bytes(20) + b'\x80\0\0\0'],
        b'eXIf': [b'MM\0*xx', b'XX\0*xx', b'MM'],
        b'bKGD': [b'\0', b'\0\1', b'\0\1\0\1\0\1', b'\1\1\1\1\1\1', b'\1\1', b'\xff', b'abc'],
        b'hIST': [bytes(8), b'', bytes(3)],
        b'pHYs': [bytes(9), bytes(8)],
        b'oFFs': [bytes(9)],
        b'tIME': [struct.pack('>HBBBBB', 2026, 12, 29, 1, 2, 3), bytes(7)],
        b'tEXt': [text + b'x', b'x', b'\0' * 5],
        b'zTXt': [text + b'\0' + packed, text + b'\1' + packed, text + b'\0' + packed[:-9],
                  text + b'\0' + packed + b'more', text + b'\0' + b'\x88' * 20,
                  b'k' * 90 + b'\0\0' + packed, b'0123456789abc\0'],
        b'iTXt': [text + b'\0\0en\0T\0hi', text + b'\1\0en\0T\0' + packed,
                  text + b'\1\0en\0T\0' + packed[:20], text + b'\2\0en\0T\0hi',
                  text + b'\0\0en', text + b'\1\0en\0T\0', b'\0\0\0\0\0\0'],
        b'sPLT': [b'p\0\x08' + bytes(12), b'p\0\x10' + bytes(10), b'p\0\x08' + bytes(5),
                  b'pppp'],
        b'tRNS': [b'\0\1', b'\0\1\0\1\0\1', b'\xff\1', b'', b'abc'],
        b'PLTE': [bytes(6), bytes(5), b'', bytes(771), bytes(768)],
        b'teST': [b'data', b''],
        b'TEst': [b'data'],
        b'te5t': [b'data'],
        b'tesT': [b'data'],
        b'IHDR': [bytes(13)],
        b'IEND': [b''],
    }
    for color, depth in ((0, 4), (2, 8), (3, 2), (6, 16)):
        start = SIGNATURE + header(3, 3, depth, color)
        plte = palette(3) if color == 3 else b''
        image = data(scanlines(3, 3, CHANNELS[color] * depth, 0))
        end = chunk(b'IEND')
        for name, bodies in good.items():
            for body in bodies:
                one = chunk(name, body)
                for png in (start + one + plte + image + end, start + plte + one + image + end,
                            start + plte + one + one + image + end,
                            start + plte + image + one + end,
                            start + plte + chunk(name, body, 1) + image + end,
                            SIGNATURE + one + start[8:] + plte + image + end):
                    yield EXPAND | KEEP * (color != 0), png
                    if len(name + body) % 3 == 0:
                        yield KEEP_ALL, png
        many = b''.join(chunk(n, text) for n in (b'tEXt', b'teXt') for _ in range(501))
        yield KEEP_ALL, start + plte + many + image + end
        yield SMALL | KEEP, start + plte + chunk(b'eXIf', b'MM\0*' * 40) + chunk(
            b'tEXt', text * 30) + image + end


def broken():
    raw = scanlines(9, 9, 24, 0)
    start = SIGNATURE + header(9, 9, 8, 2)
    end = chunk(b'IEND')
    good = data(raw)
    whole = start + good + end
    for name, bad in (('width', (0, 9, 8, 2)), ('height', (9, 0, 8, 2)),
                      ('huge', (1000001, 1000001, 8, 2)), ('negative', (1 << 31, 9, 8, 2)),
                      ('depth', (9, 9, 3, 2)), ('pair', (9, 9, 4, 2)), ('type', (9, 9, 8, 5)),
                      ('palette', (9, 9, 16, 3)), ('type 7', (9, 9, 8, 7)),
                      ('interlace', (9, 9, 8, 2, 2)), ('method', (9, 9, 8, 2, 0, 1)),
                      ('filter', (9, 9, 8, 2, 0, 0, 64)), ('all', (0, 0, 7, 9, 9, 9, 9))):
        yield EXPAND, SIGNATURE + header(*bad) + good + end
    for size in list(range(0, 60)) + list(range(60, len(whole), 7)):
        yield EXPAND | KEEP, whole[:size]
    for at in list(range(0, 60)) + list(range(60, len(whole), 5)):
        yield EXPAND | KEEP, whole[:at] + bytes([whole[at] ^ (1 << at % 8)]) + whole[at+1:]
    packed = zlib.compress(raw)
    small = zlib.compressobj(6, 8, 9)
    small = small.compress(raw) + small.flush()
    for body in (packed[:-1], packed[:-4], packed + b'x', packed[:40], b'', b'\x78',
                 b'\x88\x1c' + packed[2:], b'\x78\x9d' + packed[2:], b'\x78\xbb' + packed[2:],
                 b'\x08\x1d' + packed[2:], packed[:-1] + b'x', small,
                 zlib.compress(raw + b'extra'), zlib.compress(raw + bytes(3000)),
                 zlib.compress(raw[:-1]), zlib.compress(raw[:84] + b'\5' + raw[85:]),
                 b'\x78\x9c\7', b'\x78\x9c\1\1\0\0\0'):
        yield EXPAND, start + chunk(b'IDAT', body) + end
        yield EXPAND, start + chunk(b'IDAT', body[:9]) + chunk(b'IDAT', body[9:]) + end
        yield EXPAND | SKIP, start + chunk(b'IDAT', body) + end
    for body in (good + chunk(b'IDAT'), good + chunk(b'IDAT', b'x'),
                 good + chunk(b'tEXt', b'a\0b') + good,
                 chunk(b'IDAT') + good, chunk(b'IDAT', packed[:30]) + chunk(b'tEXt', b'a\0b')
                 + chunk(b'IDAT', packed[30:]), chunk(b'IDAT', packed, 1)):
        yield EXPAND, start + body + end
    yield EXPAND, start + good + chunk(b'IEND', b'x')
    yield EXPAND, start + good + chunk(b'IEND', b'', 1)
    yield EXPAND, start + end
    yield EXPAND, b'GIF89a' + whole
    yield EXPAND, whole.replace(b'\r\n', b'\n')
    for depth in (1, 2, 4, 8):
        lines = data(b''.join(b'\0' + rng.randbytes(9 * depth // 8 + 1) for _ in range(4)))
        for flags in (0, EXPAND):
            yield flags, SIGNATURE + header(9, 4, depth, 3) + palette(1) + lines + end
            yield flags, SIGNATURE + header(9, 4, depth, 3) + lines + end


def mutated():
    """Damage files at random, mostly with sums that hide the damage."""
    for _ in range(600):
        color, depth = rng.choice(FORMATS)
        png = picture(rng.randrange(1, 20), rng.randrange(1, 20), depth, color,
                      rng.randrange(2), trns=color in (0, 2, 3) and rng.randrange(2),
                      parts=rng.randrange(1, 4))
        parts, at = [], 8
        while at < len(png):
            size = struct.unpack('>I', png[at:at+4])[0]
            parts.append([png[at+4:at+8], bytearray(png[at+8:at+8+size])])
            at += 12 + size
        for _ in range(rng.randrange(1, 4)):
            name, body = rng.choice(parts)
            what = rng.randrange(5)
            if what == 0:
                rng.shuffle(parts)
            elif what == 1:
                parts.insert(rng.randrange(len(parts)), [name, bytearray(body)])
            elif body and what == 2:
                del body[rng.randrange(len(body)):]
            elif body and name != b'IHDR':
                body[rng.randrange(len(body))] ^= 1 << rng.randrange(8)
        yield (rng.choice((0, EXPAND, EXPAND | SWAP | PASSES, PASSES | KEEP_ALL)),
               SIGNATURE + b''.join(chunk(n, bytes(b), rng.randrange(20) == 0)
                                    for n, b in parts))


def compare(actual, expected, fixtures, what):
    a, b = actual.split(b'\n--\n'), expected.split(b'\n--\n')
    for k, (one, two) in enumerate(zip(a, b)):
        if one != two:
            flags, png = fixtures[k] if fixtures else (0, b'')
            raise SystemExit(f'{what} {k} flags {flags} {png[:400].hex()}\n'
                             f'ours\n{one[:1500].decode()}\nlibpng\n{two[:1500].decode()}')
    assert len(a) == len(b), (what, len(a), len(b))


def fields(stream):
    at = 0
    while at < len(stream):
        job = []
        for k in range(4):
            size = struct.unpack('>I', stream[at:at+4])[0]
            at += 4
            if k:
                job.append(stream[at:at+size])
                at += size
            else:
                job.append(size)
        yield job


def image_data(png):
    packed, at = b'', 8
    while at < len(png):
        size = struct.unpack('>I', png[at:at+4])[0]
        packed += png[at+8:at+8+size] if png[at+4:at+8] == b'IDAT' else b''
        at += 12 + size
    return zlib.decompress(packed)


def check(tmp, run_reader, run_writer, libpng_reader, libpng_writer):
    counts = []
    for suite in (valid, metadata, broken, mutated):
        fixtures = list(suite())
        stream = b''.join(struct.pack('>BI', f, len(png)) + png for f, png in fixtures)
        path = tmp/'fixtures'
        path.write_bytes(stream)
        expected = sp.run([libpng_reader], stdin=path.open('rb'), stdout=sp.PIPE,
                          check=True).stdout
        compare(run_reader(path), expected, fixtures, suite.__name__)
        counts.append(f'{len(fixtures)} {suite.__name__}')
    expected = list(fields(sp.check_output([libpng_writer])))
    actual = list(fields(run_writer()))
    assert len(actual) == len(expected)
    same = files = 0
    for k, (ours, theirs) in enumerate(zip(actual, expected)):
        assert ours[:3] == theirs[:3], (k, ours[:2], theirs[:2])
        if ours[0]:
            assert ours[3][:41] == theirs[3][:41], k
            continue
        assert image_data(ours[3]) == image_data(theirs[3]), k
        streams = [b''.join(struct.pack('>BI', f, len(png)) + png
                            for f in (PASSES | KEEP_ALL | KEEP, EXPAND | PASSES | KEEP))
                   for png in (ours[3], theirs[3])]
        decoded = [sp.run([libpng_reader], input=s, stdout=sp.PIPE, check=True).stdout
                   for s in streams]
        compare(*decoded, None, f'written file {k}')
        assert b'warning' not in decoded[0] and decoded[0].count(b'complete') == 2, k
        if ours[3][24] >= 8:
            assert ours[2].hex().encode() in decoded[0], k
        files += 1
        same += ours[3] == theirs[3]
    print(f'read {", ".join(counts)}; wrote {files} files, {same} with the same bytes')


if __name__ == '__main__':
    os.chdir(root)
    os.environ['ZIRAN_ROOT'] = str(root)
    with tempfile.TemporaryDirectory(prefix='png-') as directory:
        tmp = Path(directory)
        writer = source.with_name('png_write.c')
        for file, out in ((source, 'reader'), (writer, 'writer')):
            sp.run(['cc', file, '-lpng', '-lz', '-o', tmp/out], check=True)
            sp.run([driver, 'build', file, '--target', 'zx', '-o', tmp/f'{out}.zx'], check=True)
            sp.run([root/'spec/zx-spec/build/zx01-check', tmp/f'{out}.zx'], check=True)

        def run(name, path=os.devnull):
            with open(path, 'rb') as stream:
                return sp.run([driver, 'run', tmp/name], stdin=stream, stdout=sp.PIPE,
                              check=True, timeout=300).stdout

        check(tmp, lambda path: run('reader.zx', path), lambda: run('writer.zx'),
              tmp/'reader', tmp/'writer')
