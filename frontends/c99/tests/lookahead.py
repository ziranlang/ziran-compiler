"""Check end-of-input handling with the SDK host and an optional portable compiler."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--guest', type=Path)
    args = parser.parse_args()
    sdk = args.sdk.resolve(strict=True)
    host = sdk / 'build/ziran-compile'
    compilers = [[host]]
    if args.guest:
        compilers.append([host, 'run', args.guest.resolve(strict=True), '--'])
    cases = [
        ('', None),
        ('#define EMPTY\nEMPTY\n', None),
        ('#if 0\nint f(\n#endif\n', None),
        # Exactly 256 tokens fills the first input buffer before the end token.
        ('int x;' * 84 + 'int *y;', None),
        ('#define END }\nint f(void) { return 0; END', None),
        ('int f(void', "expected ')' or ',' before end of file"),
        ('int f(){ return sizeof(', 'expected expression'),
        ('int f(){name', 'use of undeclared identifier name'),
        ('int a[]={1,', 'expected expression'),
        ('int f(){return 1;', "expected '}' before end of file"),
        ('int x __attribute__((', 'expected attribute name before end of file'),
    ]
    env = dict(os.environ, ZIRAN_ROOT=str(sdk), ZIRAN_HOT_CODE='0')
    with tempfile.TemporaryDirectory() as folder:
        source = Path(folder) / 'input.c'
        for text, error in cases:
            source.write_text(text)
            for compiler in compilers:
                result = subprocess.run([*compiler, 'check', source], cwd=sdk, env=env,
                                        capture_output=True, text=True, timeout=30)
                if result.returncode != int(error is not None) or (error and error not in result.stderr):
                    raise AssertionError((compiler, text, result.returncode, result.stderr))
    print(f'PASS {len(cases)} C lookahead cases on {len(compilers)} compiler(s)')


if __name__ == '__main__':
    main()
