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

import argparse
import contextlib
import csv
import glob
import io
import os
import re
import subprocess
import tempfile
from collections.abc import Callable, Iterable, Sequence
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

import jinja2

# Constants for default values
DEFAULT_TARGET = "linux-x64-all-devices-no-ble-clang-boringssl"
APP_BINARY_NAME = "all-devices-app"

# Custom --device CLI arguments for device types that require parent/composite topology.
DEVICE_APP_ARGS: dict[str, str] = {
    "bridged-node": "--device aggregator:1 --device bridged-node:2,parent=1",
}

DEFAULT_TESTS = ["TC_DeviceBasicComposition", "TC_DeviceConformance"]
DEFAULT_PYTHON_ENV = "out/python_env"
TMP_RESULTS_DIR = "/tmp/all_devices_conformance_report"
OUT_DIR = "./out"
TEST_COMMAND = "scripts/run_in_python_env.sh {} './scripts/tests/run_python_test.py --app {} --factory-reset --app-args \"{} --trace-to json:log\" --script src/python_testing/{}.py --script-args \"--qr-code MT:-24J0AFN00KA0648G00 --bool-arg ignore_in_progress_test_event_only_disallowed_for_certification_and_sve:True allow_provisional_test_event_and_sve_only_disallowed_for_certification:True\"'"
BUILD_COMMAND = "python3 scripts/build/build_examples.py --ninja-jobs {} --target {} build"
NINJA_JOBS = max((os.cpu_count() or 1) - 2, 1)  # Limit # of jobs to avoid using too much CPU and RAM
TEMPLATES_DIR = Path(__file__).resolve().parent / "templates"
REPORT_TEMPLATE_NAME = "all_devices_conformance_report.html.jinja"
REPORT_PAGE_TITLE = "Matter SDK All-Devices-App Conformance Report"
RUNNER_EXIT_MARKER = "RUNNER_EXIT_CODE="
NOT_RUN_MESSAGE = "Not run: the report was written before the run reached this test."
SPEC_VERSION_PATTERN = re.compile(r"-- Running tests against Specification version (\S+)")
MOBLY_RESULTS_PATTERN = re.compile(r"Test results:\s*Error\s+(\d+),")
# run_python_test.py prints these exit codes after its "SUBPROCESS failure:" line.
SCRIPT_EXIT_PATTERN = re.compile(r"\bTEST SCRIPT:\s+(-?\d+)")
APP_EXIT_PATTERN = re.compile(r"\bAPP:\s+(-?\d+)")


def find_executable(directory: str) -> str | None:
    """
    Look for the all-devices-app binary in the target output directory.

    Args:
      directory: The target output directory to search.

    Returns:
      Path to the APP_BINARY_NAME executable in the directory, or None if it is missing or not executable.
    """
    filepath = os.path.join(directory, APP_BINARY_NAME)
    if os.path.isfile(filepath) and os.access(filepath, os.X_OK):
        return filepath
    return None


def discover_devices(executable_path: str) -> list[str]:
    """
    Query the all-devices-app binary's --help output for supported device types.

    Args:
      executable_path: Path to the all-devices-app executable.

    Returns:
      List of canonical device type names, excluding the '*' wildcard.
    """
    result = subprocess.run([executable_path, "--help"], capture_output=True, text=True, check=True)
    match = re.search(r"^\s*--device\s+<([^>]+)>", result.stdout, re.MULTILINE)
    if not match:
        raise RuntimeError(f"Could not find '--device <...>' option in {executable_path} --help output")

    devices = [name.strip() for name in match.group(1).split("|") if name.strip() and name.strip() != "*"]
    if not devices:
        raise RuntimeError(f"No device types found in {executable_path} --help output")

    return devices


def extract_data_model_versions(test_log_paths: Iterable[str]) -> list[str]:
    """
    Extract sorted unique data model versions reported by build_spec_xmls() across test logs.

    Reads the Specification version line logged by BasicCompositionTests rather than raw XML
    load paths, which also include fixed helper versions (such as 1.5 closure checks).
    """
    versions: set[str] = set()
    for test_log_path in test_log_paths:
        try:
            with open(test_log_path, errors="replace") as f:
                for line in f:
                    match = SPEC_VERSION_PATTERN.search(line)
                    if match:
                        versions.add(match.group(1))
        except FileNotFoundError:
            continue
    return sorted(versions)


