#!/usr/bin/env python3
"""Check CSS font rule inheritance, writable family names and readonly descriptors."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
PROGRAM = '''
declare const feature: CSSFontFeatureValuesRule;
declare const palette: CSSFontPaletteValuesRule;
declare const face: CSSFontFaceRule;
const base: CSSRule = feature;
const parentRule: CSSRule | null = base.parentRule;
const family: string = feature.fontFamily;
feature.fontFamily = 'Sample';
const kind: 14 = feature.FONT_FEATURE_VALUES_RULE;
const style: CSSStyleDeclaration = face.style;
const colors: string = palette.overrideColors;
'''
with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / 'font-rules.ts'
    for extra, diagnostic in [
        ('', None),
        ('feature.fontFamily = 42;', 'TS2322'),
        ('const wrong: number = feature.fontFamily;', 'TS2322'),
        ('feature.parentRule = null;', 'TS2540'),
        ('palette.fontFamily = "Demo";', 'TS2540'),
        ('feature.overrideColors;', 'TS2339'),
    ]:
        source.write_text(PROGRAM + extra + '\n')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', source],
                                env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True)
        assert result.returncode == int(bool(diagnostic)), (extra, result.stderr[:600])
        if diagnostic:
            assert diagnostic in result.stderr, (extra, result.stderr[:600])
print('PASS CSS font rule types and inherited fields')
