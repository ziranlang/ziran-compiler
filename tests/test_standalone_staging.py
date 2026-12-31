"""Verify the standalone package inputs against the locked SDK in this checkout."""
from pathlib import Path
import subprocess
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import standalone


class StagedDependencies(unittest.TestCase):
    def test_selected_snapshots(self):
        sdk = standalone.ROOT.parents[1]
        for name, committed, expected in [('python', True, {'python', 'typescript'}),
                                          ('typescript', False, {'typescript', 'c99'})]:
            with self.subTest(name=name), standalone.staged_sources(
                    sdk, committed=committed, frontends=[name],
                    prepare_records=name == 'typescript') as snapshot:
                stage, compiler, _, lock, _, _ = snapshot
                for mount, header in [('src/platform', 'process.h'), ('src/ui', 'html/document.h')]:
                    pin = subprocess.check_output(['git', 'rev-parse', lock['revision'] + ':' + mount],
                                                  cwd=sdk, text=True).strip()
                    original = subprocess.check_output(['git', 'show', pin + ':' + header],
                                                       cwd=sdk / mount)
                    self.assertEqual((stage / mount / header).read_bytes(), original)
                packages = {p.parent.name for p in (compiler / 'frontends').glob('*/package.py')}
                self.assertEqual(packages, expected)
                self.assertFalse((compiler / 'shared/jvm/jvm.c').exists())
                self.assertEqual((stage / 'modules/python').exists(), name == 'python')
                self.assertTrue((stage / 'src/platform/image.h').is_file())
                if not committed:
                    self.assertFalse((stage / 'modules/lua').exists())
                standalone.write_registry(stage, standalone.provider_manifests(expected))
                registry = (stage / 'register.c').read_text()
                self.assertNotIn('ziran_lua_compiler_register', registry)
                self.assertIn('zx_host_register(r, platform)', registry)
                self.assertIn('modules/lua/native.json', standalone.provider_manifests({'lua'}))


if __name__ == '__main__':
    unittest.main()
