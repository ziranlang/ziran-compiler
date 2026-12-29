"""Exercise allocation extensions through the portable SDK compiler and runner."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / 'build/ziran-compile'


def main():
    with tempfile.TemporaryDirectory() as directory:
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=directory)
        entry = Path(directory) / 'main.c'

        def invoke(*args, missing=None):
            result = subprocess.run([COMPILER, *args], cwd=directory, env=env,
                                    capture_output=True, text=True, timeout=30)
            if missing:
                assert result.returncode and ('undeclared identifier ' + missing) in result.stderr, result.stderr
            else:
                assert result.returncode == 0, (entry.read_text(), result.stderr[:1000])

        for feature, strings, arrays in [('', False, False),
                                         ('_POSIX_C_SOURCE 200112L', False, False),
                                         ('_POSIX_C_SOURCE 200809L', True, False),
                                         ('_XOPEN_SOURCE 500', False, False),
                                         ('_XOPEN_SOURCE 700', True, False),
                                         ('_DEFAULT_SOURCE', True, True),
                                         ('_POSIX_C_SOURCE 202405L', True, True),
                                         ('_GNU_SOURCE', True, True)]:
            prefix = f'#define {feature}\n' if feature else ''
            for header, call, visible in [('string', 'strdup("x")', strings or feature == '_XOPEN_SOURCE 500'),
                                          ('string', 'strndup("x", 1)', strings),
                                          ('string', 'stpcpy((char *)0, "x")', strings),
                                          ('string', 'stpncpy((char *)0, "x", 1)', strings),
                                          ('stdlib', 'reallocarray(NULL, 2, 4)', arrays),
                                          ('string', 'strchrnul("x", 0)', feature == '_GNU_SOURCE')]:
                entry.write_text(prefix + f'#include <{header}.h>\nint main(void) {{ return !{call}; }}')
                invoke('check', entry, missing=None if visible else call.split('(')[0])

        entry.write_text(r'''
#define _POSIX_C_SOURCE 200809L
#include <string.h>
int main(void) {
    char text[8] = "xxxxxxx";
    char *end = stpcpy(text, "ab");
    if (end != text + 2 || *end || strcmp(text, "ab")) return 1;
    if (stpncpy(end, "c", 3) != end + 1 || memcmp(text, "abc\0\0xx", 8)) return 2;
    if (stpncpy(end, "def", 2) != end + 2 || strcmp(text, "abde")) return 3;
    if (stpncpy(end, "z", 0) != end || *end != 'd') return 4;
    return stpcpy(end, "") != end || *end;
}
''')
        invoke('build', entry, '-o', 'strings.zx')
        invoke('run', 'strings.zx')

        entry.write_text(r'''
#define _GNU_SOURCE
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <malloc.h>
#include <wchar.h>
#include <errno.h>
int main(void) {
    char raw[3] = {'a', 'b', 'c'};
    char *p = strndup(raw, sizeof raw);
    if (!p || strcmp(p, "abc")) return 1;
    char *q = strdup(p);
    p[0] = 'X';
    if (!q || strcmp(q, "abc")) return 2;
    free(q);
    q = strndup(p, SIZE_MAX);
    if (!q || strcmp(q, "Xbc")) return 3;
    free(q);
    q = strndup(raw, 0);
    if (!q || *q) return 4;
    free(q);
    errno = 0;
    if (reallocarray(p, SIZE_MAX / 2 + 1, 2) || errno != ENOMEM) return 5;
    if (strcmp(p, "Xbc")) return 6;
    q = reallocarray(p, 3, 4);
    if (!q || strcmp(q, "Xbc") || malloc_usable_size(q) < 12) return 7;
    free(q);
    errno = 0;
    if (str_duplicate(raw, SIZE_MAX) || errno != ENOMEM) return 8;
    wchar_t *w = wcsdup(L"ok");
    if (!w || wcscmp(w, L"ok")) return 9;
    free(w);
    return 0;
}
''')
        invoke('build', entry, '-o', 'alloc.zx')
        invoke('run', 'alloc.zx')


if __name__ == '__main__':
    main()
