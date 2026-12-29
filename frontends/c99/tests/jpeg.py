"""Compare the same C consumers against libjpeg-turbo and saved ZX images."""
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
START, END = b'\xff\xd8', b'\xff\xd9'
SCAN_END = re.compile(rb'\xff[^\0\xd0-\xd7]')
ARITHMETIC = b'\xff\xc9', b'\xff\xca', b'\xff\xcc'


def fields(stream):
    at = 0
    while at < len(stream):
        size = struct.unpack('>I', stream[at:at+4])[0]
        yield stream[at+4:at+4+size]
        at += 4 + size


def pack(files):
    return b''.join(struct.pack('>I', len(f)) + f for f in files)


def segment(kind, body):
    return bytes([255, kind]) + struct.pack('>H', len(body) + 2) + body


def split(jpeg):
    """The segments between SOI and EOI, each scan with its data."""
    parts, at = [], 2
    while jpeg[at+1] != 217:
        end = at + 2 + int.from_bytes(jpeg[at+2:at+4], 'big')
        if jpeg[at+1] == 218:
            end = SCAN_END.search(jpeg, end).start()
        parts.append(jpeg[at:end])
        at = end
    return parts


def join(parts):
    return START + b''.join(parts) + END


def other(value, rng):
    return rng.choice((rng.randrange(256), value ^ 1 << rng.randrange(8), 255, 0))


def truncated(jpeg, rng):
    return jpeg[:rng.randrange(2, len(jpeg) + 1)]


def damaged(jpeg, rng):
    data = bytearray(jpeg)
    limit = len(data) if rng.randrange(2) else min(len(data), 900)
    for _ in range(rng.randrange(1, 4)):
        at = rng.randrange(limit)
        data[at] = other(data[at], rng)
    return data


def spliced(jpeg, rng):
    """Add or drop some bytes, markers among them."""
    data = bytearray(jpeg)
    at = rng.randrange(2, len(data))
    if rng.randrange(2):
        del data[at:at + rng.randrange(1, 20)]
    else:
        data[at:at] = rng.choice((b'\xff', b'\xff\xff\0', b'\0', rng.randbytes(12), END,
                                  bytes([255, rng.randrange(1, 255)])))
    return data


def rearranged(jpeg, rng):
    """Move, repeat and drop whole scans and tables, and cut the last scan."""
    parts = split(jpeg)
    for _ in range(rng.randrange(1, 3)):
        what, at = rng.randrange(5), rng.randrange(len(parts))
        if what == 0 and len(parts) > 1:
            del parts[at]
        elif what == 1:
            parts.insert(at, rng.choice(parts))
        elif what == 2:
            rng.shuffle(parts)
        else:
            scans = [k for k, part in enumerate(parts) if part[1] == 218]
            if what == 3 and len(scans) > 1:
                del parts[rng.choice(scans[1:]):]
            elif scans:
                last = parts[scans[-1]]
                parts[scans[-1]] = last[:rng.randrange(8, len(last) + 1)]
    return join(parts)


def restarted(jpeg, rng):
    """Change restart markers."""
    data = bytearray(jpeg)
    marks = [m.start() for m in re.finditer(rb'\xff[\xd0-\xd7]', jpeg)]
    for at in rng.sample(marks, min(len(marks), rng.randrange(1, 3))):
        data[at:at+2] = rng.choice((bytes([255, 208 + rng.randrange(8)]), rng.randbytes(2), END))
    return data


def reset(jpeg, rng):
    """Change a parameter of the frame, a scan, a table or the restarts."""
    parts = split(jpeg)
    at = rng.choice([k for k, part in enumerate(parts) if part[1] in (192, 193, 194, 196, 218, 221)])
    part = bytearray(parts[at])
    place = rng.randrange(4, min(len(part), 8 + 2 * part[4] if part[1] == 218 else 24))
    part[place] = other(part[place], rng)
    parts[at] = bytes(part)
    return join(parts)


def metadata(jpeg):
    """Exif, comments and color profiles, one of them in three segments."""
    def profile(number, count, body):
        return segment(226, b'ICC_PROFILE\0' + bytes([number, count]) + body)
    big = random.Random(9).randbytes(150000)
    large = [profile(k + 1, 3, big[k*65519:(k+1)*65519]) for k in range(3)]
    small = [profile(1, 2, b'abc'), profile(2, 2, b'def')]
    adobe = [segment(238, b'Adobe\0d\0\0\0\0' + bytes([kind])) for kind in range(4)]
    for extra in (large, large[::-1], large[:2], large + large[:1], small[::-1], small[:1],
                  [profile(0, 0, b'abc')], [profile(1, 1, b'')], [small[0], profile(2, 3, b'x')],
                  [segment(225, b'Exif\0\0abc'), segment(254, b'words'), segment(226, b'ICC'), *small],
                  [segment(224, b'JFIF\0\2\1\0\0\1\0\1\0\0')], [segment(224, b'JF')], *zip(adobe)):
        yield START + b''.join(extra) + jpeg[2:]
        yield START + b''.join(extra) + jpeg[20:]
    tables = b''.join(part for part in split(jpeg) if part[1] in (196, 219))
    yield START + tables + END
    yield START + b''.join(large)[:-9]


