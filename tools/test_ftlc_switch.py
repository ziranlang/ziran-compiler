#!/usr/bin/env python3
"""Check the SDK compiler selection rules without invoking or fetching FTLC."""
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
        """Run check_cc() with controlled host capabilities."""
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
        environment.update(env, PATH=str(bin_dir), HOME=str(self.tmp))
        with mock.patch.dict(os.environ, environment, clear=True), \
                mock.patch.object(standalone, "CPUINFO", cpuinfo), \
                mock.patch.object(standalone.platform, "system", return_value=system), \
                mock.patch.object(standalone.platform, "machine", return_value=machine):
            return standalone.check_cc()

    def test_default_is_cc(self):
        self.assertEqual(self.select(), ["cc"])
        self.assertEqual(self.select(CC="gcc"), ["gcc"])

    def test_machine_preference(self):
        settings = self.tmp / ".config/ziran/build.mk"
        settings.parent.mkdir(parents=True)
        settings.write_text("# Local compiler\nZIRAN_FTLC ?= 1 # checks\n")
        self.assertEqual(self.select(), ["ftlc", "-j", "1"])
        self.assertEqual(self.select(CC="gcc"), ["gcc"])
        self.assertEqual(self.select(FTLC="0"), ["cc"])
        self.assertEqual(self.select(ZIRAN_FTLC="0"), ["cc"])
        with self.assertRaisesRegex(SystemExit, "no ftlc on PATH"):
            self.select(on_path=False)

    def test_switch_selects_ftlc(self):
        for env in ({"FTLC": "1"}, {"ZIRAN_FTLC": "1"}, {"CC": "gcc", "FTLC": "1"}):
            self.assertEqual(self.select(**env), ["ftlc", "-j", "1"], env)

    def test_cc_overrides_machine_preference(self):
        self.assertEqual(self.select(CC="gcc", ZIRAN_FTLC="1", on_path=False), ["gcc"])

    def test_off_values_override_the_environment(self):
        for value in ("0", "no", "off", "false", "", " 0 "):
            self.assertEqual(self.select(FTLC=value, ZIRAN_FTLC="1"), ["cc"], value)

    def test_cpu_requirements(self):
        for flags, missing in (("avx", "AVX2 and BMI2"), ("avx2", "BMI2"), ("bmi2", "AVX2")):
            with self.assertRaisesRegex(SystemExit, f"no {missing},.*FTLC=0"):
                self.select(flags=flags, ZIRAN_FTLC="1")

    def test_other_systems_stop(self):
        for host in ({"machine": "aarch64"}, {"system": "Darwin"}):
            with self.assertRaisesRegex(SystemExit, "only on x86-64 Linux"):
                self.select(FTLC="1", **host)

    def test_missing_ftlc_stops(self):
        with self.assertRaisesRegex(SystemExit, "no ftlc on PATH.*FTLC=0 to use gcc"):
            self.select(on_path=False, CC="gcc", FTLC="1")


if __name__ == "__main__":
    unittest.main()
