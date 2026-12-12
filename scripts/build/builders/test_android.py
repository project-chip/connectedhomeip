#!/usr/bin/env python3

# Copyright (c) 2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

import io
import os
import sys
import tempfile
import unittest
from unittest import mock

BUILD_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if BUILD_ROOT not in sys.path:
    sys.path.insert(0, BUILD_ROOT)

from build.targets import BuildAndroidTarget  # noqa: E402
from builders.android import AndroidApp, AndroidBoard, AndroidBuilder  # noqa: E402
from builders.builder import BuilderOptions, BuildProfile, OutDirLock  # noqa: E402
from runner import PrintOnlyRunner  # noqa: E402


class TestAndroidBuilderCoverage(unittest.TestCase):
    def _make_builder(
        self,
        output_dir: str,
        *,
        use_coverage: bool = False,
        optimize_size: bool = False,
        build_profile: BuildProfile = BuildProfile.DEFAULT,
    ) -> AndroidBuilder:
        root = "/TEST/BUILD/ROOT"
        runner = PrintOnlyRunner(io.StringIO(), root=root)
        builder = AndroidBuilder(
            root=root,
            runner=runner,
            output_dir_lock=OutDirLock(),
            board=AndroidBoard.X64,
            app=AndroidApp.CHIP_TOOL,
            optimize_size=optimize_size,
            use_coverage=use_coverage,
        )
        builder.identifier = "android-x64-chip-tool"
        builder.output_dir = output_dir
        builder.options = BuilderOptions(build_profile=build_profile)
        return builder

    def test_parse_args_gn_use_coverage(self):
        self.assertFalse(AndroidBuilder._parse_args_gn_use_coverage(""))
        self.assertFalse(
            AndroidBuilder._parse_args_gn_use_coverage("# use_coverage = true\n")
        )
        self.assertFalse(
            AndroidBuilder._parse_args_gn_use_coverage("my_use_coverage = true\n")
        )
        self.assertFalse(
            AndroidBuilder._parse_args_gn_use_coverage("use_coverage = false\n")
        )
        self.assertTrue(
            AndroidBuilder._parse_args_gn_use_coverage("use_coverage=true\n")
        )
        self.assertTrue(
            AndroidBuilder._parse_args_gn_use_coverage(
                "  use_coverage  =  true  # inline comment\n"
            )
        )
        # Last assignment wins (GN semantics).
        self.assertFalse(
            AndroidBuilder._parse_args_gn_use_coverage(
                "use_coverage = true\nuse_coverage = false\n"
            )
        )
        self.assertTrue(
            AndroidBuilder._parse_args_gn_use_coverage(
                "use_coverage = false\nuse_coverage = true\n"
            )
        )

    def test_generate_reuse_mismatch_false_to_true_raises(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            args_gn = os.path.join(tmpdir, "args.gn")
            with open(args_gn, "w", encoding="utf-8") as fh:
                fh.write('target_os = "android"\n# use_coverage = true\n')

            builder = self._make_builder(tmpdir, use_coverage=True)
            with mock.patch.dict(os.environ, {}, clear=False):
                os.environ.pop("CIRQUE_COVERAGE", None)
                with self.assertRaisesRegex(RuntimeError, "Cannot reuse"):
                    builder.generate()

    def test_generate_reuse_mismatch_true_to_false_raises(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            args_gn = os.path.join(tmpdir, "args.gn")
            with open(args_gn, "w", encoding="utf-8") as fh:
                fh.write('target_os = "android"\n  use_coverage  =  true  # enabled\n')

            builder = self._make_builder(tmpdir, use_coverage=False)
            with mock.patch.dict(os.environ, {}, clear=False):
                os.environ.pop("CIRQUE_COVERAGE", None)
                with self.assertRaisesRegex(RuntimeError, "Cannot reuse"):
                    builder.generate()

    def test_generate_reuse_matching_coverage_succeeds(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            args_gn = os.path.join(tmpdir, "args.gn")
            with open(args_gn, "w", encoding="utf-8") as fh:
                fh.write('target_os = "android"\nuse_coverage = true\n')

            builder_on = self._make_builder(tmpdir, use_coverage=True)
            with mock.patch.dict(os.environ, {}, clear=False):
                os.environ.pop("CIRQUE_COVERAGE", None)
                builder_on.generate()

            with open(args_gn, "w", encoding="utf-8") as fh:
                fh.write('target_os = "android"\n# use_coverage = true\n')

            builder_off = self._make_builder(tmpdir, use_coverage=False)
            with mock.patch.dict(os.environ, {}, clear=False):
                os.environ.pop("CIRQUE_COVERAGE", None)
                builder_off.generate()

    def test_generate_reuse_oserror_logs_warning(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            args_gn = os.path.join(tmpdir, "args.gn")
            with open(args_gn, "w", encoding="utf-8") as fh:
                fh.write("use_coverage = true\n")

            builder = self._make_builder(tmpdir, use_coverage=True)
            with (
                mock.patch("builtins.open", side_effect=OSError("permission denied")),
                self.assertLogs("builders.android", level="WARNING") as cm,
            ):
                builder.generate()
            self.assertTrue(
                any("Failed to read" in msg and "permission denied" in msg for msg in cm.output)
            )

    def test_coverage_ignores_ambient_cirque_coverage_env(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            builder = self._make_builder(tmpdir, use_coverage=False)
            with mock.patch.dict(os.environ, {"CIRQUE_COVERAGE": "1"}, clear=False):
                self.assertFalse(builder._coverage_enabled())
                self.assertEqual(builder._gradle_coverage_flags(), [])

    def test_gradle_coverage_script_has_no_ambient_env_fallback(self):
        gradle_path = os.path.abspath(
            os.path.join(
                os.path.dirname(__file__),
                "..",
                "..",
                "..",
                "examples",
                "android",
                "cirque-coverage.gradle",
            )
        )
        with open(gradle_path, encoding="utf-8") as f:
            content = f.read()
        self.assertIn("gradleProperty('cirqueCoverage')", content)
        self.assertNotIn("environmentVariable('CIRQUE_COVERAGE')", content)

    def test_coverage_conflicts_with_size_optimized_or_release_fail_fast(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            builder = self._make_builder(
                tmpdir, use_coverage=True, optimize_size=True
            )
            with self.assertRaisesRegex(ValueError, "incompatible"):
                builder._coverage_enabled()

            for profile in (BuildProfile.RELEASE, BuildProfile.RELEASE_SIZE):
                release_builder = self._make_builder(
                    tmpdir, use_coverage=True, build_profile=profile
                )
                with self.assertRaisesRegex(ValueError, "incompatible"):
                    release_builder._coverage_enabled()

    def test_build_android_target_coverage_modifier(self):
        target = BuildAndroidTarget()
        root = "/TEST/BUILD/ROOT"
        runner = PrintOnlyRunner(io.StringIO(), root=root)
        builder = target.Create(
            "android-x64-chip-tool-coverage",
            runner=runner,
            repository_path=root,
            output_prefix="/OUTPUT/DIR",
            verbose=False,
            quiet=True,
            ninja_jobs=None,
            builder_options=BuilderOptions(),
            output_dir_lock=OutDirLock(),
        )
        self.assertIsNotNone(builder)
        self.assertIsInstance(builder, AndroidBuilder)
        self.assertTrue(builder.use_coverage)
        self.assertEqual(builder._gradle_coverage_flags(), ["-PcirqueCoverage=true"])

        for conflicting_name in (
            "android-x64-chip-tool-size-optimized-coverage",
            "android-x64-chip-tool-coverage-size-optimized",
        ):
            conflicting = target.Create(
                conflicting_name,
                runner=runner,
                repository_path=root,
                output_prefix="/OUTPUT/DIR",
                verbose=False,
                quiet=True,
                ninja_jobs=None,
                builder_options=BuilderOptions(),
                output_dir_lock=OutDirLock(),
            )
            self.assertIsNone(conflicting)


if __name__ == "__main__":
    unittest.main()
