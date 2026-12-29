"""Exercise the floating-point formatter with and without the full math header."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


STDIO = '''#include <stdio.h>
#ifdef ZIRAN_C99_MATH_H
#error stdio should only need the formatter numeric operations
#endif
'''
PROGRAM = r'''
#include <wchar.h>
#include <fenv.h>
#include <string.h>
int main(void) {
    char s[80];
    wchar_t wide[40];
    snprintf(s, sizeof s, "%.2f %.1f %f %F", 0.125, -0.0, 1.0/0.0, 0.0/0.0);
    if (strcmp(s, "0.12 -0.0 inf NAN")) return 1;
    if (fesetround(FE_UPWARD)) return 2;
    if (swprintf(wide, 40, L"%.2f %.2f", 0.125, -0.125) != 10 ||
        wcscmp(wide, L"0.13 -0.12")) return 3;
#ifdef ZIRAN_C99_MATH_H
    int e;
    if (frexp(8, &e) != 0.5 || e != 4 || sqrt(25) != 5 || !isinf(INFINITY)) return 4;
#endif
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--guest', type=Path)
    args = parser.parse_args()
    root = args.sdk.resolve(strict=True)
    host = root / 'build/ziran-compile'
    env = dict(os.environ, ZIRAN_ROOT=str(root), ZIRAN_HOT_CODE='0')
    compilers = [[host]]
    if args.guest:
        compilers.append([host, 'run', args.guest.resolve(strict=True), '--'])
    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / 'format.c'
        orders = [STDIO, STDIO + '#include <math.h>\n', '#include <math.h>\n#include <stdio.h>\n']
        for case, headers in enumerate(orders):
            source.write_text(headers + PROGRAM)
            images = []
            for index, compiler in enumerate(compilers):
                image = Path(tmp) / f'format-{case}-{index}.zx'
                subprocess.run([*compiler, 'build', source, '--target', 'zx', '-o', image],
                               cwd=root, env=env, check=True)
                subprocess.run([host, 'run', image], cwd=root, env=env, check=True)
                images.append(image.read_bytes())
            assert len(set(images)) == 1, 'formatter images differ'
    print('PASS floating-point formatting and math header order')


if __name__ == '__main__':
    main()
