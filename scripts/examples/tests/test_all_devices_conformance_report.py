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
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))

# pylint: disable=wrong-import-position
from all_devices_conformance_report import csv_to_html_report, discover_devices, parse_test_logs  # noqa: E402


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
        self.assertIn("Test didn't complete. Possible timeout or crash. Last log lines:\n", summary)
        self.assertIn("Final result: FAIL", summary)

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


if __name__ == "__main__":
    unittest.main()
