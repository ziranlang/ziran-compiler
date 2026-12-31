"""Exercise standalone CLI dispatch without building the compiler or running oracles."""
from contextlib import nullcontext, redirect_stdout
import io
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import bootstrap
import frontend_package
import standalone


class SharedChecksStarted(Exception):
    """Stop the unrestricted run once it reaches the shared checks."""


class StandaloneSelection(unittest.TestCase):
    def run_checks(self, *options):
        calls = []
        self.loaded = []

        def oracle(package, output):
            calls.append(package.name)
            return ""

        def package(name, frontends):
            self.loaded.append(name)
            return SimpleNamespace(ROOT=frontends / name, ARCHIVE=f"{name}.a", UNITS=(),
                                   REQUIRES=(), FIXTURES=[(name, "fixture", oracle)])

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for filename in ("src/zx/wire.h", "tools/sources.list", "ziran-compile",
                             "ziran-run", "zx-modules.so", "zx-process.so", "zx01-check"):
                path = root / filename
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            snapshot = (root, root, root, {}, None, root)
            argv = ["standalone.py", "--sdk", directory, "--build-dir", directory,
                    "--check", *options]
            # Keep the real parser, package dispatch and fixture iteration. Count oracle
            # calls so filtering the receipt after running every fixture cannot pass.
            with (patch.object(sys, "argv", argv), redirect_stdout(io.StringIO()),
                  patch.object(standalone, "staged_sources", return_value=nullcontext(snapshot)),
                  patch.object(standalone, "load_tools", return_value=frontend_package),
                  patch.object(frontend_package, "load_module", return_value=bootstrap),
                  patch.object(frontend_package, "load_package", side_effect=package),
                  patch.object(frontend_package, "build_archive", return_value={"requires": [],
                               "imports": [], "exports": [], "dependency_sha256": {}}),
                  patch.object(standalone, "build_validator", return_value=root / "zx01-check"),
                  patch.object(standalone, "build_runner", return_value=root / "ziran-run"),
                  patch.object(frontend_package.subprocess, "run"),
                  patch.object(frontend_package, "verify_image", return_value={}),
                  patch.object(standalone, "check_registers", side_effect=SharedChecksStarted)):
                try:
                    standalone.main()
                except SharedChecksStarted:
                    return calls, True
                return calls, False

    def test_c99_skips_python_and_shared_checks(self):
        calls, shared = self.run_checks("--frontend", "c99")
        self.assertEqual(calls.count("python"), 0)
        self.assertEqual(calls, ["c99"])
        self.assertEqual(self.loaded, ["c99"])
        self.assertFalse(shared)

    def test_multiple_selections_run_once_each(self):
        calls, shared = self.run_checks("--frontend", "python", "--frontend", "c99",
                                        "--frontend", "python")
        self.assertCountEqual(calls, ["python", "c99"])
        self.assertCountEqual(self.loaded, ["python", "typescript", "c99"])
        self.assertFalse(shared)

    def test_full_check_runs_every_frontend_and_enters_shared_checks(self):
        calls, shared = self.run_checks()
        self.assertIn("python", calls)
        self.assertCountEqual(calls, standalone.FRONTENDS)
        self.assertTrue(shared)


if __name__ == "__main__":
    unittest.main()
