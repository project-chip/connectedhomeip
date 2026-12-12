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
import shlex
import shutil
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
    append_jacoco_ec_coverage,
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
        # Pass unnormalized and relative paths directly to compute_metrics.
        chip_root = Path("/home/user/connectedhomeip")
        unnormalized_stats = {
            "/home/user/connectedhomeip/scripts/tests/../../"
            "src/app/Server.cpp": {
                "lines_found": 10,
                "lines_hit": 5,
                "functions_found": 2,
                "functions_hit": 1,
            },
            "src/transport/Session.cpp": {
                "lines_found": 8,
                "lines_hit": 4,
                "functions_found": 1,
                "functions_hit": 1,
            },
            # Sibling prefix must not be stripped by chip_root without trailing sep.
            "/home/user/connectedhomeip2/other/File.cpp": {
                "lines_found": 4,
                "lines_hit": 2,
                "functions_found": 1,
                "functions_hit": 0,
            },
        }
        metrics = compute_metrics(unnormalized_stats, chip_root=chip_root)
        self.assertEqual(metrics["overall"]["total_files"], 3)
        self.assertEqual(metrics["subsystems"]["src/app"]["file_count"], 1)
        self.assertEqual(metrics["subsystems"]["src/app"]["lines_found"], 10)
        self.assertEqual(
            metrics["subsystems"]["src/transport"]["file_count"], 1
        )
        self.assertEqual(
            metrics["subsystems"]["src/transport"]["lines_found"], 8
        )

    def test_examples_nested_src_attribution(self):
        chip_root = Path("/home/user/connectedhomeip")
        stats = {
            "/home/user/connectedhomeip/examples/android/CHIPTool/app/src/app/Main.java": {
                "lines_found": 10,
                "lines_hit": 7,
                "functions_found": 2,
                "functions_hit": 1,
            },
            "/home/user/connectedhomeip/examples/tv-app/android/App/src/transport/Tv.kt": {
                "lines_found": 6,
                "lines_hit": 3,
                "functions_found": 1,
                "functions_hit": 1,
            },
        }
        metrics = compute_metrics(stats, chip_root=chip_root)
        self.assertEqual(metrics["subsystems"]["examples/android"]["file_count"], 1)
        self.assertEqual(
            metrics["subsystems"]["examples/tv-app/android"]["file_count"], 1
        )
        self.assertEqual(metrics["subsystems"]["src/app"]["file_count"], 0)
        self.assertEqual(metrics["subsystems"]["src/transport"]["file_count"], 0)

    def test_zero_instrumented_files_warning(self):
        from helper.coverage_report import _write_coverage_summaries  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            out = Path(tmpdir)
            empty_info = out / "lcov.info"
            empty_info.write_text("")
            with self.assertLogs("helper.coverage_report", level="WARNING") as cm:
                json_path, md_path = _write_coverage_summaries(
                    empty_info, out, Path("/home/user/connectedhomeip"), "unit-test"
                )
            self.assertTrue(
                any("0 instrumented files" in msg for msg in cm.output),
                f"Expected 0 instrumented files warning, got: {cm.output}",
            )
            metrics = json.loads(Path(json_path).read_text())
            self.assertEqual(metrics["overall"]["total_files"], 0)
            self.assertTrue(Path(md_path).is_file())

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

    def test_canonicalize_lcov_symlinks_preserves_backslashes_in_chip_root(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            chip_root = Path(tmpdir) / r"repo\1\g<0>"
            chip_root.mkdir()
            raw_info = Path(tmpdir) / "lcov_raw.info"
            raw_info.write_text(
                "TN:\n"
                "SF:/__w/myfork/myfork/src/app/Server.cpp\n"
                "DA:1,1\n"
                "end_of_record\n"
            )
            canonicalize_lcov_symlinks(raw_info, chip_root)
            normalized = raw_info.read_text()
            resolved = chip_root.resolve()
            self.assertIn(f"SF:{resolved}/src/app/Server.cpp\n", normalized)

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
        from helper.coverage_report import _build_arg_parser  # noqa: E402 isort:skip
        args = _build_arg_parser().parse_args(["--output-dir", "/tmp/cov_out"])
        self.assertTrue((args.chip_root / "src").is_dir())
        self.assertTrue((args.chip_root / "examples").is_dir())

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

    def test_sanitize_lcov_fn_and_brda_preserves_lf_lh_and_updates_brf_brh(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            src_file = Path(tmpdir) / "Branchy.cpp"
            src_file.write_text("line1\nline2\nline3\n")
            raw_info = Path(tmpdir) / "lcov_raw.info"
            raw_info.write_text(
                "TN:\n"
                f"SF:{src_file}\n"
                "FN:1,keepFn\n"
                "FN:9,eofFn\n"
                "FNDA:1,keepFn\n"
                "FNDA:1,eofFn\n"
                "FNF:2\n"
                "FNH:2\n"
                "BRDA:2,0,0,3\n"
                "BRDA:2,0,1,0\n"
                "BRDA:5,0,0,1\n"
                "BRF:3\n"
                "BRH:2\n"
                "LF:3\n"
                "LH:2\n"
                "end_of_record\n"
            )
            removed = sanitize_lcov_out_of_range_lines(raw_info)
            self.assertEqual(removed, 3)  # FN:9, FNDA:eofFn, BRDA:5
            sanitized = raw_info.read_text()
            # Removing FN/BRDA must NOT zero LF/LH when no DA was removed.
            self.assertIn("LF:3\n", sanitized)
            self.assertIn("LH:2\n", sanitized)
            self.assertIn("FNF:1\n", sanitized)
            self.assertIn("FNH:1\n", sanitized)
            self.assertIn("BRF:2\n", sanitized)
            self.assertIn("BRH:1\n", sanitized)
            self.assertNotIn("BRDA:5,", sanitized)

    @unittest.skipUnless(shutil.which("lcov"), "lcov not installed")
    def test_merge_coverage_tracefiles_pre_merge_canonicalization_and_sanitization(self):
        from helper.coverage_report import merge_coverage_tracefiles  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            chip_root = root / "connectedhomeip"
            src = chip_root / "src" / "app" / "CommandSender.cpp"
            src.parent.mkdir(parents=True)
            src.write_text("line1\nline2\nline3\n")
            shard_a = root / "shard_a.info"
            shard_b = root / "shard_b.info"
            shard_a_orig = (
                "TN:\n"
                "SF:/__w/connectedhomeip/connectedhomeip/src/app/CommandSender.cpp\n"
                "DA:1,1\n"
                "DA:2,0\n"
                "DA:99,1\n"
                "LF:3\n"
                "LH:2\n"
                "end_of_record\n"
            )
            shard_a.write_text(shard_a_orig)
            shard_b.write_text(
                "TN:\n"
                f"SF:{src}\n"
                "DA:1,0\n"
                "DA:2,2\n"
                "LF:2\n"
                "LH:1\n"
                "end_of_record\n"
            )
            json_path, _ = merge_coverage_tracefiles(
                [shard_a, shard_b], root / "merged", chip_root, skip_genhtml=True
            )
            metrics = json.loads(Path(json_path).read_text())
            self.assertEqual(metrics["overall"]["total_files"], 1)
            self.assertEqual(metrics["overall"]["lines_found"], 2)
            self.assertEqual(metrics["overall"]["lines_hit"], 2)
            # Caller's input shard must not be mutated in place.
            self.assertEqual(shard_a.read_text(), shard_a_orig)
            merged_text = (root / "merged" / "lcov.info").read_text()
            self.assertNotIn("DA:99,", merged_text)
            self.assertNotIn("/__w/", merged_text)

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
    """Verifies Android JNI .profraw files are merged into the lcov tracefile."""

    def setUp(self):
        self._env_patcher = mock.patch.dict(os.environ, {}, clear=False)
        self._env_patcher.start()
        os.environ.pop("ANDROID_NDK_ROOT", None)
        os.environ.pop("ANDROID_NDK_HOME", None)
        self._glob_patcher = mock.patch("helper.coverage_report.glob.glob", return_value=[])
        self._glob_patcher.start()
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
            'printf "SF:/android/jni/AppTask.cpp\\nDA:1,1\\n'
            'end_of_record\\n"\n')
        for tool in ("llvm-profdata", "llvm-cov"):
            (bin_dir / tool).chmod(0o755)

    def tearDown(self):
        self._glob_patcher.stop()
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
        self._write("out/android-x64-chip-tool-coverage/lib/jni/x86_64/libCHIPController.so",
                    b"ELF __llvm_covmap")
        self.assertFalse(self._append())
        self.assertEqual(self.raw_info.read_text(),
                         "SF:/x86/only.cpp\nend_of_record\n")

    def test_profraw_without_instrumented_binary_is_skipped(self):
        self._write("out/debug/profraw/chiptool-1-0.profraw", b"raw")
        self._write("out/android-x64-chip-tool-coverage/lib/jni/x86_64/libCHIPController.so", b"ELF")
        self.assertFalse(self._append())
        self.assertFalse(self.cov_args.exists())

    def test_profraw_is_exported_for_instrumented_binaries_only(self):
        self._write("out/debug/profraw/chiptool-1-0.profraw", b"raw")
        chiptool_jni = self._write(
            "out/android-x64-chip-tool-coverage/lib/jni/x86_64/libCHIPController.so",
            b"ELF __llvm_covmap")
        lighting = self._write("out/android-x64-tv-server-coverage/lib/jni/x86_64/libTvApp.so",
                               b"ELF")
        self.assertTrue(self._append())
        info = self.raw_info.read_text()
        self.assertIn("SF:/x86/only.cpp\n", info)
        self.assertIn("SF:/android/jni/AppTask.cpp\n", info)
        args = self.cov_args.read_text()
        self.assertIn(f"-object {chiptool_jni}", args)
        self.assertNotIn(str(lighting), args)

    def test_each_android_jni_library_is_exported(self):
        self._write("out/debug/profraw/3dc12c79-coverage_4521.profraw", b"raw")
        chiptool_jni = self._write(
            "out/android-x64-chip-tool-coverage/lib/jni/x86_64/libCHIPController.so",
            b"ELF __llvm_covmap")
        android_jni = self._write(
            "out/android-x64-tv-casting-app-coverage/lib/jni/x86_64/libTvCastingApp.so",
            b"ELF __llvm_covmap")
        with mock.patch("helper.coverage_report.glob.glob", return_value=[]):
            self.assertTrue(self._append())
        lines = self.cov_args.read_text().splitlines()
        self.assertEqual(len(lines), 2)
        self.assertTrue(any(f"-object {chiptool_jni}" in line for line in lines))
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
        self._write("out/debug/profraw/chiptool-1-0.profraw", b"raw")
        self._write(
            "out/android-x64-chip-tool-coverage/lib/jni/x86_64/libCHIPController.so",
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

    def test_host_llvm_fallback_logs_warning_for_android(self):
        from helper.coverage_report import _find_llvm_tool  # noqa: E402 isort:skip
        # Also verify an executable directory is not mistaken for a tool file.
        fake_ndk = Path(self._tmp.name) / "fake_ndk"
        fake_dir = fake_ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-cov"
        fake_dir.mkdir(parents=True)
        with (
            mock.patch.dict(os.environ, {"ANDROID_NDK_ROOT": str(fake_ndk)}),
            mock.patch("helper.coverage_report.glob.glob", return_value=[]),
            self.assertLogs("helper.coverage_report", level="WARNING") as cm,
        ):
            found = _find_llvm_tool("llvm-cov", self.chip_root)
        self.assertIsNotNone(found)
        self.assertTrue(found.is_file())
        self.assertTrue(
            any("falling back to host LLVM" in msg for msg in cm.output),
            f"Expected host-LLVM fallback warning, got: {cm.output}",
        )

    def test_partial_profraw_failure_logs_stderr_and_enforces_deadline(self):
        good = self._write("out/debug/profraw/good.profraw", b"GOOD")
        bad = self._write("out/debug/profraw/bad.profraw", b"BAD")
        self._write(
            "out/android-x64-chip-tool-coverage/lib/jni/x86_64/libCHIPController.so",
            b"ELF __llvm_covmap",
        )
        bin_dir = self.chip_root / ".environment/cipd/packages/pigweed/bin"
        (bin_dir / "llvm-profdata").write_text(
            "#!/bin/sh\n"
            'for a in "$@"; do\n'
            '  case "$a" in *bad.profraw) echo "corrupt profile header" >&2; exit 2;; esac\n'
            "done\n"
            'while [ "$1" != "-o" ]; do shift; done\n'
            'echo merged > "$2"\n'
        )
        (bin_dir / "llvm-profdata").chmod(0o755)

        per_file_timeouts = []
        real_run = subprocess.run

        def _spy_run(*args, **kwargs):
            per_file_timeouts.append(kwargs.get("timeout"))
            return real_run(*args, **kwargs)

        with (
            mock.patch("helper.coverage_report.subprocess.run", side_effect=_spy_run),
            self.assertLogs("helper.coverage_report", level="WARNING") as cm,
        ):
            ok = append_llvm_profraw_coverage(
                self.out_dir, self.output_dir, self.chip_root, self.raw_info, timeout=30
            )
        self.assertTrue(ok)
        self.assertTrue(
            any("bad.profraw" in msg and "returncode=2" in msg and "corrupt profile header" in msg for msg in cm.output),
            f"Expected rejected profraw warning with returncode & stderr, got: {cm.output}",
        )
        # Shared deadline ensures fallback timeouts are <= 30 (decreasing), never > 30.
        self.assertTrue(all(t is not None and t <= 30 for t in per_file_timeouts))
        self.assertTrue(good.exists() and bad.exists())

    @unittest.skipUnless(shutil.which("lcov"), "lcov not installed")
    def test_report_from_profraw_only_run(self):
        """A run with no .gcda files still reports the Android JNI libraries."""
        from helper.coverage_report import generate_coverage_report  # noqa: E402 isort:skip
        self._write("out/debug/profraw/chiptool-1-0.profraw", b"raw")
        self._write("out/android-x64-chip-tool-coverage/lib/jni/x86_64/libCHIPController.so",
                    b"ELF __llvm_covmap")
        # setUp left a stale lcov_raw.info; it must not leak into the report.
        json_path, _ = generate_coverage_report(
            self.out_dir, self.output_dir, self.chip_root, skip_genhtml=True)
        metrics = json.loads(Path(json_path).read_text())
        self.assertEqual(metrics["overall"]["total_files"], 1)
        info = (self.output_dir / "lcov.info").read_text()
        self.assertIn("SF:/android/jni/AppTask.cpp", info)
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

    def test_run_genhtml_escapes_hash_and_cleans_html_dir_before_retry(self):
        from helper.coverage_report import _run_genhtml  # noqa: E402 isort:skip
        chip_root = self.root / "ws#1$a@b&c" / "connectedhomeip"
        chip_root.mkdir(parents=True)
        html_dir = self.root / "html"
        html_dir.mkdir()
        stale_marker = html_dir / "partial.tmp"
        # First call (with --parallel) writes partial.tmp and fails;
        # second call (without --parallel) verifies partial.tmp was cleaned and writes index.html.
        self._tool(
            'case " $* " in *" --parallel "*)\n'
            f'  touch "{stale_marker}"\n'
            "  echo 'parallel crash' >&2\n"
            "  exit 1;;\n"
            "esac\n"
            f'if [ -e "{stale_marker}" ]; then echo "stale not cleaned" >&2; exit 2; fi\n'
            f'mkdir -p "{html_dir}" && echo "<html>ok</html>" > "{html_dir}/index.html"\n'
            "exit 0\n"
        )
        saved_path = os.environ["PATH"]
        os.environ["PATH"] = f"{self.root}{os.pathsep}{saved_path}"
        try:
            _run_genhtml(
                self.root / "lcov.info",
                html_dir,
                ["--parallel", "4"],
                timeout=60,
                chip_root=chip_root,
            )
        finally:
            os.environ["PATH"] = saved_path
        self.assertTrue((html_dir / "index.html").is_file())
        self.assertFalse(stale_marker.exists())
        calls = self.calls.read_text().splitlines()
        self.assertEqual(len(calls), 2)
        self.assertIn(r"ws\#1\$a\@b&c", calls[0])

    def test_run_genhtml_uses_fork_agnostic_ci_prefix_and_github_workspace(self):
        from helper.coverage_report import _run_genhtml  # noqa: E402 isort:skip
        chip_root = self.root / "local_checkout"
        chip_root.mkdir(parents=True)
        html_dir = self.root / "html"
        html_dir.mkdir()
        (html_dir / "index.html").write_text("<html></html>")
        self._tool("exit 0\n")
        saved_path = os.environ["PATH"]
        os.environ["PATH"] = f"{self.root}{os.pathsep}{saved_path}"
        try:
            with mock.patch.dict(
                os.environ, {"GITHUB_WORKSPACE": "/custom/ci/fork_repo"}, clear=False
            ):
                _run_genhtml(
                    self.root / "lcov.info",
                    html_dir,
                    [],
                    timeout=60,
                    chip_root=chip_root,
                )
        finally:
            os.environ["PATH"] = saved_path
        calls = self.calls.read_text().splitlines()
        self.assertEqual(len(calls), 1)
        self.assertIn("/__w/[^/]+/[^/]+|/home/runner/work/[^/]+/[^/]+", calls[0])
        self.assertIn("/custom/ci/fork_repo", calls[0])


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
            with (
                mock.patch.dict(
                    os.environ,
                    {"CIRQUE_GCOV_TOOL": "gcov", "CIRQUE_SKIP_GENHTML": "1"},
                ),
                mock.patch("helper.coverage_report._run_genhtml") as mock_genhtml,
            ):
                json_path, md_path = generate_coverage_report(
                    build, root / "cov", root, skip_genhtml=False
                )
            mock_genhtml.assert_not_called()
            self.assertFalse((root / "cov" / "html").exists())
            self.assertFalse((root / "cov" / "lcov_raw.info").exists())
            self.assertTrue((root / "cov" / "lcov.info").is_file())
            self.assertTrue(Path(json_path).is_file())
            self.assertTrue(Path(md_path).is_file())
            metrics = json.loads(Path(json_path).read_text())
            self.assertGreaterEqual(metrics["overall"]["total_files"], 1)

    def test_third_party_checkout_root_preserves_repo_sources_real_lcov(self):
        from helper.coverage_report import generate_coverage_report  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "third_party" / "connectedhomeip"
            build = root / "out"
            build.mkdir(parents=True)
            app_src = root / "src" / "app" / "hello.c"
            app_src.parent.mkdir(parents=True)
            app_src.write_text(
                "extern int ext_fn(int x);\n"
                "int main(void) { return ext_fn(1); }\n"
            )
            tp_src = root / "third_party" / "ext" / "ext.c"
            tp_src.parent.mkdir(parents=True)
            tp_src.write_text("int ext_fn(int x) { return x - 1; }\n")
            exe = build / "hello"
            subprocess.run(
                ["gcc", "--coverage", "-O0", "-o", str(exe), str(app_src), str(tp_src)],
                cwd=build,
                check=True,
            )
            subprocess.run([str(exe)], cwd=build, check=False)
            with mock.patch.dict(os.environ, {"CIRQUE_GCOV_TOOL": "gcov"}):
                json_path, _ = generate_coverage_report(
                    build, root / "cov", root, skip_genhtml=True
                )
            info = (root / "cov" / "lcov.info").read_text()
            self.assertIn("src/app/hello.c", info)
            self.assertNotIn("third_party/ext/ext.c", info)
            metrics = json.loads(Path(json_path).read_text())
            self.assertEqual(metrics["overall"]["total_files"], 1)

    def test_lcov_remove_failure_does_not_copy_raw_info(self):
        from helper.coverage_report import generate_coverage_report  # noqa: E402 isort:skip
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            build = root / "out"
            build.mkdir()
            src = root / "src" / "app" / "hello.c"
            src.parent.mkdir(parents=True)
            src.write_text("int main(void) { return 0; }\n")
            exe = build / "hello"
            subprocess.run(
                ["gcc", "--coverage", "-O0", "-o", str(exe), str(src)],
                cwd=build,
                check=True,
            )
            subprocess.run([str(exe)], cwd=build, check=False)

            from helper import coverage_report as cr  # noqa: E402 isort:skip
            real_run = cr.run_with_supported_ignore_errors

            def _fail_remove(base_cmd, ignore_errors, check=True, timeout=None):
                if "--remove" in base_cmd:
                    raise subprocess.CalledProcessError(
                        1, base_cmd, output="", stderr="simulated remove failure"
                    )
                return real_run(base_cmd, ignore_errors, check=check, timeout=timeout)

            with (
                mock.patch.dict(os.environ, {"CIRQUE_GCOV_TOOL": "gcov"}),
                mock.patch.object(cr, "run_with_supported_ignore_errors", side_effect=_fail_remove),
                self.assertRaises(RuntimeError),
            ):
                generate_coverage_report(build, root / "cov", root, skip_genhtml=True)
            self.assertFalse((root / "cov" / "lcov.info").exists())

    def test_coverage_capture_timeout_strictly_below_outer_budget(self):
        from helper.coverage_report import coverage_capture_timeout  # noqa: E402 isort:skip
        clean_env = {k: v for k, v in os.environ.items() if k != "CIRQUE_COVERAGE_TIMEOUT"}
        with mock.patch.dict(os.environ, clean_env, clear=True):
            default_inner = coverage_capture_timeout()
            self.assertEqual(default_inner, 1740)
            self.assertLess(default_inner, 1800)

        for total, expected in ((1800, 1740), (900, 840), (121, 61), (120, 115), (60, 55), (10, 5)):
            with mock.patch.dict(os.environ, {"CIRQUE_COVERAGE_TIMEOUT": str(total)}):
                inner = coverage_capture_timeout()
                self.assertEqual(inner, expected)
                self.assertLess(inner, total)

        with mock.patch.dict(os.environ, {"CIRQUE_COVERAGE_TIMEOUT": "not-a-number"}):
            self.assertEqual(coverage_capture_timeout(), 1740)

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
            (out_dir / "profraw" / "chiptool-1.profraw").write_bytes(b"raw")
            bin_path = root / "out/android-x64-chip-tool-coverage/lib/jni/x86_64/libCHIPController.so"
            bin_path.parent.mkdir(parents=True)
            bin_path.write_bytes(b"ELF __llvm_covmap")
            hdr = root / "src/protocols/interaction_model/StatusCodeList.h"
            hdr.parent.mkdir(parents=True)
            hdr.write_text("// line 1\n// line 2\n")

            ndk_root = root / "fake_ndk"
            llvm_bin = ndk_root / "toolchains/llvm/prebuilt/linux-x86_64/bin"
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
            env_patch = {"CIRQUE_SKIP_GENHTML": "0", "ANDROID_NDK_ROOT": str(ndk_root)}
            with (
                mock.patch.dict(os.environ, env_patch),
                mock.patch("helper.coverage_report.glob.glob", return_value=[]),
            ):
                os.environ.pop("ANDROID_NDK_HOME", None)
                generate_coverage_report(out_dir, cov_dir, root, skip_genhtml=False)
            self.assertTrue(
                (cov_dir / "html" / "index.html").is_file(),
                "Expected html/index.html to be generated by genhtml",
            )


class TestJacocoToLcov(unittest.TestCase):
    """Tests per-module jacococli.jar execution and XML-to-LCOV conversion."""

    def test_find_java_binary_prefers_java_home_and_raises_when_missing(self):
        from helper.jacoco_to_lcov import find_java_binary  # noqa: E402 isort:skip

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            java_home = root / "jdk"
            java_bin = java_home / "bin" / "java"
            java_bin.parent.mkdir(parents=True)
            java_bin.write_text("#!/bin/sh\nexit 0\n")
            java_bin.chmod(0o755)

            path_java = root / "path_bin" / "java"
            path_java.parent.mkdir(parents=True)
            path_java.write_text("#!/bin/sh\nexit 0\n")
            path_java.chmod(0o755)

            with (
                mock.patch.dict(os.environ, {"JAVA_HOME": str(java_home)}),
                mock.patch("helper.jacoco_to_lcov.shutil.which", return_value=str(path_java)),
            ):
                self.assertEqual(find_java_binary(), str(java_bin))

            # Non-executable JAVA_HOME/bin/java falls back to PATH.
            java_bin.chmod(0o644)
            with (
                mock.patch.dict(os.environ, {"JAVA_HOME": str(java_home)}),
                mock.patch("helper.jacoco_to_lcov.shutil.which", return_value=str(path_java)),
            ):
                self.assertEqual(find_java_binary(), str(path_java))

            # Missing both JAVA_HOME and PATH java logs an error and raises RuntimeError.
            with (
                mock.patch.dict(os.environ, {"JAVA_HOME": str(root / "absent")}),
                mock.patch("helper.jacoco_to_lcov.shutil.which", return_value=None),
                self.assertLogs("helper.jacoco_to_lcov", level="ERROR") as log_cm,
                self.assertRaisesRegex(RuntimeError, "Java runtime not found"),
            ):
                find_java_binary()
            self.assertTrue(
                any("Java runtime not found" in entry for entry in log_cm.output),
                f"Expected missing java error log, got: {log_cm.output}",
            )

    def test_group_class_dirs_by_module_isolates_apps_and_pairs_java_kotlin(self):
        from helper.jacoco_to_lcov import group_class_dirs_by_module  # noqa: E402 isort:skip

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            chiptool_java = (
                root
                / "out"
                / "android-x64-chip-tool"
                / "app"
                / "intermediates"
                / "javac"
                / "debug"
                / "compileDebugJavaWithJavac"
                / "classes"
            )
            chiptool_kt = (
                root / "out" / "android-x64-chip-tool" / "app" / "tmp" / "kotlin-classes"
            )
            tv_platform = (
                root
                / "out"
                / "android-x64-tv-app"
                / "platform-app"
                / "intermediates"
                / "javac"
                / "debug"
                / "classes"
            )
            tv_content = (
                root
                / "out"
                / "android-x64-tv-app"
                / "content-app"
                / "intermediates"
                / "javac"
                / "debug"
                / "classes"
            )
            tv_casting = (
                root
                / "out"
                / "android-x64-tv-casting-app"
                / "app"
                / "intermediates"
                / "javac"
                / "debug"
                / "classes"
            )
            standalone = root / "standalone_classes"
            missing = root / "out" / "does-not-exist" / "classes"
            for d in (chiptool_java, chiptool_kt, tv_platform, tv_content, tv_casting, standalone):
                d.mkdir(parents=True)

            # Pass unsorted with a duplicate and a missing path.
            grouped = group_class_dirs_by_module([
                str(standalone),
                str(tv_casting),
                str(chiptool_kt),
                str(missing),
                str(tv_platform),
                str(chiptool_java),
                str(tv_content),
                str(chiptool_java),
            ])
            expected = [
                sorted([str(chiptool_java), str(chiptool_kt)]),
                [str(tv_content)],
                [str(tv_platform)],
                [str(tv_casting)],
                [str(standalone)],
            ]
            self.assertEqual(grouped, expected)

    def test_run_jacoco_cli_per_module_staging_exclusions_deadline_and_merge(self):
        from helper.jacoco_to_lcov import run_jacoco_cli  # noqa: E402 isort:skip

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            ec_file = root / "ec" / "run.ec"
            ec_file.parent.mkdir(parents=True)
            ec_file.write_bytes(b"\x01\xc0\xc0\x10\x07")
            cli_jar = root / "jacococli.jar"
            cli_jar.write_bytes(b"PK\x03\x04")
            src_dir = root / "src"
            shared_java = src_dir / "com" / "example" / "Shared.java"
            shared_java.parent.mkdir(parents=True)
            shared_java.write_text("class Shared {}\n")

            mod_a_java = root / "out" / "mod-a" / "intermediates" / "javac" / "classes"
            mod_a_kt = root / "out" / "mod-a" / "tmp" / "kotlin-classes"
            mod_b_java = root / "out" / "mod-b" / "intermediates" / "javac" / "classes"
            mod_empty = root / "out" / "mod-empty" / "intermediates" / "javac" / "classes"
            for d in (
                mod_a_java / "com" / "example",
                mod_a_kt / "com" / "example",
                mod_b_java / "com" / "example",
                mod_empty / "com" / "example",
            ):
                d.mkdir(parents=True)

            # Eligible and duplicate relative path (mod_a_java sorts before mod_a_kt).
            (mod_a_java / "com" / "example" / "Shared.class").write_bytes(b"FIRST")
            (mod_a_kt / "com" / "example" / "Shared.class").write_bytes(b"SECOND")
            (mod_a_kt / "com" / "example" / "ExtraKt.class").write_bytes(b"KT")
            # Excluded helpers, generated classes, and jar archives.
            for excluded in (
                "CoverageDumpHelper.class",
                "CoverageDumpHelper$1.class",
                "CoverageReceiver.class",
                "CoverageReceiver$Companion.class",
                "R.class",
                "R$id.class",
                "BuildConfig.class",
                "dependency.jar",
            ):
                (mod_a_java / "com" / "example" / excluded).write_bytes(b"SKIP")
            # Module containing only excluded files must be skipped cleanly.
            (mod_empty / "com" / "example" / "BuildConfig.class").write_bytes(b"SKIP")
            (mod_empty / "com" / "example" / "bundle.jar").write_bytes(b"SKIP")
            (mod_b_java / "com" / "example" / "Shared.class").write_bytes(b"MOD_B")

            xml_payloads = [
                '<?xml version="1.0" encoding="UTF-8"?>'
                '<report name="mod-a">'
                '<package name="com/example">'
                '<class name="com/example/Shared" sourcefilename="Shared.java">'
                '<method name="alpha" desc="()V" line="10">'
                '<counter type="METHOD" missed="0" covered="1"/>'
                '</method>'
                '<method name="beta" desc="(I)Z" line="20">'
                '<counter type="METHOD" missed="1" covered="0"/>'
                '</method>'
                '</class>'
                '<sourcefile name="Shared.java">'
                '<line nr="10" mi="0" ci="2" mb="0" cb="0"/>'
                '<line nr="20" mi="3" ci="0" mb="0" cb="0"/>'
                '</sourcefile>'
                '</package>'
                '</report>',
                '<?xml version="1.0" encoding="UTF-8"?>'
                '<report name="mod-b">'
                '<package name="com/example">'
                '<class name="com/example/Shared" sourcefilename="Shared.java">'
                '<method name="alpha" desc="()V" line="10">'
                '<counter type="METHOD" missed="1" covered="0"/>'
                '</method>'
                '<method name="beta" desc="(I)Z" line="20">'
                '<counter type="METHOD" missed="0" covered="1"/>'
                '</method>'
                '</class>'
                '<sourcefile name="Shared.java">'
                '<line nr="10" mi="0" ci="5" mb="0" cb="0"/>'
                '<line nr="20" mi="0" ci="1" mb="0" cb="0"/>'
                '</sourcefile>'
                '</package>'
                '</report>',
            ]
            staged_snapshots: list[dict[str, bytes]] = []
            seen_timeouts: list[float] = []

            def _fake_run(cmd, **kwargs):
                staged_root = Path(cmd[cmd.index("--classfiles") + 1])
                snapshot = {
                    str(p.relative_to(staged_root)): p.read_bytes()
                    for p in sorted(staged_root.rglob("*"))
                    if p.is_file()
                }
                staged_snapshots.append(snapshot)
                seen_timeouts.append(kwargs["timeout"])
                Path(cmd[cmd.index("--xml") + 1]).write_text(
                    xml_payloads[len(staged_snapshots) - 1]
                )
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            out_info = root / "jacoco.info"
            clock = iter([100.0, 102.0, 110.0])
            with (
                mock.patch("helper.jacoco_to_lcov.find_java_binary", return_value="/jdk/bin/java"),
                mock.patch("helper.jacoco_to_lcov.subprocess.run", side_effect=_fake_run),
                mock.patch("helper.jacoco_to_lcov.time.monotonic", side_effect=clock),
            ):
                ok = run_jacoco_cli(
                    str(cli_jar),
                    [str(ec_file)],
                    [str(mod_b_java), str(mod_a_kt), str(mod_empty), str(mod_a_java)],
                    [str(src_dir)],
                    str(out_info),
                    str(root),
                    timeout=30,
                )

            self.assertTrue(ok)
            self.assertEqual(len(staged_snapshots), 2)
            self.assertEqual(
                staged_snapshots[0],
                {
                    "com/example/ExtraKt.class": b"KT",
                    "com/example/Shared.class": b"FIRST",
                },
            )
            self.assertEqual(
                staged_snapshots[1],
                {"com/example/Shared.class": b"MOD_B"},
            )
            self.assertEqual(seen_timeouts, [28.0, 20.0])

            expected_lcov = (
                "TN:\n"
                f"SF:{shared_java.resolve()}\n"
                "FN:10,Shared.alpha()V\n"
                "FN:20,Shared.beta(I)Z\n"
                "FNDA:1,Shared.alpha()V\n"
                "FNDA:1,Shared.beta(I)Z\n"
                "FNF:2\n"
                "FNH:2\n"
                "DA:10,5\n"
                "DA:20,1\n"
                "LF:2\n"
                "LH:2\n"
                "end_of_record\n"
            )
            self.assertEqual(out_info.read_text(encoding="utf-8"), expected_lcov)

            # Shared deadline exhausted before second module fails closed without writing.
            expired_out = root / "expired.info"
            call_count = 0

            def _fake_run_once(cmd, **kwargs):
                nonlocal call_count
                call_count += 1
                Path(cmd[cmd.index("--xml") + 1]).write_text(xml_payloads[0])
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            expired_clock = iter([100.0, 105.0, 131.0])
            with (
                mock.patch("helper.jacoco_to_lcov.find_java_binary", return_value="/jdk/bin/java"),
                mock.patch("helper.jacoco_to_lcov.subprocess.run", side_effect=_fake_run_once),
                mock.patch("helper.jacoco_to_lcov.time.monotonic", side_effect=expired_clock),
                self.assertLogs("helper.jacoco_to_lcov", level="ERROR"),
                self.assertRaisesRegex(RuntimeError, "timed out"),
            ):
                run_jacoco_cli(
                    str(cli_jar),
                    [str(ec_file)],
                    [str(mod_a_java), str(mod_b_java)],
                    [str(src_dir)],
                    str(expired_out),
                    str(root),
                    timeout=30,
                )
            self.assertEqual(call_count, 1)
            self.assertFalse(expired_out.exists())

    def test_run_jacoco_cli_omits_unresolved_sources_when_source_dirs_given(self):
        from helper.jacoco_to_lcov import process_xml, run_jacoco_cli

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            ec_file = root / "ec" / "run.ec"
            ec_file.parent.mkdir(parents=True)
            ec_file.write_bytes(b"\x01\xc0\xc0\x10\x07")
            cli_jar = root / "jacococli.jar"
            cli_jar.write_bytes(b"PK\x03\x04")
            src_dir = root / "src"
            real_java = src_dir / "com" / "example" / "Real.java"
            real_java.parent.mkdir(parents=True)
            real_java.write_text("class Real {}\n", encoding="utf-8")
            (src_dir / "com" / "example" / "DirCollision.java").mkdir()
            cls_dir = root / "out" / "app" / "intermediates" / "javac" / "classes"
            (cls_dir / "com" / "example").mkdir(parents=True)
            (cls_dir / "com" / "example" / "Real.class").write_bytes(b"\xca\xfe\xba\xbe")

            xml_text = (
                '<?xml version="1.0" encoding="UTF-8"?>'
                '<report name="app">'
                '<package name="com/example">'
                '<class name="com/example/Real" sourcefilename="Real.java">'
                '<method name="run" desc="()V" line="3">'
                '<counter type="METHOD" missed="0" covered="1"/>'
                '</method>'
                '</class>'
                '<sourcefile name="Real.java">'
                '<line nr="3" mi="0" ci="1" mb="0" cb="0"/>'
                '</sourcefile>'
                '<class name="com/example/DirCollision" sourcefilename="DirCollision.java">'
                '<method name="noop" desc="()V" line="1">'
                '<counter type="METHOD" missed="1" covered="0"/>'
                '</method>'
                '</class>'
                '<sourcefile name="DirCollision.java">'
                '<line nr="1" mi="1" ci="0" mb="0" cb="0"/>'
                '</sourcefile>'
                '</package>'
                '<package name="com/matter/tv/server/databinding">'
                '<class name="com/matter/tv/server/databinding/ActivityMainBinding" '
                'sourcefilename="ActivityMainBinding.java">'
                '<method name="inflate" desc="()V" line="7">'
                '<counter type="METHOD" missed="1" covered="0"/>'
                '</method>'
                '</class>'
                '<sourcefile name="ActivityMainBinding.java">'
                '<line nr="7" mi="1" ci="0" mb="0" cb="0"/>'
                '</sourcefile>'
                '</package>'
                '</report>'
            )
            xml_path = root / "report.xml"
            xml_path.write_text(xml_text, encoding="utf-8")

            def _fake_run(cmd, **kwargs):
                Path(cmd[cmd.index("--xml") + 1]).write_text(xml_text, encoding="utf-8")
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            out_info = root / "jacoco.info"
            with (
                mock.patch("helper.jacoco_to_lcov.find_java_binary", return_value="/jdk/bin/java"),
                mock.patch("helper.jacoco_to_lcov.subprocess.run", side_effect=_fake_run),
            ):
                ok = run_jacoco_cli(
                    str(cli_jar),
                    [str(ec_file)],
                    [str(cls_dir)],
                    [str(src_dir)],
                    str(out_info),
                    str(root),
                )

            self.assertTrue(ok)
            lcov_text = out_info.read_text(encoding="utf-8")
            self.assertIn(f"SF:{real_java.resolve()}\n", lcov_text)
            self.assertIn("FN:3,Real.run()V\n", lcov_text)
            self.assertIn("DA:3,1\n", lcov_text)
            self.assertNotIn("ActivityMainBinding", lcov_text)
            self.assertNotIn("DirCollision", lcov_text)

            xml_out_info = root / "xml_compat.info"
            process_xml(str(xml_path), str(xml_out_info), str(root), source_dirs=[str(src_dir)])
            compat_text = xml_out_info.read_text(encoding="utf-8")
            self.assertIn(f"SF:{real_java.resolve()}\n", compat_text)
            self.assertIn("com/matter/tv/server/databinding/ActivityMainBinding.java", compat_text)

    def test_process_xml_emits_method_and_line_coverage(self):
        from helper.jacoco_to_lcov import process_xml  # noqa: E402 isort:skip

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            src_dir = root / "src"
            java_file = src_dir / "com" / "example" / "Widget.java"
            java_file.parent.mkdir(parents=True)
            java_file.write_text("class Widget {}\n")
            xml_path = root / "report.xml"
            xml_path.write_text(
                '<?xml version="1.0" encoding="UTF-8"?>'
                '<report name="unit">'
                '<package name="com/example">'
                '<class name="com/example/Widget" sourcefilename="Widget.java">'
                '<method name="start" desc="()V" line="5">'
                '<counter type="METHOD" missed="0" covered="1"/>'
                '</method>'
                '<method name="stop" desc="()V" line="12">'
                '<counter type="METHOD" missed="1" covered="0"/>'
                '</method>'
                '<method name="synthetic" desc="()V" line="0">'
                '<counter type="METHOD" missed="1" covered="0"/>'
                '</method>'
                '</class>'
                '<sourcefile name="Widget.java">'
                '<line nr="5" mi="0" ci="4" mb="0" cb="0"/>'
                '<line nr="12" mi="2" ci="0" mb="0" cb="0"/>'
                '</sourcefile>'
                '</package>'
                '</report>',
                encoding="utf-8",
            )
            out_info = root / "widget.info"
            process_xml(str(xml_path), str(out_info), str(root), source_dirs=[str(src_dir)])
            text = out_info.read_text(encoding="utf-8")
            self.assertIn("TN:\n", text)
            self.assertIn(f"SF:{java_file.resolve()}\n", text)
            self.assertIn("FN:5,Widget.start()V\n", text)
            self.assertIn("FN:12,Widget.stop()V\n", text)
            self.assertNotIn("synthetic", text)
            self.assertIn("FNDA:1,Widget.start()V\n", text)
            self.assertIn("FNDA:0,Widget.stop()V\n", text)
            self.assertIn("FNF:2\nFNH:1\n", text)
            self.assertIn("DA:5,4\nDA:12,0\nLF:2\nLH:1\nend_of_record\n", text)

            # Verify --xml CLI option produces the same tracefile cleanly.
            cli_out = root / "widget_cli.info"
            script = _CUR_DIR / "helper" / "jacoco_to_lcov.py"
            res = subprocess.run(
                [
                    sys.executable,
                    "-B",
                    str(script),
                    "--xml",
                    str(xml_path),
                    "--source-dirs",
                    str(src_dir),
                    "--output",
                    str(cli_out),
                    "--chip-root",
                    str(root),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(cli_out.read_text(encoding="utf-8"), text)

    def test_jacoco_cli_invocation_and_process_xml_source_dir_join(self):
        from helper.jacoco_to_lcov import process_ec  # noqa: E402 isort:skip

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            ec_dir = root / "ec"
            cls_dir = root / "classes"
            src_dir = root / "examples" / "android" / "app" / "src" / "main" / "java"
            for d in (ec_dir, cls_dir / "com" / "example", src_dir / "com" / "example"):
                d.mkdir(parents=True)
            (ec_dir / "a.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")
            (cls_dir / "com" / "example" / "Foo.class").write_bytes(b"\xca\xfe\xba\xbe")
            java_file = src_dir / "com" / "example" / "Foo.java"
            java_file.write_text("class Foo {}\n")
            cli_jar = root / "jacococli.jar"
            cli_jar.write_bytes(b"PK\x03\x04")
            out_info = root / "jacoco.info"

            recorded_cmds = []

            def _fake_run(cmd, **kwargs):
                recorded_cmds.append(cmd)
                xml_idx = cmd.index("--xml") + 1
                Path(cmd[xml_idx]).write_text(
                    '<?xml version="1.0" encoding="UTF-8"?>'
                    '<report name="test">'
                    '<package name="com/example">'
                    '<sourcefile name="Foo.java">'
                    '<line nr="1" mi="0" ci="3" mb="0" cb="0"/>'
                    '<line nr="2" mi="2" ci="0" mb="0" cb="0"/>'
                    '</sourcefile>'
                    '</package>'
                    '</report>'
                )
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            with (
                mock.patch("helper.jacoco_to_lcov.find_java_binary", return_value="/fake/bin/java"),
                mock.patch("helper.jacoco_to_lcov.subprocess.run", side_effect=_fake_run),
            ):
                process_ec(
                    [str(ec_dir)],
                    [str(cls_dir)],
                    [str(src_dir)],
                    str(out_info),
                    str(root),
                    jacoco_cli=str(cli_jar),
                    timeout=90,
                )

            self.assertEqual(len(recorded_cmds), 1)
            self.assertEqual(
                recorded_cmds[0][:4], ["/fake/bin/java", "-jar", str(cli_jar), "report"]
            )
            self.assertIn("--classfiles", recorded_cmds[0])
            text = out_info.read_text()
            self.assertIn(f"SF:{java_file.resolve()}\n", text)
            self.assertIn("DA:1,3\n", text)
            self.assertIn("DA:2,0\n", text)
            self.assertIn("LF:2\nLH:1\n", text)

    def test_append_jacoco_ec_coverage_skips_when_jacoco_cli_missing(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            out_dir = root / "run_out"
            output_dir = root / "report_out"
            raw_info = output_dir / "lcov_raw.info"
            profraw_dir = out_dir / "profraw"
            profraw_dir.mkdir(parents=True)
            output_dir.mkdir(parents=True)
            (profraw_dir / "run.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")

            with (
                mock.patch("helper.coverage_report.subprocess.run") as run_mock,
                self.assertLogs("helper.coverage_report", level="WARNING") as cm,
            ):
                appended = append_jacoco_ec_coverage(
                    out_dir, output_dir, root, raw_info, timeout=60
                )

            self.assertFalse(appended)
            run_mock.assert_not_called()
            self.assertTrue(
                any("Skipping Android JaCoCo coverage" in msg for msg in cm.output),
                f"Expected missing jacococli.jar warning, got: {cm.output}",
            )

    def test_append_jacoco_ec_coverage_skips_transformed_intermediates_classes(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            out_dir = root / "run_out"
            output_dir = root / "report_out"
            raw_info = output_dir / "lcov_raw.info"
            profraw_dir = out_dir / "profraw"
            app_dir = root / "out" / "android-x64-chip-tool" / "app"
            agp_classes = app_dir / "intermediates" / "classes"
            agp_jar = (
                agp_classes
                / "debug"
                / "instrumentDebugCirqueCoverageClasses"
                / "classes.jar"
            )
            cirque_inst_classes = (
                app_dir / "instrumentDebugCirqueCoverageClasses" / "classes"
            )
            legacy_inst_classes = app_dir / "instrumented" / "classes"
            javac_classes = (
                app_dir
                / "intermediates"
                / "javac"
                / "debug"
                / "compileDebugJavaWithJavac"
                / "classes"
            )
            kotlin_classes = app_dir / "tmp" / "kotlin-classes" / "debug"
            kotlin_release_classes = app_dir / "tmp" / "kotlin-classes" / "release"
            (app_dir / "outputs" / "cirque-coverage").mkdir(parents=True)
            (
                app_dir / "outputs" / "cirque-coverage" / "cirque-coverage-excludes.txt"
            ).write_text("**/R.class\n", encoding="utf-8")
            stale_non_cov_classes = (
                root
                / "out"
                / "android-x64-stale"
                / "app"
                / "intermediates"
                / "javac"
                / "debug"
                / "compileDebugJavaWithJavac"
                / "classes"
            )
            examples_build_classes = (
                root
                / "examples"
                / "android"
                / "CHIPTool"
                / "app"
                / "build"
                / "intermediates"
                / "javac"
                / "debug"
                / "compileDebugJavaWithJavac"
                / "classes"
            )
            for d in (
                profraw_dir,
                output_dir,
                agp_jar.parent,
                cirque_inst_classes,
                legacy_inst_classes,
                javac_classes,
                kotlin_classes,
                kotlin_release_classes,
                stale_non_cov_classes,
                examples_build_classes,
            ):
                d.mkdir(parents=True)
            (profraw_dir / "run.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")
            (out_dir / "jacococli.jar").write_bytes(b"PK\x03\x04")
            agp_jar.write_bytes(b"PK\x03\x04")

            recorded_cmds = []

            def _fake_run(cmd, **kwargs):
                recorded_cmds.append(cmd)
                out_idx = cmd.index("--output") + 1
                Path(cmd[out_idx]).write_text(
                    "TN:\nSF:/app/Main.java\nDA:1,1\nend_of_record\n"
                )
                return subprocess.CompletedProcess(cmd, 0)

            with mock.patch(
                "helper.coverage_report.subprocess.run", side_effect=_fake_run
            ):
                appended = append_jacoco_ec_coverage(
                    out_dir, output_dir, root, raw_info, timeout=60
                )

            self.assertTrue(appended)
            self.assertEqual(len(recorded_cmds), 1)
            class_dirs_arg = recorded_cmds[0][
                recorded_cmds[0].index("--class-dirs") + 1
            ]
            passed_dirs = set(class_dirs_arg.split(","))
            self.assertIn(str(javac_classes), passed_dirs)
            self.assertIn(str(kotlin_classes), passed_dirs)
            self.assertNotIn(str(kotlin_release_classes), passed_dirs)
            self.assertNotIn(str(agp_classes), passed_dirs)
            self.assertNotIn(str(cirque_inst_classes), passed_dirs)
            self.assertNotIn(str(legacy_inst_classes), passed_dirs)
            self.assertNotIn(str(stale_non_cov_classes), passed_dirs)
            self.assertNotIn(str(examples_build_classes), passed_dirs)

    def test_append_jacoco_ec_coverage_unlinks_stale_jacoco_info_before_run(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            out_dir = root / "run_out"
            output_dir = root / "report_out"
            raw_info = output_dir / "lcov_raw.info"
            profraw_dir = out_dir / "profraw"
            profraw_dir.mkdir(parents=True)
            output_dir.mkdir(parents=True)
            (profraw_dir / "run.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")
            (out_dir / "jacococli.jar").write_bytes(b"PK\x03\x04")
            stale_info = output_dir / "jacoco.info"
            stale_info.write_text("TN:\nSF:/stale/File.java\nend_of_record\n", encoding="utf-8")

            existed_during_run = []

            def _fake_run(cmd, **kwargs):
                existed_during_run.append(stale_info.exists())
                return subprocess.CompletedProcess(cmd, 0)

            with (
                mock.patch("helper.coverage_report.subprocess.run", side_effect=_fake_run),
                self.assertLogs("helper.coverage_report", level="WARNING"),
            ):
                appended = append_jacoco_ec_coverage(
                    out_dir, output_dir, root, raw_info, timeout=60
                )

            self.assertEqual(existed_during_run, [False])
            self.assertFalse(appended)
            self.assertFalse(stale_info.exists())
            self.assertFalse(raw_info.exists())

    def test_process_ec_fails_closed_when_explicit_jacoco_cli_fails(self):
        from helper.jacoco_to_lcov import process_ec  # noqa: E402 isort:skip

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            ec_dir = root / "ec"
            cls_dir = root / "classes" / "com" / "example"
            src_dir = root / "src"
            for d in (ec_dir, cls_dir, src_dir / "com" / "example"):
                d.mkdir(parents=True)
            (src_dir / "com" / "example" / "Uninst.java").write_text(
                "class Uninst {}\n"
            )
            (ec_dir / "run.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")
            (cls_dir / "Uninst.class").write_bytes(b"\xca\xfe\xba\xbe")
            cli_jar = root / "jacococli.jar"
            cli_jar.write_bytes(b"PK\x03\x04")
            out_info = root / "jacoco.info"

            failed_proc = subprocess.CompletedProcess(
                ["java"], 1, stdout="", stderr="Can't add different class"
            )
            with (
                mock.patch(
                    "helper.jacoco_to_lcov.find_java_binary",
                    return_value="/fake/bin/java",
                ),
                mock.patch(
                    "helper.jacoco_to_lcov.subprocess.run",
                    return_value=failed_proc,
                ),
                self.assertLogs("helper.jacoco_to_lcov", level="ERROR") as cm,
                self.assertRaisesRegex(
                    RuntimeError, "jacococli.jar report failed"
                ),
            ):
                process_ec(
                    [str(ec_dir)],
                    [str(root / "classes")],
                    [str(src_dir)],
                    str(out_info),
                    str(root),
                    jacoco_cli=str(cli_jar),
                )

            self.assertFalse(out_info.exists())
            self.assertTrue(
                any("Can't add different class" in msg for msg in cm.output),
                f"Expected jacococli.jar stderr in error log, got: {cm.output}",
            )

    def test_process_ec_and_main_fail_closed_when_jacoco_cli_missing(self):
        from helper.jacoco_to_lcov import process_ec  # noqa: E402 isort:skip

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            ec_dir = root / "ec"
            cls_dir = root / "classes"
            ec_dir.mkdir()
            cls_dir.mkdir()
            (ec_dir / "run.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")
            missing_jar = root / "missing-jacococli.jar"
            out_info = root / "jacoco.info"

            with (
                self.assertLogs("helper.jacoco_to_lcov", level="ERROR"),
                self.assertRaisesRegex(RuntimeError, "required"),
            ):
                process_ec(
                    [str(ec_dir)],
                    [str(cls_dir)],
                    [],
                    str(out_info),
                    str(root),
                    jacoco_cli=None,
                )
            self.assertFalse(out_info.exists())

            with (
                self.assertLogs("helper.jacoco_to_lcov", level="ERROR"),
                self.assertRaisesRegex(RuntimeError, "does not exist"),
            ):
                process_ec(
                    [str(ec_dir)],
                    [str(cls_dir)],
                    [],
                    str(out_info),
                    str(root),
                    jacoco_cli=str(missing_jar),
                )
            self.assertFalse(out_info.exists())

            script = _CUR_DIR / "helper" / "jacoco_to_lcov.py"
            res = subprocess.run(
                [
                    sys.executable,
                    "-B",
                    str(script),
                    "--ec-dir",
                    str(ec_dir),
                    "--class-dirs",
                    str(cls_dir),
                    "--output",
                    str(out_info),
                    "--chip-root",
                    str(root),
                    "--jacoco-cli",
                    str(missing_jar),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res.returncode, 1)
            self.assertIn("does not exist", res.stderr)
            self.assertNotIn("Traceback", res.stderr)
            self.assertFalse(out_info.exists())

    def test_jacoco_module_scoped_excludes_file_and_cli_exclude_pattern(self):
        from helper import jacoco_to_lcov  # noqa: E402 isort:skip
        # Ant-style glob rules mirror cirque-coverage.gradle.
        cluster_re = jacoco_to_lcov._glob_to_regex("**/Cluster*Mapping*.class")
        self.assertIsNotNone(cluster_re.match("ClusterReadMapping.class"))
        self.assertIsNotNone(cluster_re.match("chip/dc/ClusterWriteMapping$1.class"))
        self.assertIsNone(cluster_re.match("chip/Cluster/WriteMapping.class"))
        self.assertIsNone(cluster_re.match("ClusterReadMapping.class\n"))
        single_re = jacoco_to_lcov._glob_to_regex("com/example/Foo?.class")
        self.assertIsNotNone(single_re.match("com/example/Foo1.class"))
        self.assertIsNone(single_re.match("com/example/Foo12.class"))
        self.assertIsNone(single_re.match("com/example/Foo/.class"))

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            ec_dir = root / "ec"
            ec_dir.mkdir()
            ec_file = ec_dir / "run.ec"
            ec_file.write_bytes(b"\x01\xc0\xc0\x10\x07")
            cli_jar = root / "jacococli.jar"
            cli_jar.write_bytes(b"PK\x03\x04")

            mod_a_root = root / "out" / "mod-a"
            mod_b_root = root / "out" / "mod-b"
            mod_a_cls = mod_a_root / "intermediates" / "javac" / "debug" / "classes"
            mod_b_cls = mod_b_root / "intermediates" / "javac" / "debug" / "classes"
            excludes_file = (
                mod_a_root / "outputs" / "cirque-coverage" / "cirque-coverage-excludes.txt"
            )
            excludes_file.parent.mkdir(parents=True)
            excludes_file.write_text(
                "# Per-module excludes emitted by cirque-coverage.gradle\n"
                "\n"
                "**/Cluster*Mapping*.class\n"
                "**/*Companion*.class\n"
                "com/example/gen/**\n",
                encoding="utf-8",
            )
            rel_classes = (
                "com/example/Keep.class",
                "com/example/ClusterReadMapping.class",
                "com/example/Helper$Companion.class",
                "com/example/gen/sub/Generated.class",
                "com/example/CliSkippedA.class",
                "com/example/CliSkippedB.class",
                "com/example/BuildConfig.class",
            )
            for base in (mod_a_cls, mod_b_cls):
                for rel in rel_classes:
                    target = base / rel
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(b"\xca\xfe\xba\xbe")

            grouped = jacoco_to_lcov.group_class_dirs_by_module(
                [str(mod_b_cls), str(mod_a_cls)], chip_root=str(root)
            )
            self.assertEqual(grouped, [[str(mod_a_cls)], [str(mod_b_cls)]])

            staged_sets: list[set[str]] = []

            def _fake_run(cmd, **kwargs):
                staged_root = Path(cmd[cmd.index("--classfiles") + 1])
                staged_sets.append({
                    p.relative_to(staged_root).as_posix()
                    for p in staged_root.rglob("*")
                    if p.is_file()
                })
                Path(cmd[cmd.index("--xml") + 1]).write_text(
                    '<?xml version="1.0" encoding="UTF-8"?>'
                    '<report name="m">'
                    '<package name="com/example">'
                    '<sourcefile name="Keep.java">'
                    '<line nr="1" mi="0" ci="1" mb="0" cb="0"/>'
                    '</sourcefile>'
                    '</package>'
                    '</report>',
                    encoding="utf-8",
                )
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            out_info = root / "api.info"
            with (
                mock.patch("helper.jacoco_to_lcov.find_java_binary", return_value="/jdk/bin/java"),
                mock.patch("helper.jacoco_to_lcov.subprocess.run", side_effect=_fake_run),
            ):
                ok = jacoco_to_lcov.run_jacoco_cli(
                    str(cli_jar),
                    [str(ec_file)],
                    [str(mod_a_cls), str(mod_b_cls)],
                    [],
                    str(out_info),
                    str(root),
                    exclude_patterns=["**/CliSkippedA.class"],
                )

            self.assertTrue(ok)
            self.assertEqual(
                staged_sets,
                [
                    {"com/example/Keep.class", "com/example/CliSkippedB.class"},
                    {
                        "com/example/Keep.class",
                        "com/example/ClusterReadMapping.class",
                        "com/example/Helper$Companion.class",
                        "com/example/gen/sub/Generated.class",
                        "com/example/CliSkippedB.class",
                    },
                ],
            )

            staged_sets.clear()
            cli_out = root / "cli.info"
            argv = [
                "jacoco_to_lcov.py",
                "--ec-dir",
                str(ec_dir),
                "--class-dirs",
                f"{mod_a_cls},{mod_b_cls}",
                "--jacoco-cli",
                str(cli_jar),
                "--output",
                str(cli_out),
                "--chip-root",
                str(root),
                "--exclude-pattern",
                "**/CliSkippedA.class",
                "--exclude-pattern",
                "**/CliSkippedB.class",
            ]
            with (
                mock.patch.object(sys, "argv", argv),
                mock.patch("helper.jacoco_to_lcov.find_java_binary", return_value="/jdk/bin/java"),
                mock.patch("helper.jacoco_to_lcov.subprocess.run", side_effect=_fake_run),
            ):
                jacoco_to_lcov.main()

            self.assertEqual(
                staged_sets,
                [
                    {"com/example/Keep.class"},
                    {
                        "com/example/Keep.class",
                        "com/example/ClusterReadMapping.class",
                        "com/example/Helper$Companion.class",
                        "com/example/gen/sub/Generated.class",
                    },
                ],
            )

    def test_append_jacoco_ec_coverage_selects_single_chiptool_gms_flavor_and_drops_sdk_roots(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            out_dir = root / "run_out"
            output_dir = root / "report_out"
            raw_info = output_dir / "lcov_raw.info"
            profraw_dir = out_dir / "profraw"
            main_src = root / "examples/android/CHIPTool/app/src/main/java"
            gms_src = root / "examples/android/CHIPTool/app/src/gms/java"
            nogms_src = root / "examples/android/CHIPTool/app/src/nogms/java"
            sdk_roots = [
                root / "examples/tv-app/android/java/src",
                root / "src/platform/android/java",
                root / "src/controller/java/src",
                root / "src/controller/java/generated/java",
            ]
            for d in (profraw_dir, output_dir, main_src, gms_src, nogms_src, *sdk_roots):
                d.mkdir(parents=True)
            (profraw_dir / "run.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")
            (out_dir / "jacococli.jar").write_bytes(b"PK\x03\x04")
            gradle_props = root / "examples/android/CHIPTool/gradle.properties"
            manifest = (
                root
                / "out"
                / "android-x64-chip-tool-coverage"
                / "outputs"
                / "cirque-coverage"
                / "cirque-coverage-excludes.txt"
            )

            def _capture_source_dirs(props_text, manifest_text, arg_val):
                if props_text is None:
                    gradle_props.unlink(missing_ok=True)
                else:
                    gradle_props.parent.mkdir(parents=True, exist_ok=True)
                    gradle_props.write_text(props_text, encoding="utf-8")
                if manifest_text is None:
                    manifest.unlink(missing_ok=True)
                else:
                    manifest.parent.mkdir(parents=True, exist_ok=True)
                    manifest.write_text(manifest_text, encoding="utf-8")

                recorded: list[list[str]] = []

                def _fake_run(cmd, **kwargs):
                    recorded.append(cmd)
                    Path(cmd[cmd.index("--output") + 1]).write_text(
                        "TN:\nSF:/app/Main.java\nDA:1,1\nend_of_record\n"
                    )
                    return subprocess.CompletedProcess(cmd, 0)

                # Ambient MATTER_ENABLE_GMS env var must be ignored.
                with (
                    mock.patch.dict(os.environ, {"MATTER_ENABLE_GMS": "0"}, clear=True),
                    mock.patch("helper.coverage_report.subprocess.run", side_effect=_fake_run),
                ):
                    ok = append_jacoco_ec_coverage(
                        out_dir,
                        output_dir,
                        root,
                        raw_info,
                        timeout=60,
                        matter_enable_gms=arg_val,
                    )
                self.assertTrue(ok)
                src_arg = recorded[0][recorded[0].index("--source-dirs") + 1]
                return set(src_arg.split(","))

            cases = [
                # Default True when neither gradle.properties nor manifest specifies it
                (None, None, None, True),
                # gradle.properties true/false
                ("matterEnableGms=true\n", None, None, True),
                ("matterEnableGms=false\n", None, None, False),
                ("# matterEnableGms=false\n", None, None, True),
                # Build-time manifest overrides gradle.properties
                ("matterEnableGms=true\n", "# matterEnableGms=false\n**/R.class\n", None, False),
                ("matterEnableGms=false\n", "# matterEnableGms=true\n**/R.class\n", None, True),
                # Explicit arg overrides everything
                ("matterEnableGms=false\n", "# matterEnableGms=false\n", True, True),
                ("matterEnableGms=true\n", "# matterEnableGms=true\n", False, False),
            ]
            for props_text, manifest_text, arg_val, expect_gms in cases:
                with self.subTest(props=props_text, manifest=manifest_text, arg=arg_val):
                    dirs = _capture_source_dirs(props_text, manifest_text, arg_val)
                    self.assertIn(str(main_src), dirs)
                    if expect_gms:
                        self.assertIn(str(gms_src), dirs)
                        self.assertNotIn(str(nogms_src), dirs)
                    else:
                        self.assertIn(str(nogms_src), dirs)
                        self.assertNotIn(str(gms_src), dirs)
                    for sdk_root in sdk_roots:
                        self.assertNotIn(str(sdk_root), dirs)

    def test_append_jacoco_ec_coverage_filters_javac_variants(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            out_dir = root / "run_out"
            output_dir = root / "report_out"
            raw_info = output_dir / "lcov_raw.info"
            profraw_dir = out_dir / "profraw"
            app_dir = root / "out" / "android-x64-chip-tool" / "app"
            (app_dir / "outputs" / "cirque-coverage").mkdir(parents=True)
            (
                app_dir / "outputs" / "cirque-coverage" / "cirque-coverage-excludes.txt"
            ).write_text("**/R.class\n", encoding="utf-8")
            app_javac = app_dir / "intermediates" / "javac"
            debug_dir = app_javac / "debug" / "compileDebugJavaWithJavac" / "classes"
            gms_debug_dir = app_javac / "gmsDebug" / "compileGmsDebugJavaWithJavac" / "classes"
            release_dir = app_javac / "release" / "compileReleaseJavaWithJavac" / "classes"
            unit_test_dir = app_javac / "debugUnitTest" / "compileDebugUnitTestJavaWithJavac" / "classes"
            android_test_dir = (
                app_javac / "debugAndroidTest" / "compileDebugAndroidTestJavaWithJavac" / "classes"
            )
            gn_classes_dir = root / "out" / "android-x64-chip-tool" / "obj" / "src" / "controller" / "classes"
            for d in (
                profraw_dir,
                output_dir,
                debug_dir,
                gms_debug_dir,
                release_dir,
                unit_test_dir,
                android_test_dir,
                gn_classes_dir,
            ):
                d.mkdir(parents=True)
            (profraw_dir / "run.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")
            (out_dir / "jacococli.jar").write_bytes(b"PK\x03\x04")

            recorded: list[list[str]] = []

            def _fake_run(cmd, **kwargs):
                recorded.append(cmd)
                Path(cmd[cmd.index("--output") + 1]).write_text(
                    "TN:\nSF:/app/Main.java\nDA:1,1\nend_of_record\n"
                )
                return subprocess.CompletedProcess(cmd, 0)

            with mock.patch("helper.coverage_report.subprocess.run", side_effect=_fake_run):
                ok = append_jacoco_ec_coverage(out_dir, output_dir, root, raw_info, timeout=60)

            self.assertTrue(ok)
            passed_dirs = set(recorded[0][recorded[0].index("--class-dirs") + 1].split(","))
            self.assertIn(str(debug_dir), passed_dirs)
            self.assertIn(str(gms_debug_dir), passed_dirs)
            self.assertNotIn(str(gn_classes_dir), passed_dirs)
            self.assertNotIn(str(release_dir), passed_dirs)
            self.assertNotIn(str(unit_test_dir), passed_dirs)
            self.assertNotIn(str(android_test_dir), passed_dirs)

    def test_run_jacoco_cli_skips_empty_xml_preserves_prior_output_and_cli_exits_nonzero(self):
        from helper import jacoco_to_lcov  # noqa: E402 isort:skip

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            ec_dir = root / "ec"
            empty_ec_dir = root / "empty_ec"
            cls_dir = root / "classes" / "com" / "example"
            src_dir = root / "src" / "com" / "example"
            for d in (ec_dir, empty_ec_dir, cls_dir, src_dir):
                d.mkdir(parents=True)
            ec_file = ec_dir / "run.ec"
            ec_file.write_bytes(b"\x01\xc0\xc0\x10\x07")
            (cls_dir / "Unresolved.class").write_bytes(b"\xca\xfe\xba\xbe")
            cli_jar = root / "jacococli.jar"
            cli_jar.write_bytes(b"PK\x03\x04")
            prior_content = "TN:\nSF:/prior/Keep.java\nDA:1,1\nend_of_record\n"
            out_info = root / "jacoco.info"
            out_info.write_text(prior_content, encoding="utf-8")

            def _fake_empty_xml(cmd, **kwargs):
                Path(cmd[cmd.index("--xml") + 1]).write_text(
                    '<?xml version="1.0" encoding="UTF-8"?>'
                    '<report name="empty">'
                    '<package name="com/example">'
                    '<sourcefile name="MissingFromDisk.java">'
                    '<line nr="1" mi="0" ci="1" mb="0" cb="0"/>'
                    '</sourcefile>'
                    '</package>'
                    '</report>',
                    encoding="utf-8",
                )
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            with (
                mock.patch("helper.jacoco_to_lcov.find_java_binary", return_value="/jdk/bin/java"),
                mock.patch("helper.jacoco_to_lcov.subprocess.run", side_effect=_fake_empty_xml),
                self.assertLogs("helper.jacoco_to_lcov", level="WARNING") as cm,
            ):
                ok = jacoco_to_lcov.run_jacoco_cli(
                    str(cli_jar),
                    [str(ec_file)],
                    [str(root / "classes")],
                    [str(root / "src")],
                    str(out_info),
                    str(root),
                )
            self.assertFalse(ok)
            self.assertTrue(any("no resolvable source records" in m for m in cm.output))
            self.assertEqual(out_info.read_text(encoding="utf-8"), prior_content)

            # process_ec propagates False and main() exits nonzero without overwriting output.
            with (
                mock.patch("helper.jacoco_to_lcov.find_java_binary", return_value="/jdk/bin/java"),
                mock.patch("helper.jacoco_to_lcov.subprocess.run", side_effect=_fake_empty_xml),
            ):
                self.assertFalse(
                    jacoco_to_lcov.process_ec(
                        [str(ec_dir)],
                        [str(root / "classes")],
                        [str(root / "src")],
                        str(out_info),
                        str(root),
                        jacoco_cli=str(cli_jar),
                    )
                )
            self.assertEqual(out_info.read_text(encoding="utf-8"), prior_content)

            # Standalone CLI with empty --ec-dir returns exit code 1 and preserves prior output.
            script = _CUR_DIR / "helper" / "jacoco_to_lcov.py"
            res = subprocess.run(
                [
                    sys.executable,
                    "-B",
                    str(script),
                    "--ec-dir",
                    str(empty_ec_dir),
                    "--class-dirs",
                    str(root / "classes"),
                    "--output",
                    str(out_info),
                    "--chip-root",
                    str(root),
                    "--jacoco-cli",
                    str(cli_jar),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res.returncode, 1)
            self.assertEqual(out_info.read_text(encoding="utf-8"), prior_content)

    def test_append_jacoco_ec_coverage_timeout_margin_scoped_jar_and_kotlin_variants(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            out_dir = root / "run_out"
            output_dir = root / "report_out"
            raw_info = output_dir / "lcov_raw.info"
            profraw_dir = out_dir / "profraw"
            app_dir = root / "out" / "android-x64-app" / "app"
            excludes_file = app_dir / "outputs" / "cirque-coverage" / "cirque-coverage-excludes.txt"
            excludes_file.parent.mkdir(parents=True)
            excludes_file.write_text("**/R.class\n", encoding="utf-8")
            cli_jar = app_dir / "outputs" / "cirque-coverage" / "cli" / "jacococli.jar"
            cli_jar.parent.mkdir(parents=True)
            cli_jar.write_bytes(b"PK\x03\x04")
            stray_jar = root / "out" / "unrelated" / "jacococli.jar"
            stray_jar.parent.mkdir(parents=True)
            stray_jar.write_bytes(b"PK\x03\x04")
            kotlin_gms_debug = app_dir / "tmp" / "kotlin-classes" / "gmsDebug"
            kotlin_unit_test = app_dir / "tmp" / "kotlin-classes" / "debugUnitTest"
            kotlin_release = app_dir / "tmp" / "kotlin-classes" / "release"
            for d in (profraw_dir, output_dir, kotlin_gms_debug, kotlin_unit_test, kotlin_release):
                d.mkdir(parents=True)
            (profraw_dir / "run.ec").write_bytes(b"\x01\xc0\xc0\x10\x07")

            recorded: list[tuple[list[str], float]] = []

            def _fake_run(cmd, **kwargs):
                recorded.append((cmd, kwargs["timeout"]))
                Path(cmd[cmd.index("--output") + 1]).write_text(
                    "TN:\nSF:/app/Main.kt\nDA:1,1\nend_of_record\n"
                )
                return subprocess.CompletedProcess(cmd, 0)

            with mock.patch("helper.coverage_report.subprocess.run", side_effect=_fake_run):
                ok_large = append_jacoco_ec_coverage(out_dir, output_dir, root, raw_info, timeout=60)
                ok_small = append_jacoco_ec_coverage(out_dir, output_dir, root, raw_info, timeout=5)

            self.assertTrue(ok_large)
            self.assertTrue(ok_small)
            cmd_large, outer_large = recorded[0]
            inner_large = int(cmd_large[cmd_large.index("--timeout") + 1])
            self.assertEqual(inner_large, 50)
            self.assertEqual(outer_large, 60)
            self.assertGreaterEqual(outer_large - inner_large, 10)

            cmd_small, outer_small = recorded[1]
            inner_small = int(cmd_small[cmd_small.index("--timeout") + 1])
            self.assertLess(inner_small, outer_small)
            self.assertGreaterEqual(outer_small - inner_small, 10)

            self.assertEqual(cmd_large[cmd_large.index("--jacoco-cli") + 1], str(cli_jar))
            passed_dirs = set(cmd_large[cmd_large.index("--class-dirs") + 1].split(","))
            self.assertIn(str(kotlin_gms_debug), passed_dirs)
            self.assertNotIn(str(kotlin_unit_test), passed_dirs)
            self.assertNotIn(str(kotlin_release), passed_dirs)

    def test_require_android_jacoco_enforced_in_merge_and_generate(self):
        from helper.coverage_report import generate_coverage_report, merge_coverage_tracefiles

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            cpp_src = root / "src" / "foo.cpp"
            java_src = root / "examples" / "android" / "Main.java"
            cpp_src.parent.mkdir(parents=True)
            java_src.parent.mkdir(parents=True)
            cpp_src.write_text("int f() { return 1; }\n", encoding="utf-8")
            java_src.write_text("class Main {}\n", encoding="utf-8")

            cpp_info = root / "lcov-cpp.info"
            cpp_info.write_text(
                f"TN:\nSF:{cpp_src}\nDA:1,1\nLF:1\nLH:1\nend_of_record\n",
                encoding="utf-8",
            )
            java_info = root / "lcov-java.info"
            java_info.write_text(
                f"TN:\nSF:{java_src}\nDA:1,1\nLF:1\nLH:1\nend_of_record\n",
                encoding="utf-8",
            )

            out_fail = root / "merge_fail"
            with (
                mock.patch.dict(os.environ, {"CIRQUE_REQUIRE_ANDROID_JACOCO": "1"}),
                self.assertLogs("helper.coverage_report", level="ERROR"),
                self.assertRaisesRegex(RuntimeError, "CIRQUE_REQUIRE_ANDROID_JACOCO=1"),
            ):
                merge_coverage_tracefiles([cpp_info], out_fail, root, skip_genhtml=True)

            out_ok = root / "merge_ok"
            with mock.patch.dict(os.environ, {"CIRQUE_REQUIRE_ANDROID_JACOCO": "1"}):
                json_path, _ = merge_coverage_tracefiles(
                    [cpp_info, java_info], out_ok, root, skip_genhtml=True
                )
            metrics = json.loads(Path(json_path).read_text(encoding="utf-8"))
            self.assertEqual(metrics["jacoco_source_files"], 1)

            # Native-only generate_coverage_report fails only when CIRQUE_REQUIRE_ANDROID_JACOCO=1.
            native_out = root / "out" / "debug"
            native_out.mkdir(parents=True)
            report_dir = root / "cov_report"
            with (
                mock.patch("helper.coverage_report.run_with_supported_ignore_errors",
                           return_value=subprocess.CompletedProcess(["lcov"], 0, stdout="", stderr="")),
                mock.patch("helper.coverage_report.append_llvm_profraw_coverage", return_value=True),
                mock.patch("helper.coverage_report.append_jacoco_ec_coverage", return_value=False),
            ):
                # Emulate lcov --capture + --remove writing native-only info
                def _fake_lcov(cmd, *a, **kw):
                    if "--output-file" in cmd:
                        out_f = Path(cmd[cmd.index("--output-file") + 1])
                        out_f.write_text(
                            f"TN:\nSF:{cpp_src}\nDA:1,1\nLF:1\nLH:1\nend_of_record\n",
                            encoding="utf-8",
                        )
                    return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

                with mock.patch("helper.coverage_report.run_with_supported_ignore_errors", side_effect=_fake_lcov):
                    with mock.patch.dict(os.environ, {"CIRQUE_REQUIRE_ANDROID_JACOCO": "0"}):
                        j_path, _ = generate_coverage_report(
                            native_out, report_dir, root, skip_genhtml=True
                        )
                    m_native = json.loads(Path(j_path).read_text(encoding="utf-8"))
                    self.assertFalse(m_native["jacoco_appended"])
                    self.assertEqual(m_native["jacoco_source_files"], 0)

                    with (
                        mock.patch.dict(os.environ, {"CIRQUE_REQUIRE_ANDROID_JACOCO": "1"}),
                        self.assertLogs("helper.coverage_report", level="ERROR"),
                        self.assertRaisesRegex(RuntimeError, "CIRQUE_REQUIRE_ANDROID_JACOCO=1"),
                    ):
                        generate_coverage_report(
                            native_out, report_dir, root, skip_genhtml=True
                        )

    def test_cirque_host_tool_mounts_falls_back_from_stale_java_home_17(self):
        script = _CUR_DIR.parents[2] / "scripts" / "tests" / "cirque_host_tool_mounts.sh"
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            valid_jdk = root / "valid_jdk"
            (valid_jdk / "bin").mkdir(parents=True)
            java_bin = valid_jdk / "bin" / "java"
            java_bin.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
            java_bin.chmod(0o755)
            stale_jdk = root / "missing_jdk"

            res = subprocess.run(
                [
                    "bash",
                    "-c",
                    f"source {shlex.quote(str(script))} && cirque_resolve_java_home",
                ],
                env={
                    "PATH": "/bin:/usr/bin",
                    "JAVA_HOME_17_X64": str(stale_jdk),
                    "JAVA_HOME": str(valid_jdk),
                },
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stdout.strip(), str(valid_jdk.resolve()))

    def test_cirque_tests_sh_collects_ec_and_resolves_symlink_ndk_and_log_dir(self):
        cirque_tests_sh = _CUR_DIR.parents[2] / "scripts" / "tests" / "cirque_tests.sh"
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            dest = root / "out" / "debug" / "profraw"
            (dest / "sub").mkdir(parents=True)
            (dest / "sub" / "keep.profraw").write_bytes(b"keep")
            log_link = root / "log_link"
            log_link.symlink_to(dest / "sub")

            src = root / "logs"
            (src / "good").mkdir(parents=True)
            (src / "bad").mkdir(parents=True)
            (src / "good" / "run.ec").write_bytes(b"ec")
            (src / "good" / "run.profraw").write_bytes(b"profraw")
            (src / "bad" / "x.ec").write_bytes(b"x")

            # Also verify symlinked ANDROID_NDK_ROOT resolves canonically once.
            real_ndk = root / "real_ndk"
            (real_ndk / "toolchains" / "llvm" / "prebuilt" / "linux-x86_64" / "bin").mkdir(
                parents=True
            )
            link_ndk = root / "link_ndk"
            link_ndk.symlink_to(real_ndk)

            script = (
                "set -euo pipefail\n"
                f"REPO_DIR={shlex.quote(str(_CUR_DIR.parents[2]))}\n"
                f"TEST_DIR={shlex.quote(str(_CUR_DIR))}\n"
                f'helpers=$(mktemp)\ntrap "rm -f $helpers" EXIT\n'
                f"sed -n '/^function __cirquetest_abspath/,/^function cirquetest_coverage_report/p' "
                f"{shlex.quote(str(cirque_tests_sh))} | sed '$d' > \"$helpers\"\n"
                'source "$helpers"\n'
                # 1. Symlinked LOG_DIR into dest_root preserves existing profiles
                f"__cirquetest_collect_profile_files {shlex.quote(str(log_link))} {shlex.quote(str(dest))}\n"
                f"test -f {shlex.quote(str(dest / 'sub' / 'keep.profraw'))}\n"
                # 2. Failed find preserves existing dest_root and exits nonzero
                f"chmod 000 {shlex.quote(str(src / 'bad'))}\n"
                f"if __cirquetest_collect_profile_files {shlex.quote(str(src))} {shlex.quote(str(dest))}; then\n"
                f"  chmod 755 {shlex.quote(str(src / 'bad'))}; exit 1\n"
                "fi\n"
                f"chmod 755 {shlex.quote(str(src / 'bad'))}\n"
                f"test -f {shlex.quote(str(dest / 'sub' / 'keep.profraw'))}\n"
                f"test ! -f {shlex.quote(str(dest / 'good' / 'run.ec'))}\n"
                # 3. Successful scan collects both .profraw and .ec and removes old files
                f"__cirquetest_collect_profile_files {shlex.quote(str(src))} {shlex.quote(str(dest))}\n"
                f"test ! -f {shlex.quote(str(dest / 'sub' / 'keep.profraw'))}\n"
                f"test -f {shlex.quote(str(dest / 'good' / 'run.ec'))}\n"
                f"test -f {shlex.quote(str(dest / 'good' / 'run.profraw'))}\n"
                # 4. __cirquetest_abspath resolves symlinked NDK path canonically
                f"resolved=$(__cirquetest_abspath {shlex.quote(str(link_ndk))})\n"
                f"test \"$resolved\" = {shlex.quote(str(real_ndk.resolve()))}\n"
            )
            res = subprocess.run(
                ["bash", "-c", script],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res.returncode, 0, res.stderr)


class TestLlvmIgnoreRegex(unittest.TestCase):

    def test_llvm_ignore_regex_excludes_ndk_sysroot_and_environment(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            out_dir = root / "out" / "debug"
            output_dir = root / "report_out"
            raw_info = output_dir / "lcov_raw.info"
            profraw_dir = out_dir / "profraw"
            profraw_dir.mkdir(parents=True)
            output_dir.mkdir(parents=True)
            (profraw_dir / "run.profraw").write_bytes(b"profraw")

            fake_bin = (
                root
                / "out"
                / "android-x64-chip-tool-coverage"
                / "lib"
                / "jni"
                / "x86_64"
                / "libCHIPController.so"
            )
            fake_bin.parent.mkdir(parents=True)
            fake_bin.write_bytes(b"\x7fELF")

            fake_profdata = root / "llvm-profdata"
            fake_cov = root / "llvm-cov"
            fake_profdata.write_text("#!/bin/sh\n")
            fake_cov.write_text("#!/bin/sh\n")

            recorded_export_cmds: list[list[str]] = []

            def _fake_run(cmd, **kwargs):
                if str(cmd[0]).endswith("llvm-cov") and "export" in cmd:
                    recorded_export_cmds.append(cmd)
                    return subprocess.CompletedProcess(
                        cmd, 0, stdout="SF:/app/foo.cpp\nDA:1,1\nend_of_record\n", stderr=""
                    )
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            with (
                mock.patch("helper.coverage_report.has_llvm_coverage_mapping", side_effect=lambda p: p == fake_bin),
                mock.patch(
                    "helper.coverage_report._find_llvm_tool",
                    side_effect=lambda name, *a, **kw: fake_profdata if name == "llvm-profdata" else fake_cov,
                ),
                mock.patch("helper.coverage_report.subprocess.run", side_effect=_fake_run),
            ):
                ok = append_llvm_profraw_coverage(out_dir, output_dir, root, raw_info, timeout=60)

            self.assertTrue(ok)
            self.assertEqual(len(recorded_export_cmds), 1)
            cmd = recorded_export_cmds[0]
            pattern = cmd[cmd.index("-ignore-filename-regex") + 1]
            self.assertRegex(
                "/opt/android/ndk/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include/c++/v1/vector",
                pattern,
            )
            self.assertRegex("/custom/ndk/sysroot/usr/include/stdlib.h", pattern)
            self.assertRegex(f"{root.resolve()}/.environment/cipd/packages/pigweed/include/foo.h", pattern)


if __name__ == "__main__":
    unittest.main()
