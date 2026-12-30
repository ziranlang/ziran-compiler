"""Build one native selection in the SDK's existing build directory."""
import os
from pathlib import Path
import subprocess

import bootstrap


def main():
    requested = os.environ.get('LANGUAGES', '')
    if not requested:
        raise SystemExit('use make compiler-languages LANGUAGES=c99 or LANGUAGES=go,lua')
    languages = bootstrap.select(requested.split(','))
    packages = {name: bootstrap.TOOLS['load_package'](name) for name in languages}
    order = bootstrap.TOOLS['link_order'](packages)
    inventory = bootstrap.COMPILER / 'tools/sources.list'
    units = bootstrap.language_sources(['src/compiler/' + path for path in
                                        inventory.read_text().splitlines()], languages)
    flags = ['-DZIRAN_WITHOUT_' + name.upper() for name in bootstrap.LANGUAGES
             if name not in languages]
    build = Path(os.environ.get('BUILD_DIR', 'build'))
    suffix = '-' + '-'.join(sorted(languages))
    target = build / ('ziran-compile' + suffix)
    if 'c99' not in languages:
        subprocess.run(['make', '-s', '-j1', 'build/ziran-compile'], cwd=bootstrap.ROOT, check=True)
        bootstrap.prepare_libraries(languages)
    subprocess.run(['make', '-s', '-j1', 'FRONTEND_PACKAGES=' + ' '.join(order),
                    'COMPILER_UNITS=' + ' '.join(units), 'COMPILER_SUFFIX=' + suffix,
                    'COMPILER_SELECTION_FLAGS=' + ' '.join(flags), str(target)],
                   cwd=bootstrap.ROOT, check=True)
    print(target)


if __name__ == '__main__':
    main()
