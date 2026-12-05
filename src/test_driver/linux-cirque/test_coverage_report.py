"""
Copyright (c) 2026 Project CHIP Authors

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
"""

import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

_CUR_DIR = Path(__file__).resolve().parent
if str(_CUR_DIR) not in sys.path:
    sys.path.insert(0, str(_CUR_DIR))

from helper.coverage_report import (  # noqa: E402 isort:skip
    append_llvm_profraw_coverage,
    canonicalize_lcov_symlinks,
    parse_lcov_info,
    compute_metrics,
    generate_markdown_summary,
    sanitize_lcov_out_of_range_lines,
)

SAMPLE_LCOV_DATA = """TN:
SF:/home/user/connectedhomeip/src/app/CommandSender.cpp
FN:10,CommandSender::Init
FN:25,CommandSender::SendCommand
FNDA:1,CommandSender::Init
FNDA:0,CommandSender::SendCommand
FNF:2
FNH:1
DA:10,1
DA:11,1
DA:12,1
DA:25,0
DA:26,0
LF:5
LH:3
end_of_record
SF:/home/user/connectedhomeip/src/transport/SessionManager.cpp
FN:15,SessionManager::Init
FNDA:1,SessionManager::Init
FNF:1
FNH:1
DA:15,2
DA:16,2
LF:2
LH:2
end_of_record
SF:/home/user/connectedhomeip/examples/platform/linux/AppMain.cpp
FN:50,main
FNDA:1,main
FNF:1
FNH:1
DA:50,1
DA:51,0
LF:2
LH:1
end_of_record
"""


