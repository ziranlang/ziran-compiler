"""Compare the same C consumer against libjpeg-turbo and a saved ZX image."""
from pathlib import Path
import subprocess as sp
import tempfile
import os
import io
from PIL import Image

root = Path(__file__).resolve().parents[5]
os.chdir(root)
os.environ['ZIRAN_ROOT'] = str(root)
driver = root / 'build/ziran-compile'
source = Path(__file__).resolve().with_suffix('.c')


def marker(kind, data):
    return bytes([255, kind]) + (len(data)+2).to_bytes(2, 'big') + data


with tempfile.TemporaryDirectory(prefix='jpeg-') as directory:
    tmp = Path(directory)
    native, image = tmp/'native', tmp/'saved.zx'
    fixtures = []
    def add(data):
        path = tmp/f'{len(fixtures)}.jpg'
        path.write_bytes(data)
        fixtures.append(path)

    for sampling in ('1x1', '2x2', '2x1', 'gray'):
        pixels = bytes((k*97+k//11)%256 for k in range(17*13*3))
        flags = ['-grayscale'] if sampling == 'gray' else ['-sample',sampling]
        jpg = sp.check_output(['cjpeg', *flags], input=b'P6\n17 13\n255\n'+pixels)
        exif = marker(225,b'Exif\0\0abc')
        a = marker(226,b'ICC_PROFILE\0\1\2abc')
        b = marker(226,b'ICC_PROFILE\0\2\2def')
        add(jpg[:2]+exif+b+a+jpg[2:])
    for sampling in ('2x2', '1x1', '1x2'):
        jpg = sp.check_output(['cjpeg', '-sample', sampling, '-restart', '1B', '-optimize'],
                              input=b'P6\n17 55\n255\n'+(pixels*5)[:17*55*3])
        add(jpg[:2]+exif+b+a+jpg[2:])
    stream = io.BytesIO()
    Image.frombytes("CMYK", (9,7), pixels[:9*7*4]).save(stream,"JPEG")
    cmyk = stream.getvalue()
    add(cmyk[:2]+exif+b+a+cmyk[2:])
    add(fixtures[-1].read_bytes()[:-2])
    add(jpg[:2]+exif+a+a+jpg[2:])
    add(b'invalid')
    sp.run(['cc',source,'-ljpeg','-o',native],check=True)
    def run(*args):
        result = bytearray()
        for f in fixtures:
            with f.open('rb') as stream, tempfile.TemporaryFile() as out:
                sp.run(args,stdin=stream,stdout=out,check=True,timeout=10)
                out.seek(0)
                result.extend(out.read())
        return result
    expected = run(native)
    assert expected.count(b"status 0") == 8 and expected.endswith(b"status 2\nstatus 2\nstatus 1\n")
    sp.run([driver,'build',source,'--target','zx','-o',image],check=True)
    sp.run([root/'spec/zx-spec/build/zx01-check',image],check=True)
    actual = run(driver,'run',image)
    assert actual == expected, next((i for i,(a,b) in enumerate(zip(actual,expected)) if a!=b),len(actual))
    native.rename(tmp/"reader")
    image.rename(tmp/"reader.zx")
    encoder = source.with_name('jpeg_write.c')
    sp.run(['cc',encoder,'-ljpeg','-o',native],check=True)
    sp.run([driver,'build',encoder,'--target','zx','-o',image],check=True)
    sp.run([root/'spec/zx-spec/build/zx01-check',image],check=True)
    reference = sp.check_output([native])
    encoded = sp.check_output([driver,'run',image],timeout=15)
    assert encoded == reference, (len(encoded), len(reference),next((i for i,(a,b) in enumerate(zip(encoded,reference)) if a!=b),-1))
    fixtures = []
    add(encoded)
    assert run(native.parent/'reader') == run(driver,'run',tmp/'reader.zx')
