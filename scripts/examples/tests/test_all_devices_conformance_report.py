#!/usr/bin/env python3
#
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
#

import csv
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))

REPO_ROOT = Path(__file__).resolve().parents[3]

# pylint: disable=wrong-import-position
from all_devices_conformance_report import (NOT_RUN_MESSAGE, SPEC_VERSION_PATTERN, TEST_COMMAND, add_not_run_results,  # noqa: E402
                                            add_run_result, build_target, clear_stale_results, count_invalid_results,
                                            csv_to_html_report, devices_by_test_from_logs, discover_devices,
                                            extract_data_model_versions, find_executable, generate_csv_summaries, parse_test_logs,
                                            record_missing_results, run_tests)


def _write_summary_csv(path: Path, title: str, rows: list[list[object]]) -> None:
    with path.open("w", newline="", encoding="utf-8") as f:
        writer = csv.writer(f)
        writer.writerow([title])
        writer.writerow(["Device Type", "Result", "Errors", "Test Command", "Error Summary"])
        writer.writerows(rows)


class TestAllDevicesConformanceReport(unittest.TestCase):
    def test_renders_suites_errors_and_combined_invalid_counts(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            csv_pass = tmp_path / "TC_Alpha_summary.csv"
            _write_summary_csv(
                csv_pass,
                "TC_Alpha (1 / 1) devices passed",
                [["on-off-light", "PASS", 0, 'cmd "--device on-off-light"', ""]],
            )

            structured_single = (
                "  Problem: ProblemSeverity.ERROR\n"
                "  test_name: TC-IDM-10.2\n"
                "  Cluster: OnOff (0x0006)\n"
                "  problem: Missing <StartUpOnOff> & \"flag\"\n"
            )
            structured_three = "\n\n".join(
                f"  Problem: ERROR\n  test_name: R{i}\n  problem: Issue {i}\n"
                for i in (1, 2, 3)
            )
            csv_mixed = tmp_path / "TC_Beta_summary.csv"
            _write_summary_csv(
                csv_mixed,
                "TC_Beta (1 / 4) devices passed",
                [
                    ["on-off-light", "PASS", 0, "cmd light", ""],
                    ["dimmable-light", "FAIL", 1, "cmd dim", structured_single],
                    ["fan", "FAIL", 3, "cmd fan", structured_three],
                    ["proxy", "INVALID", 1, "cmd proxy", "Crash line 1\nCrash line 2"],
                ],
            )

            out_dir = tmp_path / "out"
            out_dir.mkdir()
            sha = "0123456789abcdef0123456789abcdef01234567"
            csv_to_html_report([str(csv_pass), str(csv_mixed)], "Test Report", str(out_dir), sha)

            index_html = (out_dir / "index.html").read_text(encoding="utf-8")
            report_html = (out_dir / "conformance_report.html").read_text(encoding="utf-8")
            self.assertEqual(index_html, report_html)
            self.assertTrue(index_html.startswith("<!DOCTYPE html>\n"))
            self.assertTrue(index_html.endswith("</html>\n"))
            self.assertNotIn("Licensed under the Apache License", index_html)

            # Suite with failures is sorted first and selected as active.
            self.assertIn('class="suite-card is-active" data-suite-tab="TC_Beta"', index_html)
            self.assertIn('class="suite-card" data-suite-tab="TC_Alpha"', index_html)
            self.assertIn('let activeSuite = "TC_Beta";', index_html)

            # All Suites Combined includes invalid progress bar and footer count (1 / 5 = 20.00%).
            combined_section = index_html.split('data-suite-tab="ALL"', 1)[1].split("</button>", 1)[0]
            self.assertIn('progress-seg--invalid" style="width: 20.00%"', combined_section)
            self.assertIn("1 Invalid", combined_section)

            # Single structured error stays expanded with cluster hint; 3 errors start collapsed with +2 badge.
            dim_row = index_html.split('data-device="dimmable-light"', 1)[1].split("</tr>", 1)[0]
            fan_row = index_html.split('data-device="fan"', 1)[1].split("</tr>", 1)[0]
            self.assertIn('<details class="error-details" open>', dim_row)
            self.assertIn('<details class="error-details">', fan_row)
            self.assertIn("<strong>TC-IDM-10.2</strong> · <code>OnOff (0x0006)</code>", dim_row)
            self.assertIn("Missing &lt;StartUpOnOff&gt; &amp; &#34;flag&#34;", dim_row)
            self.assertIn('<span class="more-badge">+2 more</span>', fan_row)
            self.assertIn('<pre class="raw-log">Crash line 1\nCrash line 2</pre>', index_html)
            self.assertIn("0123456789ab", index_html)

    def test_escapes_html_and_script_context(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            evil_suite = '</script><script>alert("x")</script>'
            csv_file = tmp_path / "evil_summary.csv"
            _write_summary_csv(
                csv_file,
                evil_suite,
                [['<img src=x>', "PASS", 0, 'cmd "<&>"', ""]],
            )
            out_dir = tmp_path / "out"
            out_dir.mkdir()
            csv_to_html_report([str(csv_file)], "<script>bad</script>", str(out_dir), "abc")

            rendered = (out_dir / "index.html").read_text(encoding="utf-8")
            self.assertNotIn("<script>alert", rendered)
            self.assertNotIn("<script>bad</script>", rendered)
            self.assertNotIn("<img src=x>", rendered)
            self.assertIn(r"\u003c/script\u003e\u003cscript\u003ealert", rendered)

    def test_renders_empty_report(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            out_dir = Path(tmp) / "out"
            out_dir.mkdir()
            csv_to_html_report([], "Empty", str(out_dir), "deadbeef")

            rendered = (out_dir / "index.html").read_text(encoding="utf-8")
            self.assertIn('let activeSuite = "ALL";', rendered)
            self.assertIn("0 passed of 0 runs", rendered)

    def test_test_command_bool_args_are_read_by_device_conformance(self) -> None:
        # TC_DeviceConformance ignores unknown --bool-arg keys, so a renamed flag would
        # silently fall back to its default instead of failing the run.
        match = re.search(r"--bool-arg ((?:\S+:\S+ ?)+)", TEST_COMMAND)
        self.assertIsNotNone(match)
        keys = [arg.split(":", 1)[0] for arg in match.group(1).split()]
        self.assertTrue(keys)

        test_source = (REPO_ROOT / "src" / "python_testing" / "TC_DeviceConformance.py").read_text(encoding="utf-8")
        read_keys = set(re.findall(r'user_params\.get\(\s*"([^"]+)"', test_source))
        for key in keys:
            with self.subTest(key=key):
                self.assertIn(key, read_keys)

    def test_discover_devices_parses_help_and_excludes_wildcard(self) -> None:
        help_output = (
            "[1797287971.787] [94:94] [SVR] Initializing\n"
            "Usage: all-devices-app [options]\n"
            "       Note: see --device <ignored-inline>\n"
            "  --device <aggregator|battery-storage-simulated|on-off-light|*>\n"
            "       Select the device to start up.\n"
        )
        completed = subprocess.CompletedProcess(["app", "--help"], 0, stdout=help_output, stderr="")
        with mock.patch("all_devices_conformance_report.subprocess.run", return_value=completed) as run_mock:
            devices = discover_devices("/path/to/all-devices-app")
        run_mock.assert_called_once_with(["/path/to/all-devices-app", "--help"], capture_output=True, text=True, check=True)
        self.assertEqual(devices, ["aggregator", "battery-storage-simulated", "on-off-light"])

    def test_discover_devices_raises_when_missing_or_empty(self) -> None:
        for stdout in ("Usage: all-devices-app\n", "  --device <*>\n"):
            completed = subprocess.CompletedProcess(["app", "--help"], 0, stdout=stdout, stderr="")
            with (
                mock.patch("all_devices_conformance_report.subprocess.run", return_value=completed),
                self.assertRaises(RuntimeError),
            ):
                discover_devices("/path/to/all-devices-app")

    def test_parse_test_logs_counts_invalid_run_as_single_error(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            log_path = Path(tmp) / "TC_DeviceConformance_on-off-light.txt"
            log_path.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                "run_python_test.py --app all-devices-app\n"
                "Final result: FAIL\n",
                encoding="utf-8",
            )
            results = parse_test_logs([str(log_path)])

        self.assertEqual(len(results["TC_DeviceConformance"]), 1)
        device, status, error_count, _, summary = results["TC_DeviceConformance"][0]
        self.assertEqual(device, "on-off-light")
        self.assertEqual(status, "INVALID")
        self.assertEqual(error_count, 1)
        self.assertEqual(
            summary,
            "Test didn't complete. Possible timeout or crash. Last log lines:\n"
            "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
            "run_python_test.py --app all-devices-app\n"
            "Final result: FAIL",
        )

    def test_renders_endpoint_id_feature_and_event_location_tags(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            csv_file = tmp_path / "TC_Beta_summary.csv"
            notice = (
                "  Problem: ERROR\n"
                "  test_name: TC-IDM-10.2\n"
                "  Endpoint ID: 2\n"
                "  Feature: 0x01\n"
                "  Event: 0x00\n"
                "  problem: Unsupported element\n"
            )
            _write_summary_csv(csv_file, "TC_Beta (0 / 1) devices passed", [["fan", "FAIL", 1, "cmd fan", notice]])
            out_dir = tmp_path / "out"
            out_dir.mkdir()
            csv_to_html_report([str(csv_file)], "Tags", str(out_dir), "abc")
            rendered = (out_dir / "index.html").read_text(encoding="utf-8")

        self.assertIn('<span class="meta-tag">Endpoint ID: 2</span>', rendered)
        self.assertIn('<span class="meta-tag">Feature: 0x01</span>', rendered)
        self.assertIn('<span class="meta-tag">Event: 0x00</span>', rendered)

    def test_build_target_propagates_failure_and_honors_skip(self) -> None:
        with mock.patch("all_devices_conformance_report.subprocess.run") as run_mock:
            build_target("linux-x64-all-devices", skip_building=True)
        run_mock.assert_not_called()

        err = subprocess.CalledProcessError(2, "build")
        with (
            mock.patch("all_devices_conformance_report.subprocess.run", side_effect=err),
            self.assertRaises(subprocess.CalledProcessError),
        ):
            build_target("linux-x64-all-devices", skip_building=False)

    def test_build_target_skipped_when_app_path_given(self) -> None:
        with mock.patch("all_devices_conformance_report.subprocess.run") as run_mock:
            build_target("linux-x64-all-devices", skip_building=False, app_path="/path/to/all-devices-app")
        run_mock.assert_not_called()

    def test_find_executable_returns_app_binary_by_name(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            self.assertIsNone(find_executable(str(tmp_path / "missing")))

            # Other executables in the build output directory must not be picked up.
            for name in ("a-helper", "chip-tool", "zz-other"):
                (tmp_path / name).write_text("", encoding="utf-8")
                (tmp_path / name).chmod(0o755)
            self.assertIsNone(find_executable(str(tmp_path)))

            app = tmp_path / "all-devices-app"
            app.write_text("", encoding="utf-8")
            app.chmod(0o644)
            self.assertIsNone(find_executable(str(tmp_path)))

            app.chmod(0o755)
            self.assertEqual(find_executable(str(tmp_path)), str(app))

    def test_clear_stale_results_removes_only_top_level_logs_and_csvs(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            (tmp_path / "old.txt").write_text("log", encoding="utf-8")
            (tmp_path / "old_summary.csv").write_text("csv", encoding="utf-8")
            (tmp_path / "keep.html").write_text("html", encoding="utf-8")
            subdir = tmp_path / "publish"
            subdir.mkdir()
            (subdir / "nested.csv").write_text("nested", encoding="utf-8")

            clear_stale_results(str(tmp_path))

            self.assertFalse((tmp_path / "old.txt").exists())
            self.assertFalse((tmp_path / "old_summary.csv").exists())
            self.assertTrue((tmp_path / "keep.html").exists())
            self.assertTrue((subdir / "nested.csv").exists())

    def test_generate_csv_summaries_returns_only_written_paths(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            stale_csv = tmp_path / "stale_summary.csv"
            stale_csv.write_text("stale", encoding="utf-8")

            written = generate_csv_summaries({"TC_Beta": [["fan", "PASS", 0, "cmd", ""]]}, str(tmp_path))

            self.assertEqual(written, [str(tmp_path / "TC_Beta_summary.csv")])
            self.assertTrue(Path(written[0]).is_file())

    def test_record_missing_results_marks_crashed_empty_and_absent_invalid(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            (tmp_path / "TC_A_crashed.txt").write_text(
                "run_python_test.py --app app --device crashed\nSegmentation fault\n",
                encoding="utf-8",
            )
            (tmp_path / "TC_A_empty.txt").write_text("", encoding="utf-8")

            results: dict[str, list[list[str | int]]] = {
                "TC_A": [["ok-dev", "PASS", 0, "cmd ok", ""]],
            }
            record_missing_results(results, ["TC_A", "TC_B"], ["ok-dev", "crashed", "empty", "absent"], str(tmp_path))

        by_dev_a = {row[0]: row for row in results["TC_A"]}
        self.assertEqual(set(by_dev_a), {"ok-dev", "crashed", "empty", "absent"})
        self.assertEqual(by_dev_a["ok-dev"][1], "PASS")
        self.assertEqual(by_dev_a["crashed"][1:4], ["INVALID", 1, "run_python_test.py --app app --device crashed"])
        self.assertIn("Segmentation fault", str(by_dev_a["crashed"][4]))
        self.assertEqual(by_dev_a["empty"][1:3], ["INVALID", 1])
        self.assertIn("Log file was empty.", str(by_dev_a["empty"][4]))
        self.assertEqual(by_dev_a["absent"][1:3], ["INVALID", 1])
        self.assertIn("TC_A_absent.txt", str(by_dev_a["absent"][4]))

        # Entire suite with zero parsed logs still produces INVALID rows for all requested devices.
        self.assertEqual(len(results["TC_B"]), 4)
        self.assertTrue(all(row[1] == "INVALID" for row in results["TC_B"]))

    def test_parse_test_logs_keeps_assertion_failure_as_fail_without_double_count(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            assert_only = tmp_path / "TC_DeviceBasicComposition_bad-rev.txt"
            assert_only.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceBasicComposition.test_all\n"
                "run_python_test.py --app all-devices-app --device bad-rev\n"
                "[2026-12-14][TEST][STDOUT]mobly.signals.TestFailure: Details=Revision is less than 1, Extras=None\n"
                "Final result: FAIL !\n",
                encoding="utf-8",
            )
            with_problem = tmp_path / "TC_DeviceConformance_fan.txt"
            with_problem.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                "run_python_test.py --app all-devices-app --device fan\n"
                "[2026-12-14][TEST][STDOUT]Problem: ProblemSeverity.ERROR\n"
                "[2026-12-14][TEST][STDOUT]  problem: Extra cluster\n"
                + "[2026-12-14][TEST][STDOUT]  context line\n" * 8
                + "[2026-12-14][TEST][STDOUT]mobly.signals.TestFailure: Details=Problems with conformance, Extras=None\n"
                "Final result: FAIL !\n",
                encoding="utf-8",
            )
            results = parse_test_logs([str(assert_only), str(with_problem)])

        device, status, error_count, _, summary = results["TC_DeviceBasicComposition"][0]
        self.assertEqual((device, status, error_count), ("bad-rev", "FAIL", 1))
        self.assertEqual(summary, "Revision is less than 1")

        device, status, error_count, _, summary = results["TC_DeviceConformance"][0]
        self.assertEqual((device, status, error_count), ("fan", "FAIL", 1))
        self.assertIn("Extra cluster", str(summary))
        self.assertNotIn("Problems with conformance", str(summary))

    def test_runner_failure_after_pass_becomes_invalid_without_changing_fail(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)

            def fake_run(cmd, **kwargs):
                kwargs["stdout"].write(
                    b"01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                    b"run_python_test.py --app all-devices-app --device light\n"
                    b"Final result: PASS !\n"
                    b"shutdown error"
                )
                return subprocess.CompletedProcess(cmd, 137)

            with mock.patch("all_devices_conformance_report.subprocess.run", side_effect=fake_run):
                run_tests(["TC_DeviceConformance"], "/app", ["light"], str(tmp_path), skip_testing=False)

            subproc_only = tmp_path / "TC_DeviceConformance_switch.txt"
            subproc_only.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                "run_python_test.py --app all-devices-app --device switch\n"
                "Final result: PASS !\n"
                "2026-12-14 __main__[1] ERROR SUBPROCESS failure:\n",
                encoding="utf-8",
            )
            real_fail = tmp_path / "TC_DeviceConformance_fan.txt"
            real_fail.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                "run_python_test.py --app all-devices-app --device fan\n"
                "Problem: ProblemSeverity.ERROR\n"
                "  problem: Extra cluster\n"
                "Final result: FAIL !\n"
                "2026-12-14 __main__[1] ERROR SUBPROCESS failure:\n"
                "RUNNER_EXIT_CODE=1\n",
                encoding="utf-8",
            )

            results = parse_test_logs([
                str(tmp_path / "TC_DeviceConformance_light.txt"),
                str(subproc_only),
                str(real_fail),
            ])

        by_dev = {row[0]: row for row in results["TC_DeviceConformance"]}
        self.assertEqual(by_dev["light"][1:3], ["INVALID", 1])
        self.assertIn("runner exited with code 137", str(by_dev["light"][4]))
        self.assertIn("shutdown error", str(by_dev["light"][4]))
        self.assertEqual(by_dev["switch"][1:3], ["INVALID", 1])
        self.assertIn("SUBPROCESS failure", str(by_dev["switch"][4]))
        self.assertEqual(by_dev["fan"][1:3], ["FAIL", 1])

    def test_abnormal_exit_after_conformance_fail_becomes_invalid(self) -> None:
        header = (
            "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
            "run_python_test.py --app all-devices-app --device {}\n"
            "Problem: ProblemSeverity.ERROR\n"
            "  problem: Extra cluster\n"
            "Final result: FAIL !\n"
        )
        runner_tail = (
            "2026-12-14 __main__[1] ERROR SUBPROCESS failure:\n"
            "2026-12-14 __main__[1] ERROR   TEST SCRIPT: {} (['python3', 'TC_DeviceConformance.py'])\n"
            "2026-12-14 __main__[1] ERROR   APP:         {} (['all-devices-app'])\n"
        )
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            logs = {
                "normal": header.format("normal") + runner_tail.format(1, 0) + "RUNNER_EXIT_CODE=1\n",
                "app-crash": header.format("app-crash") + runner_tail.format(1, -11) + "RUNNER_EXIT_CODE=1\n",
                "timeout": header.format("timeout") + runner_tail.format(-1, 0) + "RUNNER_EXIT_CODE=255\n",
                "killed": header.format("killed") + "RUNNER_EXIT_CODE=137\n",
            }
            paths = []
            for device, text in logs.items():
                path = tmp_path / f"TC_DeviceConformance_{device}.txt"
                path.write_text(text, encoding="utf-8")
                paths.append(str(path))
            results = parse_test_logs(paths)

        by_dev = {row[0]: row for row in results["TC_DeviceConformance"]}
        self.assertEqual(by_dev["normal"][1:3], ["FAIL", 1])
        for device, reason in (("app-crash", "app exited with code -11"),
                               ("timeout", "test script exited with code -1"),
                               ("killed", "runner exited with code 137")):
            with self.subTest(device=device):
                self.assertEqual(by_dev[device][1:3], ["INVALID", 2])
                self.assertIn("Extra cluster", str(by_dev[device][4]))
                self.assertIn(f"Test reported FAIL, but {reason}.", str(by_dev[device][4]))

    def test_mobly_test_errors_make_run_invalid(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            with_error = tmp_path / "TC_DeviceConformance_fan.txt"
            with_error.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                "run_python_test.py --app all-devices-app --device fan\n"
                "Problem: ProblemSeverity.ERROR\n"
                "  problem: Extra cluster\n"
                "Test results: Error 1, Executed 6, Failed 1, Passed 4, Requested 6, Skipped 0\n"
                "Final result: FAIL !\n",
                encoding="utf-8",
            )
            assertion_and_error = tmp_path / "TC_DeviceBasicComposition_fan.txt"
            assertion_and_error.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceBasicComposition.test_all\n"
                "run_python_test.py --app all-devices-app --device fan\n"
                "mobly.signals.TestFailure: Details=Revision is less than 1, Extras=None\n"
                "Test results: Error 2, Executed 6, Failed 1, Passed 3, Requested 6, Skipped 0\n"
                "Final result: FAIL !\n",
                encoding="utf-8",
            )
            no_error = tmp_path / "TC_DeviceConformance_light.txt"
            no_error.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                "run_python_test.py --app all-devices-app --device light\n"
                "Problem: ProblemSeverity.ERROR\n"
                "  problem: Extra cluster\n"
                "Test results: Error 0, Executed 6, Failed 1, Passed 5, Requested 6, Skipped 0\n"
                "Final result: FAIL !\n",
                encoding="utf-8",
            )
            results = parse_test_logs([str(with_error), str(assertion_and_error), str(no_error)])

        conformance = {row[0]: row for row in results["TC_DeviceConformance"]}
        self.assertEqual(conformance["fan"][1:3], ["INVALID", 2])
        self.assertIn("Extra cluster", str(conformance["fan"][4]))
        self.assertIn("Test reported FAIL, but mobly reported 1 test error(s).", str(conformance["fan"][4]))
        self.assertEqual(conformance["light"][1:3], ["FAIL", 1])

        device, status, error_count, _, summary = results["TC_DeviceBasicComposition"][0]
        self.assertEqual((device, status, error_count), ("fan", "INVALID", 2))
        self.assertIn("Revision is less than 1", str(summary))
        self.assertIn("mobly reported 2 test error(s)", str(summary))

    def test_report_shows_invalid_reason_next_to_problems(self) -> None:
        prefix = "[2026-12-14][TEST][STDOUT]"
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            log_path = tmp_path / "TC_DeviceConformance_fan.txt"
            log_path.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                "run_python_test.py --app all-devices-app --device fan\n"
                f"{prefix}Problem: ProblemSeverity.ERROR\n"
                f"{prefix}    test_name: Conformance test\n"
                f"{prefix}    location: Cluster 0x0202\n"
                f"{prefix}    problem: Extra cluster\n"
                "Test results: Error 1, Executed 6, Failed 1, Passed 4, Requested 6, Skipped 0\n"
                "Final result: FAIL !\n",
                encoding="utf-8",
            )
            results = parse_test_logs([str(log_path)])
            csv_paths = generate_csv_summaries(results, str(tmp_path))
            csv_to_html_report(csv_paths, "Report", str(tmp_path), "sha")
            html = (tmp_path / "index.html").read_text(encoding="utf-8")

        self.assertEqual(results["TC_DeviceConformance"][0][1], "INVALID")
        self.assertIn("Extra cluster", html)
        self.assertIn("Test reported FAIL, but mobly reported 1 test error(s).", html)

    def test_log_without_final_result_is_invalid(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            log_path = Path(tmp) / "TC_DeviceConformance_light.txt"
            log_path.write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                "run_python_test.py --app all-devices-app --device light\n"
                "Test results: Error 0, Executed 6, Failed 0, Passed 6, Requested 6, Skipped 0\n"
                "Shutting down the stack\n",
                encoding="utf-8",
            )
            results = parse_test_logs([str(log_path)])

        device, status, error_count, _, summary = results["TC_DeviceConformance"][0]
        self.assertEqual((device, status, error_count), ("light", "INVALID", 1))
        self.assertIn("no final result", str(summary))
        self.assertIn("Shutting down the stack", str(summary))

    def test_partial_report_covers_requested_matrix_and_says_it_is_partial(self) -> None:
        results: dict[str, list[list[str | int]]] = {"TC_A": [["light", "PASS", 0, "cmd", ""]]}
        snapshot = {name: list(rows) for name, rows in results.items()}
        added = add_not_run_results(snapshot, ["TC_A", "TC_B"], ["fan", "light"])

        self.assertEqual(added, 3)
        self.assertEqual(results, {"TC_A": [["light", "PASS", 0, "cmd", ""]]})
        self.assertEqual([row[:2] for row in snapshot["TC_A"]], [["fan", "INVALID"], ["light", "PASS"]])
        self.assertEqual(snapshot["TC_A"][0][4], NOT_RUN_MESSAGE)
        self.assertEqual(len(snapshot["TC_B"]), 2)

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            csv_paths = generate_csv_summaries(snapshot, str(tmp_path))
            titles = {Path(p).name: Path(p).read_text(encoding="utf-8").splitlines()[0] for p in csv_paths}
            out_dir = tmp_path / "publish"
            out_dir.mkdir()
            csv_to_html_report(csv_paths, "Report", str(out_dir), "sha", status_note="Partial report: 3 of 4 runs not run")
            html = (out_dir / "index.html").read_text(encoding="utf-8")

        self.assertEqual(titles["TC_A_summary.csv"], "TC_A (1 / 2) devices passed; 1 not run (partial report)")
        self.assertEqual(titles["TC_B_summary.csv"], "TC_B (0 / 2) devices passed; 2 not run (partial report)")
        self.assertIn("Partial report: 3 of 4 runs not run", html)

    def test_report_before_first_run_lists_every_run_as_not_run(self) -> None:
        snapshot: dict[str, list[list[str | int]]] = {}
        self.assertEqual(add_not_run_results(snapshot, ["TC_A"], ["fan", "light"]), 2)

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            csv_paths = generate_csv_summaries(snapshot, str(tmp_path))
            title = Path(csv_paths[0]).read_text(encoding="utf-8").splitlines()[0]
            csv_to_html_report(csv_paths, "Report", str(tmp_path), "sha", status_note="Partial report: 2 of 2 runs not run")
            html = (tmp_path / "index.html").read_text(encoding="utf-8")

        self.assertEqual(title, "TC_A (0 / 2) devices passed; 2 not run (partial report)")
        self.assertIn("Partial report: 2 of 2 runs not run", html)

    def test_complete_report_has_no_partial_marker(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            csv_paths = generate_csv_summaries({"TC_A": [["light", "PASS", 0, "cmd", ""]]}, str(tmp_path))
            csv_to_html_report(csv_paths, "Report", str(tmp_path), "sha")
            title = Path(csv_paths[0]).read_text(encoding="utf-8").splitlines()[0]
            html = (tmp_path / "index.html").read_text(encoding="utf-8")

        self.assertEqual(title, "TC_A (1 / 1) devices passed")
        self.assertNotIn("Partial report", html)
        self.assertNotIn("meta-chip--partial\"", html)

    def test_report_dir_holds_html_and_csv_copies_without_temp_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            csv_paths = generate_csv_summaries({"TC_A": [["light", "PASS", 0, "cmd", ""]]}, str(tmp_path))
            out_dir = tmp_path / "publish"
            out_dir.mkdir()
            (out_dir / "index.html").write_text("old report", encoding="utf-8")
            csv_to_html_report(csv_paths, "Report", str(out_dir), "sha")

            names = sorted(p.name for p in out_dir.iterdir())
            csv_copy = (out_dir / "TC_A_summary.csv").read_text(encoding="utf-8")
            original_csv = Path(csv_paths[0]).read_text(encoding="utf-8")
            index_html = (out_dir / "index.html").read_text(encoding="utf-8")
            report_html = (out_dir / "conformance_report.html").read_text(encoding="utf-8")

        self.assertEqual(names, ["TC_A_summary.csv", "conformance_report.html", "index.html"])
        self.assertEqual(csv_copy, original_csv)
        self.assertEqual(index_html, report_html)
        self.assertNotEqual(index_html, "old report")

    def test_failed_report_write_keeps_previous_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            csv_paths = generate_csv_summaries({"TC_A": [["light", "PASS", 0, "cmd", ""]]}, str(tmp_path))
            out_dir = tmp_path / "publish"
            out_dir.mkdir()
            (out_dir / "index.html").write_text("old report", encoding="utf-8")

            real_replace = os.replace
            calls = []

            def replace_then_fail(src, dst):
                calls.append(dst)
                if len(calls) == 2:
                    raise OSError("disk full")
                real_replace(src, dst)

            with (mock.patch("all_devices_conformance_report.os.replace", side_effect=replace_then_fail),
                  self.assertRaises(OSError)):
                csv_to_html_report(csv_paths, "Report", str(out_dir), "sha")

            leftovers = [p.name for p in out_dir.iterdir() if p.name.endswith(".tmp")]
            index_html = (out_dir / "index.html").read_text(encoding="utf-8")

        self.assertEqual(leftovers, [])
        self.assertEqual(index_html, "old report")

    def test_skip_testing_reuse_restores_invalid_rows_for_saved_logs(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            (tmp_path / "TC_DeviceConformance_light.txt").write_text(
                "01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                "run_python_test.py --app all-devices-app --device light\n"
                "Final result: PASS !\n",
                encoding="utf-8",
            )
            (tmp_path / "TC_DeviceConformance_crashed.txt").write_text(
                "run_python_test.py --app app --device crashed\nSegmentation fault\n", encoding="utf-8")
            (tmp_path / "TC_DeviceConformance_empty.txt").write_text("", encoding="utf-8")
            (tmp_path / "TC_Other_fan.txt").write_text("", encoding="utf-8")
            test_logs = [str(p) for p in tmp_path.glob("*.txt")]

            devices_by_test = devices_by_test_from_logs(test_logs, ["TC_DeviceBasicComposition", "TC_DeviceConformance"])
            results = parse_test_logs(test_logs)
            for test_name, devices in devices_by_test.items():
                record_missing_results(results, [test_name], devices, str(tmp_path))

        self.assertEqual(devices_by_test, {"TC_DeviceConformance": ["crashed", "empty", "light"]})
        by_dev = {row[0]: row[1] for row in results["TC_DeviceConformance"]}
        self.assertEqual(by_dev, {"crashed": "INVALID", "empty": "INVALID", "light": "PASS"})
        self.assertNotIn("TC_DeviceBasicComposition", results)

    def test_partial_results_after_each_run_omit_pending_runs(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)

            def fake_run(cmd, **kwargs):
                if "--device light" in cmd:
                    kwargs["stdout"].write(
                        b"01-01 00:00:00 INFO Executing TC_DeviceConformance.test_all\n"
                        b"run_python_test.py --app all-devices-app --device light\n"
                        b"Final result: PASS !\n"
                    )
                    return subprocess.CompletedProcess(cmd, 0)
                kwargs["stdout"].write(b"Segmentation fault\n")
                return subprocess.CompletedProcess(cmd, 139)

            results: dict[str, list[list[str | int]]] = {}
            csv_snapshots: list[list[list[str]]] = []

            def on_run_complete(test_name: str, device_type: str) -> None:
                add_run_result(results, test_name, device_type, str(tmp_path))
                (csv_path,) = generate_csv_summaries(results, str(tmp_path))
                with open(csv_path, newline="") as f:
                    csv_snapshots.append(list(csv.reader(f)))

            with mock.patch("all_devices_conformance_report.subprocess.run", side_effect=fake_run):
                run_tests(["TC_DeviceConformance"], "/app", ["light", "fan"], str(tmp_path),
                          skip_testing=False, on_run_complete=on_run_complete)

        self.assertEqual(len(csv_snapshots), 2)
        after_light, after_fan = csv_snapshots
        # "fan" has not run yet, so the partial summary must not list it as INVALID.
        self.assertEqual(after_light[0], ["TC_DeviceConformance (1 / 1) devices passed"])
        self.assertEqual([row[:2] for row in after_light[2:]], [["light", "PASS"]])
        self.assertEqual(after_fan[0], ["TC_DeviceConformance (1 / 2) devices passed"])
        self.assertEqual([row[:2] for row in after_fan[2:]], [["fan", "INVALID"], ["light", "PASS"]])

    def test_count_invalid_results_ignores_pass_and_fail(self) -> None:
        self.assertEqual(count_invalid_results({}), 0)
        self.assertEqual(count_invalid_results({
            "TC_A": [["light", "PASS", 0, "cmd", ""], ["fan", "FAIL", 3, "cmd", "Extra cluster"]],
        }), 0)
        self.assertEqual(count_invalid_results({
            "TC_A": [["light", "INVALID", 1, "cmd", "crash"], ["fan", "FAIL", 3, "cmd", ""]],
            "TC_B": [["light", "INVALID", 1, "", "no log"], ["fan", "PASS", 0, "cmd", ""]],
        }), 2)

    def test_extract_data_model_versions_deduplicates_and_ignores_helper_xml_loads(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            log_a = tmp_path / "TC_DeviceConformance_light.txt"
            log_a.write_text(
                "INFO Reading XML clusters from Path('.../data_model/1.6/allfiles.zip', 'clusters/')\n"
                "INFO -- Running tests against Specification version 1.7\n"
                "INFO Reading XML clusters from Path('.../data_model/1.5/allfiles.zip', 'clusters/')\n",
                encoding="utf-8",
            )
            log_b = tmp_path / "TC_DeviceConformance_fan.txt"
            log_b.write_text(
                "INFO -- Running tests against Specification version 1.6\r\n"
                "INFO -- Running tests against Specification version 1.7\n",
                encoding="utf-8",
            )
            log_empty = tmp_path / "TC_DeviceConformance_crash.txt"
            log_empty.write_text("Segmentation fault\n", encoding="utf-8")
            missing = tmp_path / "does_not_exist.txt"

            versions = extract_data_model_versions([str(log_a), str(log_b), str(log_empty), str(missing)])

        self.assertEqual(versions, ["1.6", "1.7"])

    def test_spec_version_pattern_matches_basic_composition_log(self) -> None:
        source = (
            REPO_ROOT / "src" / "python_testing" / "matter_testing_infrastructure"
            / "matter" / "testing" / "basic_composition.py"
        ).read_text(encoding="utf-8")
        self.assertIn('"-- Running tests against Specification version %s"', source)
        match = SPEC_VERSION_PATTERN.search("INFO -- Running tests against Specification version 1.7")
        self.assertIsNotNone(match)
        assert match is not None
        self.assertEqual(match.group(1), "1.7")

    def test_report_includes_and_escapes_data_model_versions(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            csv_paths = generate_csv_summaries(
                {"TC_DeviceConformance": [["fan", "PASS", 0, "cmd", ""]]},
                str(tmp_path),
                data_model_versions=["1.7", "1.7.1"],
            )
            with open(csv_paths[0], newline="", encoding="utf-8") as f:
                title_row = next(csv.reader(f))
            self.assertEqual(title_row, ["TC_DeviceConformance (1 / 1) devices passed (data model 1.7, 1.7.1)"])

            out_dir = tmp_path / "out"
            out_dir.mkdir()
            csv_to_html_report(csv_paths, "Report", str(out_dir), "abc123", data_model_versions=["1.7", "<1.8>"])
            rendered = (out_dir / "index.html").read_text(encoding="utf-8")
            self.assertIn('data-suite-tab="TC_DeviceConformance"', rendered)
            self.assertIn('<span class="meta-chip">Data model: <strong>1.7, &lt;1.8&gt;</strong></span>', rendered)

            out_empty = tmp_path / "out_empty"
            out_empty.mkdir()
            csv_to_html_report(csv_paths, "Report", str(out_empty), "abc123")
            self.assertNotIn("Data model:", (out_empty / "index.html").read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