def parse_test_logs(test_log_paths: list[str]) -> dict[str, list[list[str | int]]]:
    """
    Analyze test output files and return a dictionary summarizing each test.

    Args:
      test_log_paths: A list of paths to test output files.

    Returns:
      A dictionary where keys are test names and values are lists of results.
      Each result is a list: [device_type, test_pass_fail, error_count, test_cmd, error_summary].
    """
    all_tests_results: dict[str, list[list[str | int]]] = {}
    for test_log_path in sorted(test_log_paths):
        print(f"  Parsing {test_log_path}")
        try:
            with open(test_log_path, errors="replace") as f:
                output_lines = f.readlines()
        except FileNotFoundError:
            print(f"Result file not found {test_log_path}. Skipping...")
            continue

        device_type = ""
        test_pass_fail = ""
        failures = []
        assertion_failures: list[str] = []
        subprocess_failed = False
        runner_exit_code: int | None = None
        script_exit_code: int | None = None
        app_exit_code: int | None = None
        mobly_error_count = 0
        mobly_summary_seen = False
        test_name_from_log = ""
        test_cmd = ""

        # Use a for loop with enumerate for easier line processing
        for i, line in enumerate(output_lines):
            if not test_name_from_log and "INFO Executing " in line:
                test_name_from_log = line.split("INFO Executing ")[1].split()[0].strip("'\"").split(".")[0]
                all_tests_results.setdefault(test_name_from_log, [])
                basename = os.path.splitext(os.path.basename(test_log_path))[0]
                prefix = f"{test_name_from_log}_"
                if basename.startswith(prefix):
                    device_type = basename[len(prefix):]

            if not device_type and "--device " in line:
                matches = re.findall(r"--device\s+([^\s\"':,]+)", line)
                if matches:
                    device_type = matches[-1]

            if "Final result: " in line:
                test_pass_fail = line.split("Final result: ")[1].split()[0]
            elif results_match := MOBLY_RESULTS_PATTERN.search(line):
                mobly_error_count = int(results_match.group(1))
                mobly_summary_seen = True

            if not test_cmd and "run_python_test.py" in line:
                test_cmd = "run_python_test.py " + line.split("run_python_test.py")[1].strip()

            if "Problem: ProblemSeverity.ERROR" in line or "Problem: ERROR" in line:
                error_details = "\n".join(
                    ["  " + re.sub(r"^\[.*?\]\[.*?\]\[.*?\]", "", error_line).strip() for error_line in output_lines[i:i+8]]
                )
                failures.append(error_details + "\n")

            if "mobly.signals.TestFailure:" in line:
                failure_match = re.search(r"mobly\.signals\.TestFailure:\s*Details=(.*)", line.rstrip("\r\n"))
                if failure_match:
                    detail = re.sub(r",\s*Extras=None$", "", failure_match.group(1).strip())
                    assertion_failures.append(detail or "TestFailure")

            if "SUBPROCESS failure:" in line:
                subprocess_failed = True
            elif subprocess_failed and (script_match := SCRIPT_EXIT_PATTERN.search(line)):
                script_exit_code = int(script_match.group(1))
            elif subprocess_failed and (app_match := APP_EXIT_PATTERN.search(line)):
                app_exit_code = int(app_match.group(1))

            if line.startswith(RUNNER_EXIT_MARKER):
                exit_val = line[len(RUNNER_EXIT_MARKER):].strip()
                if re.fullmatch(r"-?\d+", exit_val):
                    runner_exit_code = int(exit_val)

        # Mobly logs its summary before the framework shuts down the stack and logs the final result.
        if not test_pass_fail and mobly_summary_seen:
            failures.insert(0, "Test logged the mobly summary but no final result; the run did not finish. Last log lines:\n" +
                            "".join(output_lines[-100:]).rstrip())
            test_pass_fail = "INVALID"

        if not all([device_type, test_pass_fail, test_name_from_log]):
            print("Invalid test output file, couldn't parse it. Skipping...")
            continue

        if test_pass_fail == "FAIL" and not failures:
            if assertion_failures:
                failures.extend(assertion_failures)
            else:
                last_log_lines = output_lines[-100:]
                failures.append("Test didn't complete. Possible timeout or crash. Last log lines:\n" +
                                "".join(last_log_lines).rstrip())
                test_pass_fail = "INVALID"

        if test_pass_fail != "INVALID":
            reasons = []
            if mobly_error_count:
                reasons.append(f"mobly reported {mobly_error_count} test error(s)")
            exit_reason = _abnormal_exit_reason(test_pass_fail, subprocess_failed, runner_exit_code,
                                                script_exit_code, app_exit_code)
            if exit_reason:
                reasons.append(exit_reason)
            if reasons:
                # The INVALID reason goes before the problem blocks: text after a problem block is read as part of it.
                failures.insert(0, f"Test reported {test_pass_fail}, but {' and '.join(reasons)}. Last log lines:\n" +
                                "".join(output_lines[-100:]).rstrip())
                test_pass_fail = "INVALID"

        print(f"\t{device_type}\t{test_pass_fail}\t{len(failures)} errors.")
        all_tests_results[test_name_from_log].append(
            [device_type, test_pass_fail, len(failures), test_cmd, "\n".join(failures)]
        )

    return all_tests_results


