import unittest

from test_scope import affected


class Affected(unittest.TestCase):
    def test_language_only(self):
        self.assertEqual(affected(['frontends/c99']), ['c99'])
        self.assertEqual(affected(['frontends/c99/parser.c', 'frontends/c99/tests/main.c']), ['c99'])
        self.assertEqual(affected(['frontends/python', 'frontends/c99']), ['c99', 'python'])

    def test_parser_consumers(self):
        consumers = ['go', 'java', 'kotlin', 'pascalscript', 'python', 'typescript']
        for path in ['frontends/typescript', 'frontends/typescript/parser.c']:
            self.assertEqual(affected([path]), consumers)
        self.assertEqual(affected(['frontends/lua', 'frontends/typescript']),
                         sorted(consumers + ['lua']))

    def test_shared_jvm(self):
        self.assertEqual(affected(['shared/jvm']), ['java', 'kotlin'])
        self.assertEqual(affected(['shared/jvm/jvm.c', 'frontends/java']), ['java', 'kotlin'])

    def test_shared_or_unknown(self):
        for path in ['core/source.h', 'tools/sources.list', 'frontends/c99-other', '.gitmodules']:
            self.assertIsNone(affected(['frontends/c99', path]))
        self.assertIsNone(affected([]))


if __name__ == '__main__':
    unittest.main()
