"""Extract the supported Rounded paths from the AndroidX 1.7.8 runtime jars.

Run with the two Gradle material-icons-{core,extended}-release-runtime.jar
paths as arguments. Only flat, monochrome 24-unit vectors are accepted.
"""
import json
import os
import re
import subprocess
import sys


NAMES = '''Add Air Alarm AutoAwesome AutoGraph Bedtime CalendarMonth Check ChevronRight
Close DeleteOutline Edit Favorite NightsStay Search Sell Settings Spa Star StarOutline
Stop TrackChanges WaterDrop Waves WbSunny WbTwilight'''.split()
COMMANDS = {'moveTo': 'M', 'lineTo': 'L', 'horizontalLineTo': 'H', 'verticalLineTo': 'V',
            'curveTo': 'C', 'reflectiveCurveTo': 'S', 'quadTo': 'Q', 'reflectiveQuadTo': 'T',
            'close': 'Z'}


def paths(body):
    if body.count('// float 24.0f') < 4 or 'getEvenOdd' in body:
        raise ValueError('expected a 24-unit vector with nonzero fill')
    result = []
    commands = None
    args = []
    for line in body.splitlines():
        if 'PathBuilder."<init>"' in line:
            if commands is not None:
                raise ValueError('nested path')
            commands = []
        if commands is None:
            continue
        if 'PathBuilder.getNodes:' in line:
            if args or not commands or not commands[0].startswith('M'):
                raise ValueError('invalid path')
            result.append(''.join(commands))
            commands = None
            continue
        constant = re.search(r'// float ([-.\dE]+)f|fconst_([012])', line)
        if constant:
            number = constant.group(1) or constant.group(2)
            args.append(number.removesuffix('.0'))
        call = re.search(r'PathBuilder\.(\w+):\(([^)]*)\)', line)
        if not call:
            continue
        method, signature = call.groups()
        if signature != 'F' * len(args):
            raise ValueError((method, args, signature))
        letter = COMMANDS[method.removesuffix('Relative')]
        if method.endswith('Relative'):
            letter = letter.lower()
        commands.append(letter + ' '.join(args))
        args.clear()
    if not result or commands is not None:
        raise ValueError('incomplete vector')
    return result


def main():
    classes = ['androidx.compose.material.icons.rounded.' + name + 'Kt' for name in NAMES]
    data = subprocess.check_output(['javap', '-J-XX:ActiveProcessorCount=1', '-J-Xmx128m',
                                    '-c', '-classpath', os.pathsep.join(sys.argv[1:]), *classes], text=True)
    blocks = data.split('Compiled from ')[1:]
    if len(blocks) != len(classes):
        raise ValueError('missing icon class')
    print('/* AndroidX Compose Material Icons 1.7.8, Copyright The Android Open Source Project.\n'
          ' * Apache-2.0. Converted from PathBuilder commands by rounded_icons.py.\n'
          ' * See LICENSE-AndroidX. */')
    print('static const struct { const char *name, *paths; } rounded_icons[] = {')
    for name, body in zip(NAMES, blocks):
        if '// String Rounded.' + name + '\n' not in body:
            raise ValueError(name)
        encoded = json.dumps(paths(body), separators=(',', ':'))
        print('  {"' + name + '", ' + json.dumps(encoded) + '},')
    print('};')


if __name__ == '__main__':
    main()