def _abnormal_exit_reason(
    result: str,
    subprocess_failed: bool,
    runner_exit_code: int | None,
    script_exit_code: int | None,
    app_exit_code: int | None,
) -> str | None:
    """
    Return why the runner exit is not explained by the test result, or None.

    A conformance FAIL makes the test script exit with 1 while the app exits with 0. Any other
    combination means the run itself broke: app crash or ASAN report, killed or timed-out script.
    """
    if app_exit_code:
        return f"app exited with code {app_exit_code}"
    expected_codes = (0,) if result == "PASS" else (0, 1)
    if script_exit_code is not None and script_exit_code not in expected_codes:
        return f"test script exited with code {script_exit_code}"
    if runner_exit_code is not None and runner_exit_code not in expected_codes:
        return f"runner exited with code {runner_exit_code}"
    if result == "PASS" and subprocess_failed:
        return "runner reported SUBPROCESS failure"
    return None


def devices_by_test_from_logs(test_logs: Iterable[str], tests: list[str]) -> dict[str, list[str]]:
    """Map each requested test to the device types that have a saved log for it."""
    devices: dict[str, list[str]] = {}
    for path in sorted(test_logs):
        basename = os.path.splitext(os.path.basename(path))[0]
        for test_name in tests:
            prefix = f"{test_name}_"
            if basename.startswith(prefix):
                devices.setdefault(test_name, []).append(basename[len(prefix):])
    return devices


def clear_stale_results(results_dir: str) -> None:
    """Remove prior .txt logs and .csv summaries before a fresh test run."""
    for pattern in ("*.txt", "*.csv"):
        for path in glob.glob(os.path.join(results_dir, pattern)):
            if os.path.isfile(path):
                os.remove(path)


def record_missing_results(
    results: dict[str, list[list[str | int]]],
    tests: list[str],
    devices: list[str],
    results_dir: str,
) -> None:
    """Record any requested (test, device) pair missing from parsed results as INVALID."""
    for test_name in tests:
        rows = results.setdefault(test_name, [])
        seen_devices = {str(row[0]) for row in rows if row}
        for device_type in devices:
            if device_type in seen_devices:
                continue
            log_path = os.path.join(results_dir, f"{test_name}_{device_type}.txt")
            test_cmd = ""
            if os.path.isfile(log_path):
                with open(log_path, errors="replace") as f:
                    lines = f.readlines()
                for line in lines:
                    if "run_python_test.py" in line:
                        test_cmd = "run_python_test.py " + line.split("run_python_test.py", 1)[1].strip()
                        break
                tail = "".join(lines[-100:]).strip()
                suffix = f" Last log lines:\n{tail}" if tail else " Log file was empty."
                message = "Test produced no parseable result. Possible startup crash or timeout." + suffix
            else:
                message = f"Test did not produce a log file ({os.path.basename(log_path)})."
            print(f"\t{device_type}\tINVALID\t1 errors (missing/unparseable result).")
            rows.append([device_type, "INVALID", 1, test_cmd, message])
            seen_devices.add(device_type)
        rows.sort(key=lambda row: str(row[0]))


