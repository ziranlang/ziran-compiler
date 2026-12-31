#!/usr/bin/env python3
"""Check aggregate register exhaustion and returns at C/ZX boundaries on Linux."""
import json
from pathlib import Path
import tempfile

from test_assembly_runtime import ZIRAN, run, run_exports

# Four-member HFAs fill s0-s15 after four float groups on ARMv7, or d0-d7
# after two double groups. AArch64 has eight argument registers for either.
# Five members exceed the HFA size limit and require an indirect result.
CASES = [('F4', 'float', 4), ('D4', 'double', 4), ('F5', 'float', 5)]


def fixture(name, scalar, count):
    fields = 'xyzwv'[:count]
    params = ', '.join(f'{name} {arg}' for arg in 'abcde')
    updates = '\n'.join(
        f'  a.{field} += b.{field} - c.{field} + d.{field} * 2 - e.{field} * 3 + tail;'
        for field in fields)
    return f'''
typedef struct {{ {scalar} {', '.join(fields)}; }} {name};
typedef {name} (*Fn{name})({params}, double tail);
{name} mix{name}({params}, double tail) {{
{updates}
  return a;
}}
{name} call{name}(Fn{name} fn, {params}, double tail) {{
  return fn(a, b, c, d, e, tail);
}}
'''


def check(work):
    source = ''.join(fixture(*case) for case in CASES)
    src = work / 'groups.c'
    image = work / 'groups.zx'
    src.write_text(source + 'int main(void) { return 0; }\n')
    run(ZIRAN, 'build', src, '-o', image)
    src.unlink()
    info = json.loads(run(ZIRAN, 'inspect', image, '--details').stdout)
    defines, typed = [], {}
    for name, _, _ in CASES:
        for prefix in ('mix', 'call'):
            _, body = [i for i, f in enumerate(info['functionTable'])
                       if f['module'] == info['root'] and f['name'] == prefix + name]
            defines.append(f'-D{prefix.upper()}_{name}={body}')
            if prefix == 'mix':
                typed['ENTRY_' + name] = body
    (work / 'groups.inc').write_text(source)
    run_exports(work, image, 'assembly_hfa.c', defines,
                '576 aggregate returns (F4, D4, F5 across three paths) passed', typed=typed)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
