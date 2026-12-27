#!/usr/bin/env python3
"""FTLC is opt-in for the check programs, as in the SDK Makefile. Without FTLC=1 or
ZIRAN_FTLC=1, and where FTLC cannot run, check_cc() picks CC and runs nothing."""

import contextlib
import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import standalone

AVX2 = "fpu sse4_2 avx avx2 bmi1 bmi2"


class FtlcSwitch(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="ziran-ftlc-switch-")
        self.addCleanup(temporary.cleanup)
        self.tmp = Path(temporary.name)

    def select(self, system="Linux", machine="x86_64", flags=AVX2, on_path=True, **env):
        """check_cc() on a pretend host, and what it printed."""
        cpuinfo = self.tmp / "cpuinfo"
        cpuinfo.write_text(f"processor\t: 0\nflags\t\t: {flags}\n")
        bin_dir = self.tmp / "bin"
        bin_dir.mkdir(exist_ok=True)
        ftlc = bin_dir / "ftlc"
        if on_path:
            # check_cc() only looks for it; running it would fail the build.
            ftlc.write_text("#!/bin/sh\nexit 1\n")
            ftlc.chmod(0o755)
        elif ftlc.exists():
            ftlc.unlink()
        environment = {key: value for key, value in os.environ.items()
                       if key not in ("CC", "FTLC", "ZIRAN_FTLC")}
        environment.update(env, PATH=str(bin_dir))
        standalone.note.cache_clear()
        stderr = io.StringIO()
        with mock.patch.dict(os.environ, environment, clear=True), \
                mock.patch.object(standalone, "CPUINFO", cpuinfo), \
                mock.patch.object(standalone.platform, "system", return_value=system), \
                mock.patch.object(standalone.platform, "machine", return_value=machine), \
                contextlib.redirect_stderr(stderr):
            return standalone.check_cc(), stderr.getvalue().splitlines()

    def test_default_is_cc(self):
        self.assertEqual(self.select(), (["cc"], []))
        self.assertEqual(self.select(CC="gcc"), (["gcc"], []))

    def test_switch_selects_ftlc(self):
        for env in ({"FTLC": "1"}, {"ZIRAN_FTLC": "1"}, {"CC": "gcc", "ZIRAN_FTLC": "1"}):
            self.assertEqual(self.select(**env), (["ftlc", "-j", "1"], []), env)

    def test_off_values_override_the_environment(self):
        for value in ("0", "no", "off", "false", ""):
            self.assertEqual(self.select(FTLC=value, ZIRAN_FTLC="1"), (["cc"], []), value)

    def test_cpu_without_avx2_and_bmi2_falls_back(self):
        self.assertEqual(self.select(flags="fpu sse4_2 avx", CC="gcc", ZIRAN_FTLC="1"),
                         (["gcc"], ["ftlc: this CPU has no AVX2 and BMI2, which FTLC needs; "
                                    "building with gcc instead."]))
        cc, lines = self.select(flags="fpu avx avx2 bmi1", FTLC="1")
        self.assertEqual(cc, ["cc"])
        self.assertEqual(len(lines), 1)
        self.assertIn("has no BMI2,", lines[0])

    def test_other_systems_fall_back(self):
        self.assertEqual(self.select(machine="aarch64", FTLC="1"),
                         (["cc"], ["ftlc: FTLC runs only on x86-64 Linux; "
                                   "building with cc instead."]))

    def test_missing_ftlc_falls_back(self):
        self.assertEqual(self.select(on_path=False, FTLC="1"),
                         (["cc"], ["ftlc: no ftlc on PATH; building with cc instead."]))

    def test_one_line_per_process(self):
        standalone.note.cache_clear()
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            for _ in range(3):
                standalone.note("ftlc: once")
        self.assertEqual(stderr.getvalue(), "ftlc: once\n")


if __name__ == "__main__":
    unittest.main()
