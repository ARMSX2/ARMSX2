"""Checks that the speed profile (PGO) reaches the core build."""

import os
import stat
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import IOS_ROOT, ROOT, read


def _make_executable(path: Path, body: str) -> None:
    path.write_text(body, encoding="utf-8")
    path.chmod(path.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


class TestPcsx2PgoWiring(unittest.TestCase):
    def test_training_and_use_name_functions_alike(self):
        """With different names clang drops the profile of every file-local function without a warning."""
        cmake_text = read(ROOT / "pcsx2/CMakeLists.txt")
        self.assertIn("set(PCSX2_PGO_NAMES -mllvm -static-func-full-module-prefix=false)", cmake_text)
        self.assertIn("-fprofile-generate ${PCSX2_PGO_NAMES}", cmake_text)
        use = cmake_text[cmake_text.index("set(PCSX2_PGO_USE_OPTIONS"):]
        self.assertIn("${PCSX2_PGO_NAMES}", use[:use.index(")\n")])

    def test_build_ios_core_forwards_and_validates_pgo_profile(self):
        script_src = read(IOS_ROOT / "scripts/build-ios-core.sh")
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            scripts_dir = tmp_path / "scripts"
            scripts_dir.mkdir()
            script_copy = scripts_dir / "build-ios-core.sh"
            _make_executable(script_copy, script_src)

            cmake_log = tmp_path / "cmake_calls.log"
            stub_cmake = tmp_path / "stub_cmake"
            _make_executable(
                stub_cmake,
                "#!/usr/bin/env bash\n"
                "set -euo pipefail\n"
                f"printf '%s\\n' \"$*\" >> '{cmake_log}'\n"
                "build_dir=\"\"\n"
                "prev=\"\"\n"
                "for arg in \"$@\"; do\n"
                "  if [ \"$prev\" = \"-B\" ]; then build_dir=\"$arg\"; fi\n"
                "  prev=\"$arg\"\n"
                "done\n"
                "if [ -n \"$build_dir\" ]; then\n"
                "  mkdir -p \"$build_dir\"\n"
                "  : > \"$build_dir/build.ninja\"\n"
                "fi\n",
            )
            stub_ninja = tmp_path / "stub_ninja"
            _make_executable(stub_ninja, "#!/usr/bin/env bash\nexit 0\n")

            base_env = os.environ.copy()
            base_env.pop("ARMSX2_PGO_PROFILE", None)
            base_env.pop("ARMSX2_CORE_LOCKED", None)
            base_env["ARMSX2_CMAKE"] = str(stub_cmake)
            base_env["ARMSX2_NINJA"] = str(stub_ninja)

            # Without a profile the option is not passed.
            subprocess.run(
                [str(script_copy), "device-appstore", "--configure"],
                cwd=tmp_path,
                env=base_env,
                capture_output=True,
                text=True,
                check=True,
            )
            calls = cmake_log.read_text(encoding="utf-8").splitlines()
            self.assertEqual(len(calls), 1)
            self.assertNotIn("-DPCSX2_PGO_PROFILE=", calls[0])

            # A missing file stops the build before CMake runs.
            bad_env = base_env.copy()
            bad_env["ARMSX2_PGO_PROFILE"] = str(tmp_path / "missing.profdata")
            bad_res = subprocess.run(
                [str(script_copy), "device-appstore", "--configure"],
                cwd=tmp_path,
                env=bad_env,
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(bad_res.returncode, 0)
            self.assertTrue(bad_res.stderr.strip(), "expected error message on stderr")
            self.assertEqual(len(cmake_log.read_text(encoding="utf-8").splitlines()), 1)

            # A relative path is passed on, and remembered, as an absolute one.
            prof_rel = Path("profiles/test.profdata")
            prof_abs = (tmp_path / prof_rel).resolve()
            prof_abs.parent.mkdir(parents=True)
            prof_abs.write_bytes(b"profdata")

            good_env = base_env.copy()
            good_env["ARMSX2_PGO_PROFILE"] = str(prof_rel)
            subprocess.run(
                [str(script_copy), "device-appstore", "--configure"],
                cwd=tmp_path,
                env=good_env,
                capture_output=True,
                text=True,
                check=True,
            )
            calls = cmake_log.read_text(encoding="utf-8").splitlines()
            self.assertEqual(len(calls), 2)
            self.assertIn(f"-DPCSX2_PGO_PROFILE={prof_abs}", calls[1])
            stamp = (tmp_path / "build/core-device-appstore/configure.stamp").read_text(encoding="utf-8")
            self.assertIn(f"-DPCSX2_PGO_PROFILE={prof_abs}", stamp)

            # Dropping the profile configures from scratch, or CMake's cache would keep it.
            subprocess.run(
                [str(script_copy), "device-appstore", "--configure"],
                cwd=tmp_path,
                env=base_env,
                capture_output=True,
                text=True,
                check=True,
            )
            calls = cmake_log.read_text(encoding="utf-8").splitlines()
            self.assertEqual(len(calls), 3)
            self.assertIn("--fresh", calls[2].split())
            self.assertNotIn("-DPCSX2_PGO_PROFILE=", calls[2])


if __name__ == "__main__":
    unittest.main()