def count_invalid_results(results: dict[str, list[list[str | int]]]) -> int:
    """
    Count INVALID rows across all tests.

    INVALID means the run itself broke (crash, timeout, missing or unparseable log, runner
    failure), so the script exits non-zero on any of them. FAIL rows are known conformance
    problems that the report tracks and do not affect the exit code.
    """
    return sum(1 for rows in results.values() for row in rows if len(row) > 1 and row[1] == "INVALID")


def run_tests(
    tests: list[str],
    executable_path: str | None,
    devices: list[str],
    tmp_results_dir: str,
    skip_testing: bool,
    python_env: str = DEFAULT_PYTHON_ENV,
    on_run_complete: Callable[[str, str], None] | None = None,
) -> None:
    """
    Runs tests against all-devices-app for each specified device type.

    Args:
      tests: A list of test names to run.
      executable_path: Path to the all-devices-app executable file.
      devices: A list of device types to pass via --device.
      tmp_results_dir: Directory to store test output.
      skip_testing: Flag to skip test execution.
      python_env: Path to the Python virtual environment directory.
      on_run_complete: Called with (test_name, device_type) after each executed run, whatever its outcome.
    """
    for test_name in tests:
        for device_type in devices:
            if skip_testing:
                print(f"Testing {device_type} ...skipped")
                continue

            if not executable_path:
                print(f"Executable not found, cannot test {device_type}.")
                continue

            print(f"Testing {device_type} against {test_name}...")
            try:
                device_args = DEVICE_APP_ARGS.get(device_type, f"--device {device_type}")
                command = TEST_COMMAND.format(python_env, executable_path, device_args, test_name)
                test_output_path = os.path.join(tmp_results_dir, f"{test_name}_{device_type}.txt")
                with open(test_output_path, "wb") as f:
                    result = subprocess.run(command, shell=True, capture_output=False,
                                            text=False, stdout=f, stderr=subprocess.STDOUT)
                    if result.returncode != 0:
                        f.write(f"\n{RUNNER_EXIT_MARKER}{result.returncode}\n".encode("ascii"))
                    result.check_returncode()  # Raise an exception if the command returned a non-zero exit code
                    print(f"    - Test PASSED. Logs written to {test_output_path}")
            except subprocess.CalledProcessError as e:
                print(f"    - Test FAILED. Logs written to {test_output_path}: {e}")
            except Exception as e:
                print(f"Error running test for {device_type}: {e}")
            if on_run_complete:
                on_run_complete(test_name, device_type)


def add_run_result(
    results: dict[str, list[list[str | int]]],
    test_name: str,
    device_type: str,
    results_dir: str,
) -> None:
    """
    Parse the log of one executed (test, device) run and add its row to results.

    A run without a parseable result is added as INVALID. Only executed runs are added;
    add_not_run_results() adds the runs that have not executed yet.
    """
    for parsed_test_name, rows in parse_test_logs([os.path.join(results_dir, f"{test_name}_{device_type}.txt")]).items():
        results.setdefault(parsed_test_name, []).extend(rows)
    record_missing_results(results, [test_name], [device_type], results_dir)


def add_not_run_results(results: dict[str, list[list[str | int]]], tests: list[str], devices: list[str]) -> int:
    """
    Add an INVALID row with NOT_RUN_MESSAGE for each requested (test, device) pair missing from results.

    A report written while tests are running then covers the whole requested matrix, so a report
    left behind by an interrupted run does not look complete. Returns the number of rows added.
    """
    added = 0
    for test_name in tests:
        rows = results.setdefault(test_name, [])
        seen_devices = {str(row[0]) for row in rows if row}
        for device_type in devices:
            if device_type not in seen_devices:
                rows.append([device_type, "INVALID", 1, "", NOT_RUN_MESSAGE])
                added += 1
        rows.sort(key=lambda row: str(row[0]))
    return added


def _write_files_atomically(contents: dict[str, str]) -> None:
    """
    Write each path's content to a temporary file first, then move all of them into place.

    A reader of any path sees either its previous content or the new one, never a partial file.
    All content is written before the first move, so a run stopped while writing leaves the
    previous report; the moves themselves run back to back.
    """
    temp_paths: dict[str, str] = {}
    try:
        for path, content in contents.items():
            fd, temp_path = tempfile.mkstemp(dir=os.path.dirname(path) or ".", prefix=f".{os.path.basename(path)}.",
                                             suffix=".tmp")
            temp_paths[path] = temp_path
            with os.fdopen(fd, "w", encoding="utf-8", newline="") as f:
                f.write(content)
            os.chmod(temp_path, 0o644)
        for path, temp_path in temp_paths.items():
            os.replace(temp_path, path)
    finally:
        for temp_path in temp_paths.values():
            with contextlib.suppress(FileNotFoundError):
                os.remove(temp_path)


