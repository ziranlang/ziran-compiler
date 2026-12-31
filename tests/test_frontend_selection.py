import os
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import bootstrap
import language_registry

from test_scope import affected


class Selection(unittest.TestCase):
    def test_registry(self):
        for path, text in language_registry.registry().items():
            self.assertEqual(path.read_text(), text)
        for name in bootstrap.LANGUAGES:
            package = bootstrap.TOOLS['load_package'](name)
            for suffix in package.SOURCE_ENDINGS or ('.tsx', '.html', ''):
                for ending in {suffix, suffix.upper()}:
                    actual = subprocess.check_output(
                        ['sh', '-ec', 'source=$1; . "$2"; printf %s "$language"', 'check',
                         'folder.test/file' + ending, language_registry.SHELL], text=True)
                    matches = suffix == ending or getattr(package, 'CASE_INSENSITIVE_ENDINGS', False)
                    self.assertEqual(actual, name if matches else 'typescript')
        go = bootstrap.TOOLS['load_package']('go')
        with self.assertRaisesRegex(ValueError, 'duplicate ending'):
            language_registry.generate([go, go])

    def test_pipeline(self):
        inventory = ['src/compiler/' + path for path in
                     (bootstrap.COMPILER / 'tools/sources.list').read_text().splitlines()]
        for name in bootstrap.LANGUAGES:
            for portable in (True, False):
                chosen = bootstrap.select([name], portable=portable)
                paths = bootstrap.language_sources(inventory, chosen)
                flags = bootstrap.selection_flags(chosen)
                tree = name not in ('c99', 'lua')
                self.assertEqual('src/compiler/codegen/lower.c' in paths, tree)
                self.assertEqual('src/compiler/semantics/binding/tree_lexer.c' in paths, tree)
                self.assertEqual('src/compiler/semantics/checking/jsx.c' in paths, tree)
                self.assertEqual('-DZIRAN_WITHOUT_TREE' in flags, not tree)
                self.assertEqual(any('/shared/jvm/' in path for path in paths),
                                 name in ('java', 'kotlin'))
                self.assertEqual('src/compiler/frontends/typescript/parser.c' in paths,
                                 'typescript' in chosen)

    def test_shared_code_links(self):
        """Shared code calls nothing that a compiler for these languages leaves out."""
        for language in ('c99', 'lua', 'typescript'):
            with self.subTest(language=language):
                chosen = bootstrap.select([language])
                done = subprocess.run(
                    [bootstrap.HOST, 'check', *bootstrap.sources(chosen), *bootstrap.portable_options(chosen)],
                    cwd=bootstrap.ROOT, env=dict(os.environ, ZIRAN_ROOT=str(bootstrap.ROOT)),
                    capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr[-600:])

    def test_portable_views(self):
        for language in ('c99', 'lua', 'typescript'):
            paths = bootstrap.sources(bootstrap.select([language], portable=True))
            self.assertIn('src/compiler/semantics/types/type_views.c', paths)
            for editor in ('python', 'lua', 'c99'):
                self.assertNotIn(f'src/compiler/driver/inspect/{editor}_view.c', paths)

    def test_tree_builtin_dependencies(self):
        # Inspect actual includes and declarations. A source list alone cannot
        # detect a checker table pulled into the shared loader through a header.
        for language in ('c99', 'lua', 'typescript'):
            with self.subTest(language=language):
                selected = bootstrap.select([language], portable=False)
                loader = subprocess.check_output(
                    ['cc', '-E', '-Isrc', *bootstrap.selection_flags(selected),
                     'src/compiler/semantics/binding/modules.c'],
                    cwd=bootstrap.ROOT, text=True)
                for marker in ('tree_builtins.h', 'FRONTEND_PROMISE_RESOLVE',
                               'frontend_web_globals', 'CONSOLE_METHODS', 'FRONTEND_WINDOW_MEMBER',
                               'frontend_reference(', 'python_receiver_call(', '"AsyncDisposableStack"'):
                    self.assertEqual(marker in loader, language == 'typescript', marker)
                self.assertIn('"print"', loader)

    def test_parser_free_headers(self):
        for language in ('c99', 'lua', 'go'):
            with self.subTest(language=language):
                flags = bootstrap.selection_flags({language})
                units = ['semantics/binding/modules.c', 'core/without_typescript.c']
                if '-DZIRAN_WITHOUT_TREE' not in flags:
                    units += ['semantics/binding/bind.c', 'semantics/checking/check_expression.c',
                              'semantics/checking/jsx.c', 'codegen/lower.c']
                deps = subprocess.check_output(
                    ['cc', '-MM', '-Isrc', *flags, *('src/compiler/' + unit for unit in units)],
                    cwd=bootstrap.ROOT, text=True)
                self.assertNotIn('frontends/typescript/', deps)

    def test_jsx_html_dependency(self):
        package = bootstrap.TOOLS['load_package']('typescript')
        header = 'modules/text/html/document.h'
        symbol = 'html_terminated_reference'
        self.assertEqual(package.MODULE_IMPORTS[header], (symbol,))
        check = bootstrap.TOOLS['module_imports']
        with self.assertRaisesRegex(AssertionError, 'omit .*document.h'):
            check(package, [symbol], [])
        with self.assertRaisesRegex(AssertionError, symbol):
            check(package, [], [header])

    def test_tree_without_parser(self):
        package = bootstrap.TOOLS['load_package']('go')
        package.REQUIRES = ()
        load = bootstrap.TOOLS['load_package']
        with patch.dict(bootstrap.TOOLS, load_package=lambda n: package if n == 'go' else load(n)):
            self.assertEqual(bootstrap.select(['go']), {'go', 'typescript'})
            native = bootstrap.select(['go'], portable=False)
            self.assertEqual(native, {'go'})
            flags = bootstrap.selection_flags(native)
            self.assertIn('-DZIRAN_WITHOUT_TYPESCRIPT', flags)
            self.assertNotIn('-DZIRAN_WITHOUT_TREE', flags)
            package.USES_TREE = 1
            with self.assertRaisesRegex(ValueError, 'USES_TREE'):
                bootstrap.selection_flags(native)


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
