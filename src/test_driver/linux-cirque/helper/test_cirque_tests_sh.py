# Copyright (c) 2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
"""Regression tests for scripts/tests/cirque_tests.sh artifact handling."""

import os
import stat
import subprocess
import tempfile
import unittest

REPO_ROOT = os.path.abspath(
    os.path.join(os.path.dirname(__file__), "..", "..", "..", "..")
)
CIRQUE_TESTS_SH = os.path.join(REPO_ROOT, "scripts", "tests", "cirque_tests.sh")


class TestCirqueTestsSh(unittest.TestCase):
    """Tests PCAP retention and flow_visualizer flags in cirquetest_run_test."""

    def _run_case(self, test_exitcode: int, extra_env: dict[str, str]):
        with tempfile.TemporaryDirectory() as tmpdir:
            bin_dir = os.path.join(tmpdir, "bin")
            test_dir = os.path.join(tmpdir, "tests")
            log_dir = os.path.join(tmpdir, "logs")
            shared_pcap_dir = os.path.join(tmpdir, "shared_pcaps")
            args_log = os.path.join(tmpdir, "python3_args.log")
            os.makedirs(bin_dir)
            os.makedirs(test_dir)
            os.makedirs(log_dir)
            os.makedirs(shared_pcap_dir)

            # Stub python3 to capture flow_visualizer invocations.
            fake_python = os.path.join(bin_dir, "python3")
            with open(fake_python, "w", encoding="utf-8") as fh:
                fh.write(
                    "#!/usr/bin/env bash\n"
                    f'printf "%s\\n" "$*" >> "{args_log}"\n'
                    "while [[ $# -gt 0 ]]; do\n"
                    '  case "$1" in\n'
                    '    --output|--json-output) touch "$2"; shift 2 ;;\n'
                    "    *) shift ;;\n"
                    "  esac\n"
                    "done\n"
                    "exit 0\n"
                )
            os.chmod(fake_python, os.stat(fake_python).st_mode | stat.S_IXUSR)

            # Stub test script that writes a log, a direct PCAP, and a shared PCAP.
            fake_test = os.path.join(test_dir, "DummyTest.py")
            with open(fake_test, "w", encoding="utf-8") as fh:
                fh.write(
                    "#!/usr/bin/env bash\n"
                    'echo "container log" > "$DEVICE_LOG_DIR/container.log"\n'
                    'echo "pcap" > "$DEVICE_LOG_DIR/direct.pcap"\n'
                    'if [[ -n "${CIRQUE_PCAP_DIR:-}" ]]; then\n'
                    '  echo "shared" > "$CIRQUE_PCAP_DIR/shared.pcap"\n'
                    '  touch -d "+2 seconds" "$CIRQUE_PCAP_DIR/shared.pcap"\n'
                    "fi\n"
                    f"exit {test_exitcode}\n"
                )
            os.chmod(fake_test, os.stat(fake_test).st_mode | stat.S_IXUSR)

            with open(CIRQUE_TESTS_SH, "r", encoding="utf-8") as fh:
                script_src = fh.read()
            marker = "\nsubcommand=$1\n"
            self.assertIn(marker, script_src)
            sourced_script = os.path.join(tmpdir, "cirque_tests_lib.sh")
            with open(sourced_script, "w", encoding="utf-8") as fh:
                fh.write(script_src.split(marker, 1)[0] + "\n")

            driver = (
                f'source "{sourced_script}"\n'
                f'REPO_DIR="{REPO_ROOT}"\n'
                f'TEST_DIR="{test_dir}"\n'
                f'LOG_DIR="{log_dir}"\n'
                "CLEANUP_DOCKER_FOR_CI=0\n"
                "__cirquetest_start_flask() { return 0; }\n"
                "__cirquetest_clean_flask() { return 0; }\n"
                "cirquetest_run_test DummyTest\n"
            )

            env = os.environ.copy()
            env["PATH"] = f"{bin_dir}:{env.get('PATH', '')}"
            env["CIRQUE_PCAP_DIR"] = shared_pcap_dir
            for key in (
                "CIRQUE_FLOW_VISUALIZER",
                "CIRQUE_FLOW_VISUALIZER_JSON",
                "CIRQUE_KEEP_PASSING_PCAPS",
            ):
                env.pop(key, None)
            env.update(extra_env)

            proc = subprocess.run(
                ["bash", "-c", driver],
                env=env,
                capture_output=True,
                text=True,
                check=False,
            )
            device_log_dir = os.path.join(log_dir, "DummyTest", "device_logs")
            files = sorted(os.listdir(device_log_dir)) if os.path.isdir(device_log_dir) else []
            invocations = []
            if os.path.isfile(args_log):
                with open(args_log, "r", encoding="utf-8") as fh:
                    invocations = [line.strip() for line in fh if line.strip()]
            return proc.returncode, files, invocations

    def test_passing_default_drops_pcaps_and_skips_visualizer(self):
        rc, files, invocations = self._run_case(0, {})
        self.assertEqual(rc, 0)
        self.assertIn("container.log", files)
        self.assertNotIn("direct.pcap", files)
        self.assertNotIn("shared.pcap", files)
        self.assertEqual(invocations, [])

    def test_passing_keep_pcaps_override_preserves_pcaps(self):
        rc, files, invocations = self._run_case(
            0, {"CIRQUE_KEEP_PASSING_PCAPS": "1"}
        )
        self.assertEqual(rc, 0)
        self.assertIn("container.log", files)
        self.assertIn("direct.pcap", files)
        self.assertIn("shared.pcap", files)
        self.assertEqual(invocations, [])

    def test_passing_visualizer_always_keeps_pcaps_without_json(self):
        rc, files, invocations = self._run_case(
            0, {"CIRQUE_FLOW_VISUALIZER": "1"}
        )
        self.assertEqual(rc, 0)
        self.assertIn("direct.pcap", files)
        self.assertIn("shared.pcap", files)
        self.assertIn("cirque_flow_visualization.html", files)
        self.assertNotIn("cirque_flow_trace.json", files)
        self.assertEqual(len(invocations), 1)
        self.assertNotIn("--json-output", invocations[0])

    def test_failing_default_keeps_pcaps_and_omits_json(self):
        rc, files, invocations = self._run_case(1, {})
        self.assertEqual(rc, 1)
        self.assertIn("container.log", files)
        self.assertIn("direct.pcap", files)
        self.assertIn("shared.pcap", files)
        self.assertIn("cirque_flow_visualization.html", files)
        self.assertNotIn("cirque_flow_trace.json", files)
        self.assertEqual(len(invocations), 1)
        self.assertNotIn("--json-output", invocations[0])

    def test_failing_with_json_opt_in_passes_json_output(self):
        rc, files, invocations = self._run_case(
            1, {"CIRQUE_FLOW_VISUALIZER_JSON": "1"}
        )
        self.assertEqual(rc, 1)
        self.assertIn("cirque_flow_visualization.html", files)
        self.assertIn("cirque_flow_trace.json", files)
        self.assertEqual(len(invocations), 1)
        self.assertIn("--json-output", invocations[0])

    def test_failing_with_visualizer_disabled_keeps_pcaps(self):
        rc, files, invocations = self._run_case(
            1, {"CIRQUE_FLOW_VISUALIZER": "0"}
        )
        self.assertEqual(rc, 1)
        self.assertIn("direct.pcap", files)
        self.assertIn("shared.pcap", files)
        self.assertEqual(invocations, [])


if __name__ == "__main__":
    unittest.main()