def build_target(target: str, skip_building: bool, app_path: str | None = None) -> None:
    """
    Builds the target using the specified build command.

    Args:
      target: Target name to build.
      skip_building: Flag to skip building.
      app_path: Explicit executable to test. When set, the target is not built.
    """
    if skip_building:
        print(f"Building: {target} ...skipped")
        return
    if app_path:
        print(f"Building: {target} ...skipped (using --app-path {app_path})")
        return

    command = BUILD_COMMAND.format(NINJA_JOBS, target)
    try:
        print(f"Building: {target}")
        print(command)
        subprocess.run(command, shell=True, capture_output=False, text=True, check=True)
    except subprocess.CalledProcessError as e:
        print(f"Error building {target} (exit code {e.returncode}).")
        raise
    except Exception as e:
        print(f"Error building {target}: {e}")
        raise


def generate_csv_summaries(
    all_tests_results_dict: dict[str, list[list[str | int]]],
    out_dir: str,
    data_model_versions: Sequence[str] = (),
) -> list[str]:
    """
    Generates CSV summaries of test results.

    Args:
      all_tests_results_dict: Dictionary of test results.
      out_dir: Directory to save CSV files.
      data_model_versions: Data model versions used during the test run, if detected.

    Returns:
      Paths to the generated CSV summary files.
    """
    contents: dict[str, str] = {}
    version_suffix = f" (data model {', '.join(data_model_versions)})" if data_model_versions else ""
    for test_name, test_results in all_tests_results_dict.items():
        csv_filename = os.path.join(out_dir, f"{test_name}_summary.csv")
        buffer = io.StringIO()
        writer = csv.writer(buffer)
        test_passed_count = sum(1 for result in test_results if result[1] == "PASS")
        not_run_count = sum(1 for result in test_results if len(result) > 4 and result[4] == NOT_RUN_MESSAGE)
        partial_suffix = f"; {not_run_count} not run (partial report)" if not_run_count else ""
        writer.writerow([f"{test_name} ({test_passed_count} / {len(test_results)}) devices passed{partial_suffix}{version_suffix}"])
        writer.writerow(["Device Type", "Result", "Errors", "Test Command", "Error Summary"])
        writer.writerows(test_results)
        contents[csv_filename] = buffer.getvalue()

    _write_files_atomically(contents)
    for csv_filename in contents:
        print("CSV test summary saved to " + csv_filename)
    return list(contents)


def _parse_error_blocks(raw_error: str) -> list[dict[str, object]]:
    """Parses raw error summary text into structured blocks for HTML rendering."""
    text = raw_error.strip()
    if not text:
        return []

    if "Problem: ERROR" not in text and "Problem: ProblemSeverity.ERROR" not in text:
        return [{"kind": "raw", "text": text}]

    chunks = re.split(r"(?=(?:^|\n)\s*Problem:\s*(?:ProblemSeverity\.)?ERROR\b)", text)
    parsed_blocks: list[dict[str, object]] = []
    for chunk in chunks:
        chunk = chunk.strip()
        if not chunk:
            continue
        fields: dict[str, str] = {}
        location_tags: list[str] = []
        extra_lines: list[str] = []
        for raw_line in chunk.splitlines():
            line = raw_line.strip()
            if not line or line.startswith("Problem:"):
                continue
            if ":" in line:
                key, val = line.split(":", 1)
                key_clean = key.strip()
                val_clean = val.strip().rstrip(",")
                if key_clean in ("location", "spec_location"):
                    if val_clean:
                        location_tags.append(f"{key_clean}: {val_clean}")
                elif key_clean in ("test_name", "problem"):
                    fields[key_clean] = val_clean
                elif key_clean in (
                    "Endpoint", "Endpoint ID", "DeviceType", "Cluster", "ClusterID",
                    "Attribute", "Command", "Feature", "Event",
                ):
                    if val_clean:
                        location_tags.append(f"{key_clean}: {val_clean}")
                else:
                    extra_lines.append(line)
            else:
                extra_lines.append(line)

        if not fields and not location_tags:
            parsed_blocks.append({"kind": "raw", "text": chunk})
        else:
            parsed_blocks.append({
                "kind": "structured",
                "test_name": fields.get("test_name", "Error"),
                "problem": fields.get("problem", "\n".join(extra_lines)),
                "tags": location_tags,
            })

    return parsed_blocks


