#!/usr/bin/env python3
"""Compare Java declaration scans across workgroups and 2 MiB dispatches."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def build(source, gpu, good):
    image = source.with_suffix('.gpu.zx' if gpu else '.cpu.zx')
    args = [ROOT / 'build/ziran-compile', 'build', source, '-o', image]
    if gpu:
        args.append('--gpu')
    result = subprocess.run(args, capture_output=True, text=True,
                            env=dict(os.environ, ZIRAN_ROOT=str(ROOT)))
    assert result.returncode == int(not good), result.stderr[:700]
    if not good:
        assert 'Probe.java:' in result.stderr, result.stderr[:700]
        return [s for s in result.stderr.splitlines() if 'Probe.java:' in s]
    assert ('gpu: source marks' in result.stderr) == gpu, result.stderr[:700]
    if gpu and source.stat().st_size > (2 << 20):
        assert 'gpu: prepare next upload' in result.stderr, result.stderr[:700]
    return image.read_bytes()


with tempfile.TemporaryDirectory() as work:
    src = Path(work) / 'Probe.java'
    prefix = 'public class Probe { static int f(int x) { '
    body = r'''/* } { */ String text = "\"} // {"; char c = '}'; // }
      if (x > 0) \u007b return g(x / 2); }
      return 0; }
      static int g(int x) { return x + 1; }
      public static void main(String[] args) { System.out.println(f(8)); }
    }'''
    # Split the comment opener between batches. Unicode translation reduces
    # the input by five bytes, so vary the tail of the translated buffer.
    for tail in range(4):
        text = prefix.ljust((4 << 20) - 1) + body + ' ' * tail
        src.write_text(text)
        assert build(src, False, True) == build(src, True, True)
    # A possible selector inside a comment triggers lookahead but must not
    # add class metadata or output redirection to the image. Compare with a
    # source that bypasses lookahead entirely, independent of CPU/GPU parity.
    comment = '/* .getClass() .setOut() .gc() */'
    probe = prefix.ljust(1 << 20) + comment + ' return x; } ' + (
        'public static void main(String[] args) { System.out.println(f(8)); } }')
    src.write_text(probe.replace(comment, ' ' * len(comment)))
    plain = build(src, False, True)
    src.write_text(probe)
    assert build(src, False, True) == plain == build(src, True, True)
    # Selector and decimal lookahead, including a false selector in a comment.
    selectors = 'double d = 1.25; /* .setOut() */ System.out.println(String. /* gap */ class.getName());'
    for edge in ((1 << 20) + 1, (2 << 20) - len('String.'), (4 << 20) - 1):
        start = 'public class Probe { public static void main(String[] args) { '
        src.write_text(start.ljust(edge - selectors.index('String.')) + selectors + ' } }')
        assert build(src, False, True) == build(src, True, True)
    src.write_text(text.replace('return 0;', 'return "bad";'))
    assert build(src, False, False) == build(src, True, False)
    # Translated bytes have different widths. Diagnostics must still point to
    # the original source column, even after adjacent and repeated-u escapes.
    bad = (prefix.ljust(1 << 20) + r'String s = "\u00e9\u4e00"; if (x > 0) \uu007b return x; } '
           'return "bad"; } public static void main(String[] args) { System.out.println(f(42)); } }')
    src.write_text(bad)
    errors = build(src, False, False)
    assert errors == build(src, True, False)
    column = bad.index('"bad"') + 1
    assert any(f'Probe.java:1:{column}:' in line for line in errors), errors
print('PASS Java GPU declarations, byte identity and diagnostics')