def impossible(jpeg):
    """Frames, scans and tables that random changes rarely make."""
    channels = [bytes([k + 1, 17, 0]) for k in range(11)]
    def frame(height, parts):
        return segment(192, struct.pack('>BHHB', 8, height, 8, len(parts)) + b''.join(parts))
    def scan(*names):
        return segment(218, bytes([len(names)]) + b''.join(bytes([k, 0]) for k in names) + b'\0?\0')
    tables = b''.join(part for part in split(jpeg) if part[1] in (196, 219))
    ones = segment(196, b'\0\2' + b'\0' * 15 + b'\0\1')
    for parts in ((frame(8, channels[:3]), scan(2, 2)), (frame(8, channels), scan(1)),
                  (frame(8, channels[:10]), scan(1), b'12345', scan(5, 4), b'345'),
                  (frame(8, channels[:2]), scan(1, 2), b'12345'),
                  (frame(65501, channels[:1]), scan(1)),
                  (frame(8, [bytes([k, 34, 0]) for k in (1, 2, 3)]), scan(1, 2, 3)),
                  (frame(8, channels[:1]), ones, scan(1))):
        yield join([tables, *parts])


def suites(make):
    """Yield a name and files, in parts that can run side by side."""
    made = {kind: list(fields(sp.check_output([make, kind, '600'])))
            for kind in ('single', 'several', 'progressive')}
    yield 'metadata', [f for files in made.values() for k in (0, 1, 2) for f in metadata(files[k])]
    yield 'impossible', [f for files in made.values() for f in impossible(files[0])]
    for kind, files in made.items():
        yield kind, files
        small = [f for f in files if len(f) < 2500]
        restarts = [f for f in small if b'\xff\xdd' in f]
        for change, count in ((truncated, 700), (damaged, 1500), (spliced, 700),
                              (rearranged, 1000), (restarted, 500), (reset, 1200)):
            rng = random.Random(kind + change.__name__)
            changed = [bytes(change(rng.choice(restarts if change is restarted else small), rng))
                       for _ in range(count)]
            yield f'{change.__name__} {kind}', [f for f in changed
                                                if not any(a in f for a in ARITHMETIC)]


def compare(actual, expected, files, what):
    a, b = actual.split(b'\n--\n'), expected.split(b'\n--\n')
    for k, (one, two) in enumerate(zip(a, b)):
        if one != two:
            raise SystemExit(f'{what} {k} {files[k][:3000].hex() if k < len(files) else ""}\n'
                             f'ours\n{one[:1500].decode()}\nlibjpeg\n{two[:1500].decode()}')
    assert len(a) == len(b) == len(files) + 1, (what, len(a), len(b))


def check(tmp, reader, writer, native_reader, native_writer, native_make):
    def one(job):
        number, (name, files) = job
        path = tmp / f'files{number}'
        path.write_bytes(pack(files))
        def run(command):
            with path.open('rb') as stream:
                return sp.run(command, stdin=stream, stdout=sp.PIPE, check=True).stdout
        expected = run([native_reader])
        compare(run(reader), expected, files, name)
        return name, len(files), expected

    encoded = sp.check_output(writer)
    assert encoded == sp.check_output([native_writer])
    jobs = [('written', [encoded]), *suites(native_make)]
    with ThreadPoolExecutor(4) as pool:
        seen = b''
        for name, count, text in pool.map(one, enumerate(jobs)):
            print(count, name)
            seen += text
    assert b'\nprofile 150000 ' in seen
    codes = {int(code) for code in re.findall(rb'^message (\d+)', seen, re.M)}
    assert {*range(114, 124), 127, 5, 8, 13, 16, 26, 35, 41, 50, 52} <= codes, codes
    print(sum(len(files) for _, files in jobs), 'files,', seen.count(b'\npixels'), 'rows of',
          'pixels and', seen.count(b'\nmessage'), 'messages match libjpeg')


def main():
    os.chdir(root)
    os.environ['ZIRAN_ROOT'] = str(root)
    with tempfile.TemporaryDirectory(prefix='jpeg-') as directory:
        tmp = Path(directory)
        reader, writer = source, source.with_name('jpeg_write.c')
        def native(path):
            sp.run(['cc', '-O1', path, '-ljpeg', '-o', tmp/path.stem], check=True)
            return tmp/path.stem
        def portable(path):
            image = tmp/f'{path.stem}.zx'
            sp.run([driver, 'build', path, '--target', 'zx', '-o', image], check=True)
            sp.run([root/'spec/zx-spec/build/zx01-check', image], check=True)
            return [driver, 'run', image]
        with ThreadPoolExecutor(4) as pool:
            programs = pool.map(native, (reader, writer, source.with_name('jpeg_make.c')))
            images = pool.map(portable, (reader, writer))
            check(tmp, *images, *programs)


if __name__ == '__main__':
    main()
