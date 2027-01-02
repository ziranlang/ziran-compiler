"""Compare native GNU/NASM programs with direct and mixed-producer ZX images."""
from pathlib import Path
import os
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]
CC = os.environ.get('CC', 'cc')


def run(*args, **kwargs):
    return subprocess.run(args, cwd=ROOT, check=True, **kwargs)


with tempfile.TemporaryDirectory(prefix='asm-ir-') as temp:
    work = Path(temp)
    writer = work / 'writer'
    run(CC, '-std=gnu11', '-O2', '-Isrc', 'src/compiler/tests/asm_ir_image.c',
        'src/compiler/codegen/zx01.c', 'modules/asm/ziran_asm.c',
        'modules/elf/ziran_elf.c', 'src/zx/context.c', 'build/libzx.a',
        '-lm', '-o', writer)
    images = set()
    for intel, source in enumerate((
        '.text\n.globl main\nmain: movl $41,%eax\naddl $3,%eax\nsubl $2,%eax\nret\n',
        'global main\nmain: mov eax,41\nadd eax,3\nsub eax,2\nret\n',
    )):
        asm, obj, native = work / 'main.s', work / 'main.o', work / 'native'
        asm.write_text(source)
        if intel:
            run('nasm', '-f', 'elf64', asm, '-o', obj)
        else:
            run(CC, '-c', asm, '-o', obj)
        run(CC, '-Wl,-z,noexecstack', obj, '-o', native)
        status = subprocess.run([native], check=False).returncode
        assert status == 42
        for mixed in ('0', '1'):
            image = work / 'main.zx'
            result = run(writer, str(intel), image, mixed, input=source.encode(),
                         stdout=subprocess.PIPE)
            assert int(result.stdout) == status
            run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
            run('build/ziran-run', image)
            images.add(image.read_bytes())
    assert len(images) == 1
    print('GNU and NASM, direct and mixed, produced identical verified ZX images')