class TestCoverageReport(unittest.TestCase):

    def test_parse_lcov_info(self):
        stats = parse_lcov_info(SAMPLE_LCOV_DATA)
        self.assertEqual(len(stats), 3)

        app_stats = stats["/home/user/connectedhomeip/src/app/CommandSender.cpp"]
        self.assertEqual(app_stats["lines_found"], 5)
        self.assertEqual(app_stats["lines_hit"], 3)
        self.assertEqual(app_stats["functions_found"], 2)
        self.assertEqual(app_stats["functions_hit"], 1)

        transport_stats = stats["/home/user/connectedhomeip/src/transport/SessionManager.cpp"]
        self.assertEqual(transport_stats["lines_found"], 2)
        self.assertEqual(transport_stats["lines_hit"], 2)

    def test_compute_metrics(self):
        stats = parse_lcov_info(SAMPLE_LCOV_DATA)
        chip_root = Path("/home/user/connectedhomeip")
        metrics = compute_metrics(stats, chip_root=chip_root)

        overall = metrics["overall"]
        self.assertEqual(overall["total_files"], 3)
        self.assertEqual(overall["lines_found"], 9)
        self.assertEqual(overall["lines_hit"], 6)
        self.assertAlmostEqual(overall["line_coverage_pct"], 66.67, places=2)
        self.assertEqual(overall["functions_found"], 4)
        self.assertEqual(overall["functions_hit"], 3)
        self.assertAlmostEqual(overall["function_coverage_pct"], 75.0, places=2)

        subsystems = metrics["subsystems"]
        self.assertIn("src/app", subsystems)
        self.assertEqual(subsystems["src/app"]["file_count"], 1)
        self.assertEqual(subsystems["src/app"]["lines_found"], 5)
        self.assertEqual(subsystems["src/app"]["lines_hit"], 3)
        self.assertAlmostEqual(subsystems["src/app"]["line_coverage_pct"], 60.0, places=2)

        self.assertIn("src/transport", subsystems)
        self.assertEqual(subsystems["src/transport"]["lines_found"], 2)
        self.assertEqual(subsystems["src/transport"]["lines_hit"], 2)
        self.assertAlmostEqual(subsystems["src/transport"]["line_coverage_pct"], 100.0, places=2)

        self.assertIn("examples", subsystems)
        self.assertEqual(subsystems["examples"]["lines_found"], 2)
        self.assertEqual(subsystems["examples"]["lines_hit"], 1)
        self.assertAlmostEqual(subsystems["examples"]["line_coverage_pct"], 50.0, places=2)

    def test_generate_markdown_summary(self):
        stats = parse_lcov_info(SAMPLE_LCOV_DATA)
        metrics = compute_metrics(stats, chip_root=Path("/home/user/connectedhomeip"))
        md = generate_markdown_summary(metrics, title="Test Report")

        self.assertIn("# Test Report", md)
        self.assertIn("66.67%", md)
        self.assertIn("`src/app`", md)
        self.assertIn("`src/transport`", md)
        self.assertIn("`examples`", md)

    def test_compute_metrics_relative_and_unnormalized(self):
        # Test with unnormalized paths (e.g. scripts/tests/../..)
        chip_root = Path("/home/user/connectedhomeip")
        unnormalized_stats = {
            "/home/user/connectedhomeip/scripts/tests/../../"
            "src/app/Server.cpp": {
                "lines_found": 10,
                "lines_hit": 5,
                "functions_found": 2,
                "functions_hit": 1,
            },
            "/home/user/connectedhomeip/src/transport/Session.cpp": {
                "lines_found": 8,
                "lines_hit": 4,
                "functions_found": 1,
                "functions_hit": 1,
            },
        }
        # Normalize keys as coverage_report would
        normalized_stats = {
            os.path.normpath(k): v for k, v in unnormalized_stats.items()
        }
        metrics = compute_metrics(normalized_stats, chip_root=chip_root)
        self.assertEqual(metrics["overall"]["total_files"], 2)
        self.assertEqual(metrics["subsystems"]["src/app"]["file_count"], 1)
        self.assertEqual(metrics["subsystems"]["src/app"]["lines_found"], 10)
        self.assertEqual(
            metrics["subsystems"]["src/transport"]["file_count"], 1
        )

    def test_zero_instrumented_files_warning(self):
        empty_stats = {}
        metrics = compute_metrics(
            empty_stats, chip_root=Path("/home/user/connectedhomeip")
        )
        self.assertEqual(metrics["overall"]["total_files"], 0)
        self.assertEqual(metrics["overall"]["lines_found"], 0)
        self.assertEqual(metrics["overall"]["line_coverage_pct"], 0.0)

    def test_detect_gcov_tool(self):
        from helper.coverage_report import detect_gcov_tool  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            tmppath = Path(tmpdir)
            # Create a mock gcno file with GCC 13 header (oncg + *33B)
            gcno_file = tmppath / "test.gcno"
            with open(gcno_file, "wb") as f:
                f.write(b"oncg*33Bextra_data")
            env_patch = {k: v for k, v in os.environ.items() if k != "CIRQUE_GCOV_TOOL"}
            with (
                mock.patch.dict(os.environ, env_patch, clear=True),
                mock.patch.object(
                    shutil,
                    "which",
                    side_effect=lambda name: f"/usr/bin/{name}" if name in ("gcov-13", "gcov-14", "gcov") else None,
                ),
            ):
                tool = detect_gcov_tool(tmppath)
            self.assertEqual(tool, "/usr/bin/gcov-13")

    def test_parse_lcov_info_merges_duplicate_sf(self):
        dup_lcov = (
            "TN:\n"
            "SF:/home/user/connectedhomeip/src/app/CommandSender.cpp\n"
            "FN:10,CommandSender::Init\n"
            "FN:25,CommandSender::SendCommand\n"
            "FNDA:1,CommandSender::Init\n"
            "FNDA:0,CommandSender::SendCommand\n"
            "DA:10,1\n"
            "DA:11,0\n"
            "LF:2\n"
            "LH:1\n"
            "end_of_record\n"
            "SF:/home/user/connectedhomeip/src/app/CommandSender.cpp\n"
            "FN:10,CommandSender::Init\n"
            "FN:25,CommandSender::SendCommand\n"
            "FNDA:0,CommandSender::Init\n"
            "FNDA:2,CommandSender::SendCommand\n"
            "DA:10,0\n"
            "DA:11,3\n"
            "DA:12,0\n"
            "LF:3\n"
            "LH:1\n"
            "end_of_record\n"
        )
        stats = parse_lcov_info(dup_lcov)
        self.assertEqual(len(stats), 1)
        s = stats["/home/user/connectedhomeip/src/app/CommandSender.cpp"]
        self.assertEqual(s["lines_found"], 3)
        self.assertEqual(s["lines_hit"], 2)
        self.assertEqual(s["functions_found"], 2)
        self.assertEqual(s["functions_hit"], 2)

    def test_canonicalize_lcov_symlinks_normalizes_ci_prefix_unconditionally(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            chip_root = Path(tmpdir) / "connectedhomeip"
            chip_root.mkdir()
            raw_info = Path(tmpdir) / "lcov_raw.info"
            raw_info.write_text(
                "TN:\n"
                "SF:/__w/connectedhomeip/connectedhomeip/third_party/nlio/repo/include/nlio.h\n"
                "DA:1,1\n"
                "end_of_record\n"
                "SF:/home/runner/work/connectedhomeip/connectedhomeip/src/app/Missing.cpp\n"
                "DA:2,1\n"
                "end_of_record\n"
            )
            canonicalize_lcov_symlinks(raw_info, chip_root)
            normalized = raw_info.read_text()
            resolved = chip_root.resolve()
            self.assertIn(f"SF:{resolved}/third_party/nlio/repo/include/nlio.h\n", normalized)
            self.assertIn(f"SF:{resolved}/src/app/Missing.cpp\n", normalized)
            self.assertNotIn("/__w/", normalized)
            self.assertNotIn("/home/runner/work/", normalized)

    def test_sanitize_lcov_3_field_fn_record_and_drops_matching_fnda(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            src_file = Path(tmpdir) / "Server.cpp"
            src_file.write_text("line1\nline2\nline3\n")
            raw_info = Path(tmpdir) / "lcov_raw.info"
            raw_info.write_text(
                "TN:\n"
                f"SF:{src_file}\n"
                "FN:1,3,chip::app::Keep<int, bool>(int, bool)\n"
                "FN:2,5,chip::app::SpanningEof(int)\n"
                "FN:6,8,chip::app::PastEof(int)\n"
                "FNDA:2,chip::app::Keep<int, bool>(int, bool)\n"
                "FNDA:1,chip::app::SpanningEof(int)\n"
                "FNDA:1,chip::app::PastEof(int)\n"
                "FNF:3\n"
                "FNH:3\n"
                "DA:1,2\n"
                "LF:1\n"
                "LH:1\n"
                "end_of_record\n"
            )
            removed = sanitize_lcov_out_of_range_lines(raw_info)
            self.assertEqual(removed, 4)
            sanitized = raw_info.read_text()
            self.assertIn("FN:1,3,chip::app::Keep<int, bool>(int, bool)\n", sanitized)
            self.assertIn("FNDA:2,chip::app::Keep<int, bool>(int, bool)\n", sanitized)
            self.assertNotIn("SpanningEof", sanitized)
            self.assertNotIn("PastEof", sanitized)
            self.assertIn("FNF:1\n", sanitized)
            self.assertIn("FNH:1\n", sanitized)

    def test_default_chip_root_is_repo_root(self):
        from helper import coverage_report  # noqa: E402 isort:skip
        default_root = Path(coverage_report.__file__).resolve().parents[4]
        self.assertTrue((default_root / "src").is_dir())
        self.assertTrue((default_root / "examples").is_dir())

    def test_canonicalize_lcov_symlinks(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            chip_root = Path(tmpdir) / "connectedhomeip"
            chip_root.mkdir()
            raw_info = Path(tmpdir) / "lcov_raw.info"
            raw_info.write_text(
                "TN:\n"
                f"SF:{chip_root}/examples/all-clusters-app/linux/third_party/"
                "connectedhomeip/src/app/Server.cpp\n"
                "DA:10,1\n"
                "end_of_record\n"
                "TN:\n"
                f"SF:{chip_root}/examples/lighting-app/linux/third_party/"
                "connectedhomeip/third_party/perfetto/repo/sdk/perfetto.cc\n"
                "DA:20,1\n"
                "end_of_record\n"
            )
            canonicalize_lcov_symlinks(raw_info, chip_root)
            normalized = raw_info.read_text()
            resolved = chip_root.resolve()
            self.assertIn(f"SF:{resolved}/src/app/Server.cpp\n", normalized)
            self.assertIn(
                f"SF:{resolved}/third_party/perfetto/repo/sdk/perfetto.cc\n",
                normalized,
            )
            self.assertNotIn(
                "examples/all-clusters-app/linux/third_party/connectedhomeip",
                normalized,
            )

    def test_sanitize_lcov_out_of_range_lines(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            src_file = Path(tmpdir) / "StatusCodeList.h"
            # 3 physical lines; DA:4 (LLVM EOF counter) is out of range.
            src_file.write_text("line1\nline2\nline3\n")
            raw_info = Path(tmpdir) / "lcov_raw.info"
            raw_info.write_text(
                "TN:\n"
                f"SF:{src_file}\n"
                "DA:1,1\n"
                "DA:3,2\n"
                "DA:4,1\n"
                "LF:3\n"
                "LH:3\n"
                "end_of_record\n"
            )
            removed = sanitize_lcov_out_of_range_lines(raw_info)
            self.assertEqual(removed, 1)
            sanitized = raw_info.read_text()
            self.assertIn("DA:1,1\n", sanitized)
            self.assertIn("DA:3,2\n", sanitized)
            self.assertNotIn("DA:4,1", sanitized)
            self.assertIn("LF:2\n", sanitized)
            self.assertIn("LH:2\n", sanitized)

    def test_sanitize_lcov_drops_matching_fnda_and_updates_fn_counts(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            src_file = Path(tmpdir) / "Server.cpp"
            src_file.write_text("line1\nline2\nline3\n")
            raw_info = Path(tmpdir) / "lcov_raw.info"
            raw_info.write_text(
                "TN:\n"
                f"SF:{src_file}\n"
                "FN:1,chip::app::Keep<int, bool>(int, bool)\n"
                "FN:5,chip::app::OutOfRange(int)\n"
                "FNDA:2,chip::app::Keep<int, bool>(int, bool)\n"
                "FNDA:1,chip::app::OutOfRange(int)\n"
                "FNF:2\n"
                "FNH:2\n"
                "DA:1,2\n"
                "LF:1\n"
                "LH:1\n"
                "end_of_record\n"
            )
            removed = sanitize_lcov_out_of_range_lines(raw_info)
            self.assertEqual(removed, 2)
            sanitized = raw_info.read_text()
            self.assertIn("FN:1,chip::app::Keep<int, bool>(int, bool)\n", sanitized)
            self.assertIn("FNDA:2,chip::app::Keep<int, bool>(int, bool)\n", sanitized)
            self.assertNotIn("OutOfRange", sanitized)
            self.assertIn("FNF:1\n", sanitized)
            self.assertIn("FNH:1\n", sanitized)

    def test_merge_coverage_tracefiles_validation_errors(self):
        from helper.coverage_report import merge_coverage_tracefiles  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            with self.assertRaises(ValueError):
                merge_coverage_tracefiles([], root / "cov", root, skip_genhtml=True)
            missing = root / "missing.info"
            with self.assertRaises(FileNotFoundError):
                merge_coverage_tracefiles([missing], root / "cov", root, skip_genhtml=True)
            empty = root / "empty.info"
            empty.write_text("")
            with self.assertRaises(FileNotFoundError):
                merge_coverage_tracefiles([empty], root / "cov", root, skip_genhtml=True)

    @unittest.skipUnless(shutil.which("lcov"), "lcov not installed")
    def test_merge_coverage_tracefiles_overlapping_sf(self):
        from helper.coverage_report import merge_coverage_tracefiles  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            chip_root = root / "connectedhomeip"
            src = chip_root / "src" / "app" / "CommandSender.cpp"
            src.parent.mkdir(parents=True)
            src.write_text("line1\nline2\nline3\nline4\n")
            shard_a = root / "shard_a.info"
            shard_b = root / "shard_b.info"
            shard_a.write_text(
                "TN:\n"
                f"SF:{src}\n"
                "FN:1,CommandSender::Init\n"
                "FNDA:1,CommandSender::Init\n"
                "FNF:1\n"
                "FNH:1\n"
                "DA:1,1\n"
                "DA:2,0\n"
                "LF:2\n"
                "LH:1\n"
                "end_of_record\n"
            )
            shard_b.write_text(
                "TN:\n"
                f"SF:{src}\n"
                "FN:1,CommandSender::Init\n"
                "FNDA:0,CommandSender::Init\n"
                "FNF:1\n"
                "FNH:0\n"
                "DA:1,0\n"
                "DA:2,3\n"
                "LF:2\n"
                "LH:1\n"
                "end_of_record\n"
            )
            json_path, md_path = merge_coverage_tracefiles(
                [shard_a, shard_b], root / "merged", chip_root, skip_genhtml=True
            )
            metrics = json.loads(Path(json_path).read_text())
            self.assertEqual(metrics["overall"]["total_files"], 1)
            self.assertEqual(metrics["overall"]["lines_found"], 2)
            self.assertEqual(metrics["overall"]["lines_hit"], 2)
            self.assertTrue(Path(md_path).is_file())
            self.assertTrue((root / "merged" / "lcov.info").is_file())


class TestAppendLlvmProfrawCoverage(unittest.TestCase):
    """Verifies ARM32 .profraw files are merged into the lcov tracefile."""

    def setUp(self):
        self._env_patcher = mock.patch.dict(os.environ, {}, clear=False)
        self._env_patcher.start()
        os.environ.pop("ANDROID_NDK_ROOT", None)
        os.environ.pop("ANDROID_NDK_HOME", None)
        self._tmp = tempfile.TemporaryDirectory()
        root = Path(self._tmp.name)
        self.chip_root = root / "connectedhomeip"
        self.out_dir = self.chip_root / "out/debug"
        self.output_dir = root / "cov"
        self.output_dir.mkdir(parents=True)
        self.raw_info = self.output_dir / "lcov_raw.info"
        self.raw_info.write_text("SF:/x86/only.cpp\nend_of_record\n")
        bin_dir = self.chip_root / ".environment/cipd/packages/pigweed/bin"
        bin_dir.mkdir(parents=True)
        self.cov_args = root / "llvm-cov.args"
        # llvm-profdata writes the -o file; llvm-cov records its arguments
        # and prints one lcov record.
        (bin_dir / "llvm-profdata").write_text(
            '#!/bin/sh\nwhile [ "$1" != "-o" ]; do shift; done; '
            'echo merged > "$2"\n')
        (bin_dir / "llvm-cov").write_text(
            f'#!/bin/sh\necho "$@" >> {self.cov_args}\n'
            'printf "SF:/arm/silabs/AppTask.cpp\\nDA:1,1\\n'
            'end_of_record\\n"\n')
        for tool in ("llvm-profdata", "llvm-cov"):
            (bin_dir / tool).chmod(0o755)

    def tearDown(self):
        self._env_patcher.stop()
        self._tmp.cleanup()

    def _write(self, rel: str, content: bytes) -> Path:
        path = self.chip_root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)
        return path

    def _append(self) -> bool:
        return append_llvm_profraw_coverage(
            self.out_dir, self.output_dir, self.chip_root, self.raw_info)

    def test_no_profraw_leaves_tracefile_unchanged(self):
        self._write("out/arm-silabs-thread/chip-silabs-lit-icd-app",
                    b"ELF __llvm_covmap")
        self.assertFalse(self._append())
        self.assertEqual(self.raw_info.read_text(),
                         "SF:/x86/only.cpp\nend_of_record\n")

    def test_profraw_without_instrumented_binary_is_skipped(self):
        self._write("out/debug/profraw/lit-icd-1-0.profraw", b"raw")
        self._write("out/arm-silabs-thread/chip-silabs-lit-icd-app", b"ELF")
        self.assertFalse(self._append())
        self.assertFalse(self.cov_args.exists())

    def test_profraw_is_exported_for_instrumented_binaries_only(self):
        self._write("out/debug/profraw/lit-icd-1-0.profraw", b"raw")
        lit_icd = self._write(
            "out/arm-silabs-thread/chip-silabs-lit-icd-app",
            b"ELF __llvm_covmap")
        lighting = self._write("out/arm-silabs/chip-silabs-lighting-app",
                               b"ELF")
        self.assertTrue(self._append())
        info = self.raw_info.read_text()
        self.assertIn("SF:/x86/only.cpp\n", info)
        self.assertIn("SF:/arm/silabs/AppTask.cpp\n", info)
        args = self.cov_args.read_text()
        self.assertIn(f"-object {lit_icd}", args)
        self.assertNotIn(str(lighting), args)

    def test_android_libchipcontroller_and_arm32_exported_separately(self):
        self._write("out/debug/profraw/3dc12c79-coverage_4521.profraw", b"raw")
        lit_icd = self._write(
            "out/arm-silabs-thread/chip-silabs-lit-icd-app",
            b"ELF __llvm_covmap")
        android_jni = self._write(
            "out/android-x64-chip-tool/lib/jni/x86_64/libCHIPController.so",
            b"ELF __llvm_covmap")
        with mock.patch("helper.coverage_report.glob.glob", return_value=[]):
            self.assertTrue(self._append())
        lines = self.cov_args.read_text().splitlines()
        self.assertEqual(len(lines), 2)
        self.assertTrue(any(f"-object {lit_icd}" in line for line in lines))
        self.assertTrue(any(f"-object {android_jni}" in line for line in lines))

    def test_android_binary_prefers_ndk_llvm_tools_over_path(self):
        root = Path(self._tmp.name)
        ndk_root = root / "ndk"
        ndk_bin = ndk_root / "toolchains/llvm/prebuilt/linux-x86_64/bin"
        ndk_bin.mkdir(parents=True)
        ndk_cov_args = root / "ndk-llvm-cov.args"
        (ndk_bin / "llvm-profdata").write_text(
            '#!/bin/sh\nwhile [ "$1" != "-o" ]; do shift; done; '
            'echo ndk_merged > "$2"\n'
        )
        (ndk_bin / "llvm-cov").write_text(
            f'#!/bin/sh\necho "$@" >> {ndk_cov_args}\n'
            'printf "SF:/android/jni/ChipController.cpp\\nDA:1,1\\nend_of_record\\n"\n'
        )
        for tool in ("llvm-profdata", "llvm-cov"):
            (ndk_bin / tool).chmod(0o755)

        self._write("out/debug/profraw/android.profraw", b"raw")
        android_jni = self._write(
            "out/android-x64-chip-tool/lib/jni/x86_64/libCHIPController.so",
            b"ELF __llvm_covmap",
        )
        with mock.patch.dict(os.environ, {"ANDROID_NDK_ROOT": str(ndk_root)}):
            self.assertTrue(self._append())
        self.assertTrue(ndk_cov_args.exists())
        self.assertIn(f"-object {android_jni}", ndk_cov_args.read_text())
        self.assertFalse(self.cov_args.exists())

    def test_llvm_subprocess_calls_pass_timeout(self):
        self._write("out/debug/profraw/lit-icd-1-0.profraw", b"raw")
        self._write(
            "out/arm-silabs-thread/chip-silabs-lit-icd-app",
            b"ELF __llvm_covmap",
        )
        real_run = subprocess.run
        recorded_timeouts = []

        def _spy_run(*args, **kwargs):
            recorded_timeouts.append(kwargs.get("timeout"))
            return real_run(*args, **kwargs)

        with mock.patch("helper.coverage_report.subprocess.run", side_effect=_spy_run):
            self.assertTrue(
                append_llvm_profraw_coverage(
                    self.out_dir, self.output_dir, self.chip_root, self.raw_info, timeout=123
                )
            )
        self.assertTrue(recorded_timeouts)
        self.assertTrue(all(t == 123 for t in recorded_timeouts))

    @unittest.skipUnless(shutil.which("lcov"), "lcov not installed")
    def test_report_from_profraw_only_run(self):
        """A run with no .gcda files still reports the ARM32 apps."""
        from helper.coverage_report import generate_coverage_report  # noqa: E402 isort:skip
        self._write("out/debug/profraw/lit-icd-1-0.profraw", b"raw")
        self._write("out/arm-silabs-thread/chip-silabs-lit-icd-app",
                    b"ELF __llvm_covmap")
        # setUp left a stale lcov_raw.info; it must not leak into the report.
        json_path, _ = generate_coverage_report(
            self.out_dir, self.output_dir, self.chip_root, skip_genhtml=True)
        metrics = json.loads(Path(json_path).read_text())
        self.assertEqual(metrics["overall"]["total_files"], 1)
        info = (self.output_dir / "lcov.info").read_text()
        self.assertIn("SF:/arm/silabs/AppTask.cpp", info)
        self.assertNotIn("/x86/only.cpp", info)


def _write_fake_lcov(bin_dir: Path, version_line: str) -> None:
    """Writes an `lcov` executable that only answers --version."""
    script = bin_dir / "lcov"
    script.write_text(f"#!/bin/sh\necho '{version_line}'\n")
    script.chmod(0o755)


# Shell snippet that exits like lcov/genhtml 2.0 (chip-build-cirque CI image)
# when --ignore-errors names 'range', which that version does not know.
_REJECT_RANGE_SH = (
    'prev=""\n'
    'for a in "$@"; do\n'
    '  if [ "$prev" = "--ignore-errors" ]; then\n'
    '    case ",$a," in *,range,*)\n'
    "      echo \"$(basename \"$0\"): ERROR: unknown argument for"
    " --ignore-errors: 'range'\" >&2\n"
    '      exit 255;;\n'
    '    esac\n'
    '  fi\n'
    '  prev="$a"\n'
    'done\n'
)


class TestRunWithSupportedIgnoreErrors(unittest.TestCase):
    """Verifies rejected --ignore-errors categories are dropped and retried."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)
        self.calls = self.root / "calls.txt"

    def tearDown(self):
        self._tmp.cleanup()

    def _tool(self, body: str) -> str:
        tool = self.root / "genhtml"
        tool.write_text(
            "#!/bin/sh\n"
            f'echo "$@" >> {self.calls}\n' + body)
        tool.chmod(0o755)
        return str(tool)

    def test_drops_category_rejected_by_lcov_2_0(self):
        from helper.coverage_report import run_with_supported_ignore_errors  # noqa: E402 isort:skip
        tool = self._tool(_REJECT_RANGE_SH + "exit 0\n")
        res = run_with_supported_ignore_errors(
            [tool, "lcov.info"], ["inconsistent", "range", "source"])
        self.assertEqual(res.returncode, 0)
        calls = self.calls.read_text().splitlines()
        self.assertEqual(len(calls), 2)
        self.assertIn("--ignore-errors inconsistent,range,source", calls[0])
        self.assertEqual(
            calls[1], "lcov.info --ignore-errors inconsistent,source")

    def test_other_failures_are_not_retried(self):
        from helper.coverage_report import run_with_supported_ignore_errors  # noqa: E402 isort:skip
        tool = self._tool(
            "echo 'genhtml: ERROR: no valid records' >&2\nexit 1\n")
        with self.assertRaises(subprocess.CalledProcessError):
            run_with_supported_ignore_errors([tool, "lcov.info"], ["range"])
        res = run_with_supported_ignore_errors(
            [tool, "lcov.info"], ["range"], check=False)
        self.assertEqual(res.returncode, 1)
        self.assertEqual(len(self.calls.read_text().splitlines()), 2)

    def test_run_genhtml_includes_mismatch_in_ignore_errors(self):
        from helper.coverage_report import _run_genhtml  # noqa: E402 isort:skip
        html_dir = self.root / "html"
        html_dir.mkdir()
        (html_dir / "index.html").write_text("<html></html>")
        self._tool("exit 0\n")
        saved_path = os.environ["PATH"]
        os.environ["PATH"] = f"{self.root}{os.pathsep}{saved_path}"
        try:
            _run_genhtml(self.root / "lcov.info", html_dir, [], timeout=60)
        finally:
            os.environ["PATH"] = saved_path
        calls = self.calls.read_text().splitlines()
        self.assertEqual(len(calls), 1)
        self.assertIn("mismatch", calls[0])


class TestLcovParallelDetection(unittest.TestCase):
    """Verifies lcov --parallel feature detection and overrides."""

    def setUp(self):
        self._saved_env = {k: os.environ.get(k) for k in ("PATH", "CIRQUE_COVERAGE_JOBS")}
        self._tmp = tempfile.TemporaryDirectory()
        self.bin_dir = Path(self._tmp.name)
        os.environ["PATH"] = f"{self.bin_dir}{os.pathsep}{self._saved_env['PATH'] or ''}"
        os.environ.pop("CIRQUE_COVERAGE_JOBS", None)

    def tearDown(self):
        for key, value in self._saved_env.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value
        self._tmp.cleanup()

    def test_lcov_1x_disables_parallel(self):
        from helper.coverage_report import detect_lcov_parallel_jobs  # noqa: E402 isort:skip
        _write_fake_lcov(self.bin_dir, "lcov: LCOV version 1.16")
        self.assertEqual(detect_lcov_parallel_jobs(), 0)

    def test_lcov_2x_enables_parallel_with_cpu_count(self):
        from helper.coverage_report import detect_lcov_parallel_jobs  # noqa: E402 isort:skip
        _write_fake_lcov(self.bin_dir, "lcov: LCOV version 2.0-1")
        expected = os.cpu_count() or 1
        self.assertEqual(detect_lcov_parallel_jobs(), expected if expected > 1 else 0)

    def test_override_jobs(self):
        from helper.coverage_report import detect_lcov_parallel_jobs  # noqa: E402 isort:skip
        _write_fake_lcov(self.bin_dir, "lcov: LCOV version 2.0-1")
        os.environ["CIRQUE_COVERAGE_JOBS"] = "4"
        self.assertEqual(detect_lcov_parallel_jobs(), 4)
        os.environ["CIRQUE_COVERAGE_JOBS"] = "1"
        self.assertEqual(detect_lcov_parallel_jobs(), 0)

    def test_override_ignored_on_lcov_1x(self):
        from helper.coverage_report import detect_lcov_parallel_jobs  # noqa: E402 isort:skip
        _write_fake_lcov(self.bin_dir, "lcov: LCOV version 1.14")
        os.environ["CIRQUE_COVERAGE_JOBS"] = "8"
        self.assertEqual(detect_lcov_parallel_jobs(), 0)


@unittest.skipUnless(shutil.which("lcov") and shutil.which("gcc") and shutil.which("gcov"),
                     "requires real lcov, gcc and gcov")
class TestGenerateCoverageReportRealLcov(unittest.TestCase):
    """Runs the real lcov pipeline on a tiny instrumented C program."""

    def test_real_capture_produces_tracefile(self):
        from helper.coverage_report import generate_coverage_report  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            build = root / "out"
            build.mkdir()
            src = root / "src" / "app" / "hello.c"
            src.parent.mkdir(parents=True)
            src.write_text("int f(int x) { if (x) return 1; return 0; }\n"
                           "int main(void) { return f(0); }\n")
            exe = build / "hello"
            subprocess.run(
                ["gcc", "--coverage", "-O0", "-o", str(exe), str(src)],
                cwd=build,
                check=True,
            )
            subprocess.run([str(exe)], cwd=build, check=False)
            with mock.patch.dict(os.environ, {"CIRQUE_GCOV_TOOL": "gcov"}):
                json_path, _ = generate_coverage_report(
                    build, root / "cov", root, skip_genhtml=True)
            metrics = json.loads(Path(json_path).read_text())
            self.assertGreaterEqual(metrics["overall"]["total_files"], 1)
            self.assertGreater(metrics["overall"]["lines_hit"], 0)
            self.assertTrue((root / "cov" / "lcov.info").exists())
            self.assertFalse((root / "cov" / "lcov_raw.info").exists())

    def test_cirque_skip_genhtml_env_var(self):
        from helper.coverage_report import generate_coverage_report  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            build = root / "out"
            build.mkdir()
            src = root / "src" / "app" / "hello.c"
            src.parent.mkdir(parents=True)
            src.write_text("int f(int x) { return x + 1; }\n"
                           "int main(void) { return f(1); }\n")
            exe = build / "hello"
            subprocess.run(
                ["gcc", "--coverage", "-O0", "-o", str(exe), str(src)],
                cwd=build,
                check=True,
            )
            subprocess.run([str(exe)], cwd=build, check=False)
            # Pre-seed a stale html/index.html to verify M40 stale output cleanup.
            stale_html = root / "cov" / "html" / "index.html"
            stale_html.parent.mkdir(parents=True)
            stale_html.write_text("<html>stale</html>")
            with mock.patch.dict(
                os.environ,
                {"CIRQUE_GCOV_TOOL": "gcov", "CIRQUE_SKIP_GENHTML": "1"},
            ):
                generate_coverage_report(
                    build, root / "cov", root, skip_genhtml=False)
            self.assertFalse((root / "cov" / "html").exists())
            self.assertFalse((root / "cov" / "lcov_raw.info").exists())

    @unittest.skipUnless(shutil.which("genhtml"), "requires genhtml")
    def test_genhtml_produces_index_html_with_out_of_range_llvm_line(self):
        """Regression test: llvm-cov DA:(N+1) on an N-line header must not
        abort genhtml before writing html/index.html."""
        self._assert_genhtml_writes_index_html()

    @unittest.skipUnless(shutil.which("genhtml"), "requires genhtml")
    def test_genhtml_writes_index_html_when_lcov_rejects_range(self):
        """Regression test: the CI image ships lcov 2.0, whose genhtml exits
        255 on '--ignore-errors range'; html/index.html must still be written.
        """
        real_genhtml = shutil.which("genhtml")
        with tempfile.TemporaryDirectory() as bin_tmp:
            wrapper = Path(bin_tmp) / "genhtml"
            wrapper.write_text(
                "#!/bin/sh\n" + _REJECT_RANGE_SH
                + f'exec {real_genhtml} "$@"\n')
            wrapper.chmod(0o755)
            saved_path = os.environ["PATH"]
            os.environ["PATH"] = f"{bin_tmp}{os.pathsep}{saved_path}"
            try:
                self._assert_genhtml_writes_index_html()
            finally:
                os.environ["PATH"] = saved_path

    def _assert_genhtml_writes_index_html(self):
        from helper.coverage_report import generate_coverage_report  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            out_dir = root / "out" / "debug"
            (out_dir / "profraw").mkdir(parents=True)
            (out_dir / "profraw" / "lit-icd-1.profraw").write_bytes(b"raw")
            bin_path = root / "out/arm-silabs-thread/chip-silabs-lit-icd-app"
            bin_path.parent.mkdir(parents=True)
            bin_path.write_bytes(b"ELF __llvm_covmap")
            hdr = root / "src/protocols/interaction_model/StatusCodeList.h"
            hdr.parent.mkdir(parents=True)
            hdr.write_text("// line 1\n// line 2\n")

            llvm_bin = root / ".environment/cipd/packages/pigweed/bin"
            llvm_bin.mkdir(parents=True)
            (llvm_bin / "llvm-profdata").write_text(
                '#!/bin/sh\nwhile [ "$1" != "-o" ]; do shift; done; '
                'echo merged > "$2"\n'
            )
            # Emit DA:3 on a 2-line file (reproducing StatusCodeList.h DA:85).
            (llvm_bin / "llvm-cov").write_text(
                "#!/bin/sh\n"
                f'printf "SF:{hdr}\\nDA:1,1\\nDA:2,1\\nDA:3,1\\n'
                'LF:3\\nLH:3\\nend_of_record\\n"\n'
            )
            for tool in ("llvm-profdata", "llvm-cov"):
                (llvm_bin / tool).chmod(0o755)

            cov_dir = root / "cov"
            with mock.patch.dict(os.environ, {"CIRQUE_SKIP_GENHTML": "0"}):
                generate_coverage_report(out_dir, cov_dir, root, skip_genhtml=False)
            self.assertTrue(
                (cov_dir / "html" / "index.html").is_file(),
                "Expected html/index.html to be generated by genhtml",
            )


def _build_minimal_class(
    class_name: str,
    source_file: str,
    method_name: str,
    method_desc: str,
    bytecode: bytes,
    line_table: list[tuple[int, int]],
) -> bytes:
    """Builds a minimal valid JVM .class file for jacoco_to_lcov unit tests."""
    # Constant pool (1-indexed):
    # 1: Utf8 class_name
    # 2: Class -> 1
    # 3: Utf8 "java/lang/Object"
    # 4: Class -> 3
    # 5: Utf8 method_name
    # 6: Utf8 method_desc
    # 7: Utf8 "Code"
    # 8: Utf8 "LineNumberTable"
    # 9: Utf8 "SourceFile"
    # 10: Utf8 source_file
    def cp_utf8(s: str) -> bytes:
        b = s.encode("utf-8")
        return b"\x01" + struct.pack(">H", len(b)) + b

    cp_entries = [
        cp_utf8(class_name),
        b"\x07" + struct.pack(">H", 1),
        cp_utf8("java/lang/Object"),
        b"\x07" + struct.pack(">H", 3),
        cp_utf8(method_name),
        cp_utf8(method_desc),
        cp_utf8("Code"),
        cp_utf8("LineNumberTable"),
        cp_utf8("SourceFile"),
        cp_utf8(source_file),
    ]
    lnt_body = struct.pack(">H", len(line_table)) + b"".join(
        struct.pack(">HH", pc, ln) for pc, ln in line_table
    )
    lnt_attr = struct.pack(">HI", 8, len(lnt_body)) + lnt_body
    code_body = (
        struct.pack(">HHI", 4, 4, len(bytecode))
        + bytecode
        + struct.pack(">HH", 0, 1)
        + lnt_attr
    )
    code_attr = struct.pack(">HI", 7, len(code_body)) + code_body
    method_info = struct.pack(">HHHH", 0x0001, 5, 6, 1) + code_attr
    sf_attr = struct.pack(">HIH", 9, 2, 10)
    return (
        struct.pack(">IHHH", 0xCAFEBABE, 0, 55, len(cp_entries) + 1)
        + b"".join(cp_entries)
        + struct.pack(">HHHH", 0x0021, 2, 4, 0)
        + struct.pack(">H", 0)
        + struct.pack(">H", 1)
        + method_info
        + struct.pack(">H", 1)
        + sf_attr
    )


def _encode_ec_block(class_name: str, probes: list[bool]) -> bytes:
    name_b = class_name.encode("utf-8")
    n = len(probes)
    varint = bytearray()
    val = n
    while True:
        byte = val & 0x7F
        val >>= 7
        if val:
            varint.append(byte | 0x80)
        else:
            varint.append(byte)
            break
    probe_bytes = bytearray((n + 7) // 8)
    for i, hit in enumerate(probes):
        if hit:
            probe_bytes[i // 8] |= 1 << (i % 8)
    return (
        b"\x11"
        + struct.pack(">qH", 12345, len(name_b))
        + name_b
        + bytes(varint)
        + bytes(probe_bytes)
    )


class TestJacocoToLcov(unittest.TestCase):
    """Tests JaCoCo .ec and .class parsing in helper/jacoco_to_lcov.py."""

    def test_sipush_probe_id_ge_128(self):
        from helper.jacoco_to_lcov import parse_class_coverage  # noqa: E402 isort:skip
        # Probe 0x0103 (259): low byte 0x03 would collide with iconst_0 if misread.
        # Sequence: sipush 0x0103 (0x11 0x01 0x03), iconst_1 (0x04), bastore (0x54), return (0xb1)
        bytecode = bytes([0x11, 0x01, 0x03, 0x04, 0x54, 0xB1])
        class_bytes = _build_minimal_class(
            "com/example/BigClass",
            "BigClass.java",
            "run",
            "()V",
            bytecode,
            [(0, 42)],
        )
        probes = [False] * 300
        probes[259] = True
        source_file, line_hits, method_hits = parse_class_coverage(class_bytes, probes)
        self.assertEqual(source_file, "BigClass.java")
        self.assertEqual(line_hits, {42: 1})
        self.assertEqual(method_hits, {"BigClass::run()V": (42, 1)})

        # Verify probe 0 being True does NOT falsely credit probe 259.
        probes_zero_only = [False] * 300
        probes_zero_only[0] = True
        _, line_hits_zero, method_hits_zero = parse_class_coverage(
            class_bytes, probes_zero_only
        )
        self.assertEqual(line_hits_zero[42], 1)  # fallback for any(probes) with 0 matched
        self.assertEqual(method_hits_zero["BigClass::run()V"], (42, 0))

    def test_zero_hit_class_emitted_when_absent_from_ec(self):
        from helper.jacoco_to_lcov import process_ec  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            ec_dir = root / "ec"
            cls_dir = root / "classes" / "com" / "example"
            src_dir = root / "src"
            (src_dir / "com" / "example").mkdir(parents=True)
            ec_dir.mkdir(parents=True)
            cls_dir.mkdir(parents=True)

            # Empty valid .ec file (no classes executed)
            (ec_dir / "empty.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")
            (src_dir / "com" / "example" / "Unused.java").write_text(
                "package com.example;\nclass Unused {}\n"
            )
            bytecode = bytes([0xB1])
            (cls_dir / "Unused.class").write_bytes(
                _build_minimal_class(
                    "com/example/Unused",
                    "Unused.java",
                    "unusedMethod",
                    "()V",
                    bytecode,
                    [(0, 10), (1, 11)],
                )
            )
            out_info = root / "jacoco.info"
            process_ec([str(ec_dir)], [str(root / "classes")], [str(src_dir)], str(out_info), str(root))
            content = out_info.read_text()
            self.assertIn("Unused.java", content)
            self.assertIn("DA:10,0\n", content)
            self.assertIn("DA:11,0\n", content)
            self.assertIn("LF:2\nLH:0\n", content)
            self.assertIn("FNF:1\nFNH:0\n", content)

    def test_truncated_ec_preserves_prior_blocks_without_crashing(self):
        from helper.jacoco_to_lcov import read_ec  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            ec_path = Path(tmpdir) / "truncated.ec"
            valid_block = _encode_ec_block("com/example/Good", [True, False, True])
            # Second block truncated right after class name length (no UTF payload)
            truncated_second = b"\x11" + struct.pack(">qH", 99, 50) + b"com/ex"
            ec_path.write_bytes(b"\x01\xc0\xc0\x10\x07" + valid_block + truncated_second)
            classes = read_ec(str(ec_path))
            self.assertIn("com/example/Good", classes)
            self.assertEqual(classes["com/example/Good"], [True, False, True])


if __name__ == "__main__":
    unittest.main()