@dataclass(frozen=True)
class _ErrorDetails:
    blocks: list[dict[str, object]]
    preview_kind: str
    preview_test_name: str
    preview_tag_hint: str
    preview_text: str
    is_open: bool


@dataclass(frozen=True)
class _SuiteSummary:
    name: str
    total: int
    passed: int
    failed: int
    invalid: int
    errors: int
    pass_pct: float
    fail_pct: float
    invalid_pct: float


@dataclass(frozen=True)
class _ReportRow:
    suite_name: str
    device_type: str
    result: str
    result_lower: str
    status_rank: int
    errors: int
    index: int
    search_blob: str
    error_details: _ErrorDetails | None
    test_cmd: str


def _make_suite_summary(name: str, total: int, passed: int, failed: int, invalid: int, errors: int) -> _SuiteSummary:
    def _pct(count: int) -> float:
        return (count / total * 100.0) if total else 0.0

    return _SuiteSummary(
        name=name,
        total=total,
        passed=passed,
        failed=failed,
        invalid=invalid,
        errors=errors,
        pass_pct=_pct(passed),
        fail_pct=_pct(failed),
        invalid_pct=_pct(invalid),
    )


def _build_error_details(raw_error: str, row_result: str) -> _ErrorDetails | None:
    """Builds structured error preview and card metadata for a table row."""
    blocks = _parse_error_blocks(raw_error)
    if not blocks:
        return None

    first = blocks[0]
    is_open = row_result in ("FAIL", "INVALID") and len(blocks) <= 2
    if first["kind"] == "structured":
        tag_hint = ""
        raw_tags = first.get("tags", [])
        if isinstance(raw_tags, list):
            for tag in raw_tags:
                tag_str = str(tag)
                if tag_str.startswith(("Cluster:", "ClusterID:", "DeviceType:")):
                    tag_hint = tag_str.split(":", 1)[1].strip()
                    break
        return _ErrorDetails(
            blocks=blocks,
            preview_kind="structured",
            preview_test_name=str(first["test_name"]),
            preview_tag_hint=tag_hint,
            preview_text=str(first["problem"]),
            is_open=is_open,
        )

    first_line = str(first["text"]).splitlines()[0]
    return _ErrorDetails(
        blocks=blocks,
        preview_kind="raw",
        preview_test_name="",
        preview_tag_hint="",
        preview_text=first_line,
        is_open=is_open,
    )


