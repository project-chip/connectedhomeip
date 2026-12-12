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
    canonicalize_lcov_symlinks,
    parse_lcov_info,
    compute_metrics,
    generate_markdown_summary,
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

    @unittest.skipUnless(shutil.which("lcov"), "lcov not installed")
    def test_merge_coverage_tracefiles_pre_merge_canonicalization(self):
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
                "LF:2\n"
                "LH:1\n"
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


if __name__ == "__main__":
    unittest.main()