def csv_to_html_report(
    csv_file_paths: list[str],
    html_page_title: str,
    html_out_dir: str,
    sha: str,
    data_model_versions: Sequence[str] = (),
    status_note: str = "",
) -> None:
    """
    Generates a modern, interactive HTML report from CSV files.

    The HTML pages and copies of the CSV files are written to html_out_dir together, so the
    directory always holds one consistent report that can be published as is.

    Args:
      csv_file_paths: List of paths to CSV files.
      html_page_title: Title of the HTML report.
      html_out_dir: Directory to save the HTML report and the CSV copies.
      sha: SHA commit hash for the report.
      data_model_versions: Data model versions used during the test run, if detected.
      status_note: Shown in the report header when set, e.g. to mark a partial report.
    """
    now = datetime.now().strftime("%Y-%m-%d %H:%M:%S")

    suite_entries: list[tuple[_SuiteSummary, list[list[str]]]] = []
    csv_copies: dict[str, str] = {}
    for csv_file_path in sorted(csv_file_paths):
        with open(csv_file_path, encoding="utf-8", newline="") as csv_file:
            csv_text = csv_file.read()
        csv_copies[os.path.join(html_out_dir, os.path.basename(csv_file_path))] = csv_text
        reader = csv.reader(io.StringIO(csv_text, newline=""))
        title_row = next(reader, [""])
        next(reader, [])
        data = list(reader)

        table_title = title_row[0] if title_row else os.path.basename(csv_file_path)
        suite_name = table_title.split(" (")[0].strip() or os.path.splitext(os.path.basename(csv_file_path))[0]

        passed_count = sum(1 for row in data if len(row) > 1 and row[1] == "PASS")
        failed_count = sum(1 for row in data if len(row) > 1 and row[1] == "FAIL")
        invalid_count = sum(1 for row in data if len(row) > 1 and row[1] == "INVALID")
        total_errors = sum(int(row[2]) for row in data if len(row) > 2 and row[2].isdigit())

        summary = _make_suite_summary(suite_name, len(data), passed_count, failed_count, invalid_count, total_errors)
        suite_entries.append((summary, data))

    # Show suites with failures first so actionable issues appear immediately.
    suite_entries.sort(key=lambda entry: (-(entry[0].failed + entry[0].invalid), entry[0].name))
    suites = [summary for summary, _ in suite_entries]

    overall = _make_suite_summary(
        name="All Suites Combined",
        total=sum(s.total for s in suites),
        passed=sum(s.passed for s in suites),
        failed=sum(s.failed for s in suites),
        invalid=sum(s.invalid for s in suites),
        errors=sum(s.errors for s in suites),
    )

    unique_devices = {row[0] for _, rows in suite_entries for row in rows if row}

    report_rows: list[_ReportRow] = []
    for summary, rows in suite_entries:
        for row_idx, row in enumerate(rows):
            device_type = row[0] if len(row) > 0 else ""
            result = row[1] if len(row) > 1 else "UNKNOWN"
            errors_str = row[2] if len(row) > 2 else "0"
            errors_int = int(errors_str) if errors_str.isdigit() else 0
            test_cmd = row[3] if len(row) > 3 else ""
            error_summary = row[4] if len(row) > 4 else ""

            report_rows.append(
                _ReportRow(
                    suite_name=summary.name,
                    device_type=device_type,
                    result=result,
                    result_lower=result.lower(),
                    status_rank={"FAIL": 0, "INVALID": 1, "PASS": 2}.get(result, 3),
                    errors=errors_int,
                    index=row_idx,
                    search_blob=f"{summary.name} {device_type} {result} {error_summary}".lower(),
                    error_details=_build_error_details(error_summary, result),
                    test_cmd=test_cmd,
                )
            )

    env = jinja2.Environment(
        loader=jinja2.FileSystemLoader(TEMPLATES_DIR),
        autoescape=jinja2.select_autoescape(["html", "jinja"]),
        undefined=jinja2.StrictUndefined,
        trim_blocks=True,
        lstrip_blocks=True,
        keep_trailing_newline=True,
    )
    template = env.get_template(REPORT_TEMPLATE_NAME)
    html_report = template.render(
        page_title=html_page_title,
        generated_at=now,
        sha=sha,
        short_sha=sha[:12],
        unique_device_count=len(unique_devices),
        data_model_versions=list(data_model_versions),
        status_note=status_note,
        suites=suites,
        overall=overall,
        rows=report_rows,
        default_suite=suites[0].name if suites else "ALL",
    )

    html_files = {os.path.join(html_out_dir, filename): html_report for filename in ("conformance_report.html", "index.html")}
    _write_files_atomically({**html_files, **csv_copies})
    for html_file in html_files:
        print("Saved HTML report to " + html_file)


def get_git_revision_hash() -> str:
    return subprocess.check_output(['git', 'rev-parse', 'HEAD']).decode('ascii').strip()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="Build all-devices-app, run conformance tests for device types and generate an HTML report.",
        epilog="Each test run passes --factory-reset to run_python_test.py, which removes all Matter state in /tmp "
               "(chip*, repl*). Do not run this script next to other Matter apps or tests on the same machine, "
               "or next to another instance of it: both use the same results directory.",
    )
    parser.add_argument(
        "--test-name",
        help="Override the default tests with a specific test name."
    )
    parser.add_argument(
        "--target-name",
        default=DEFAULT_TARGET,
        help="Override the default all-devices-app build target."
    )
    parser.add_argument(
        "--app-path",
        help="Explicit path to the all-devices-app executable. Implies --skip-building and overrides searching the target output directory."
    )
    parser.add_argument(
        "--python-env",
        default=DEFAULT_PYTHON_ENV,
        help="Path to the Python virtual environment directory."
    )
    parser.add_argument(
        "--device-type",
        help="Override the device types discovered from --help with a specific device type (e.g. aggregator)."
    )
    parser.add_argument(
        "--skip-building",
        help="Skip building the target.",
        action="store_true"
    )
    parser.add_argument(
        "--skip-testing",
        help="Skip testing the device(s).",
        action="store_true"
    )
    parser.add_argument(
        "--skip-html",
        help="Skip generating the HTML report.",
        action="store_true"
    )
    parser.add_argument(
        "--html-out-dir",
        help="Specify the directory to save the HTML report.",
        default=TMP_RESULTS_DIR
    )

    args = parser.parse_args()

    target = args.target_name
    target_out_dir = os.path.join(OUT_DIR, target)
    tests = [args.test_name] if args.test_name else DEFAULT_TESTS

    os.makedirs(TMP_RESULTS_DIR, exist_ok=True)

    build_target(target, args.skip_building, args.app_path)
    executable_path = args.app_path or find_executable(target_out_dir)
    if args.skip_testing:
        print("Testing ...skipped")
        devices: list[str] = []
    else:
        if not executable_path:
            raise SystemExit(f"Executable not found in {target_out_dir}; pass --app-path or remove --skip-building.")
        devices = [args.device_type] if args.device_type else discover_devices(executable_path)
        clear_stale_results(TMP_RESULTS_DIR)

    sha = get_git_revision_hash()
    partial_results: dict[str, list[list[str | int]]] = {}
    partial_data_model_versions: set[str] = set()

    # Rewrite the report before the first run and after every run, so that a CI timeout still
    # leaves a partial report of this run instead of the previous run's report.
    def write_partial_report() -> None:
        versions = sorted(partial_data_model_versions)
        snapshot = {name: list(rows) for name, rows in partial_results.items()}
        not_run = add_not_run_results(snapshot, tests, devices)
        status_note = f"Partial report: {not_run} of {len(tests) * len(devices)} runs not run" if not_run else ""
        csv_paths = generate_csv_summaries(snapshot, TMP_RESULTS_DIR, data_model_versions=versions)
        if not args.skip_html:
            os.makedirs(args.html_out_dir, exist_ok=True)
            csv_to_html_report(csv_paths, REPORT_PAGE_TITLE, args.html_out_dir, sha, data_model_versions=versions,
                               status_note=status_note)

    def on_run_complete(test_name: str, device_type: str) -> None:
        add_run_result(partial_results, test_name, device_type, TMP_RESULTS_DIR)
        log_path = os.path.join(TMP_RESULTS_DIR, f"{test_name}_{device_type}.txt")
        partial_data_model_versions.update(extract_data_model_versions([log_path]))
        write_partial_report()

    if not args.skip_testing:
        write_partial_report()
    run_tests(tests, executable_path, devices, TMP_RESULTS_DIR, args.skip_testing, args.python_env,
              on_run_complete=on_run_complete)

    print(f"Parsing all test output logs in {TMP_RESULTS_DIR}...")
    if args.skip_testing:
        test_logs = glob.glob(os.path.join(TMP_RESULTS_DIR, "*.txt"))
    else:
        test_logs = [os.path.join(TMP_RESULTS_DIR, f"{test_name}_{device_type}.txt")
                     for test_name in tests for device_type in devices]
    aggregated_results_dict = parse_test_logs(test_logs)
    if args.skip_testing:
        for test_name, logged_devices in devices_by_test_from_logs(test_logs, tests).items():
            record_missing_results(aggregated_results_dict, [test_name], logged_devices, TMP_RESULTS_DIR)
    else:
        record_missing_results(aggregated_results_dict, tests, devices, TMP_RESULTS_DIR)
    data_model_versions = extract_data_model_versions(test_logs)
    csv_summaries_paths = generate_csv_summaries(
        aggregated_results_dict,
        TMP_RESULTS_DIR,
        data_model_versions=data_model_versions,
    )

    if not args.skip_html:
        os.makedirs(args.html_out_dir, exist_ok=True)
        csv_to_html_report(
            csv_summaries_paths,
            REPORT_PAGE_TITLE,
            args.html_out_dir,
            sha,
            data_model_versions=data_model_versions,
        )

    invalid_count = count_invalid_results(aggregated_results_dict)
    if invalid_count:
        raise SystemExit(f"{invalid_count} test run(s) are INVALID (crash, timeout, missing log or runner failure).")
