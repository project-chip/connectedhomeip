#
#    Copyright (c) 2026 Project CHIP Authors
#    All rights reserved.
#
#    Licensed under the Apache License, Version 2.0 (the "License");
#    you may not use this file except in compliance with the License.
#    You may obtain a copy of the License at
#
#        http://www.apache.org/licenses/LICENSE-2.0
#
#    Unless required by applicable law or agreed to in writing, software
#    distributed under the License is distributed on an "AS IS" BASIS,
#    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#    See the License for the specific language governing permissions and
#    limitations under the License.
#

import importlib.util
import os
import sys
import tempfile
import textwrap
import types
import unittest
from pathlib import Path
from unittest import mock

import click

CHIP_ROOT = Path(__file__).resolve().parents[3]


def _load_run_python_test():
    spec = importlib.util.spec_from_file_location("run_python_test", CHIP_ROOT / "scripts" / "tests" / "run_python_test.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


run_python_test = _load_run_python_test()

# Records how the runner uses it in `events`, and yields its arguments as the app command prefix.
ENVIRONMENT_MODULE = '''
events = []


class Recording:
    def __init__(self, *args):
        self.args = args

    def __enter__(self):
        events.append(("enter", self.args))
        return self.args, ("test-prefix",)

    def __exit__(self, *exc_info):
        events.append(("exit", self.args))
'''


class TestRunEnvironment(unittest.TestCase):

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.env_path = os.path.join(self.dir.name, "environment.py")
        Path(self.env_path).write_text(ENVIRONMENT_MODULE)
        self.app = os.path.join(self.dir.name, "app")
        Path(self.app).touch()

    def tearDown(self):
        sys.modules.pop("run_environment_test_module", None)
        self.dir.cleanup()

    def _script(self, run_args: str) -> str:
        path = os.path.join(self.dir.name, "TC_Test.py")
        lines = ["# === BEGIN CI TEST ARGUMENTS ===", "# test-runner-runs:", "#   run1:",
                 *(f"#     {line}" for line in textwrap.dedent(run_args).strip().splitlines()),
                 "# === END CI TEST ARGUMENTS ==="]
        Path(path).write_text("\n".join(lines) + "\n")
        return path

    def _env_file(self) -> str:
        path = os.path.join(self.dir.name, "env.yaml")
        Path(path).write_text(f"APP: {self.app}\nENV_DIR: {self.dir.name}\n")
        return path

    def _run_main(self, args: list[str]) -> mock.Mock:
        """Run the runner's main() with main_impl replaced, and return the replacement."""
        with mock.patch.object(run_python_test, "main_impl") as main_impl:
            run_python_test.main.main(args=args, standalone_mode=False)
        return main_impl

    def test_load_from_path(self):
        with run_python_test.load_run_environment(f"{self.env_path}:Recording one 'two words'") as prefixes:
            self.assertEqual(prefixes, (("one", "two words"), ("test-prefix",)))

    def test_load_from_path_with_dataclass(self):
        # dataclasses looks up the defining module in sys.modules to resolve string annotations.
        path = os.path.join(self.dir.name, "dataclass_environment.py")
        Path(path).write_text(textwrap.dedent('''
            from __future__ import annotations

            import contextlib
            import dataclasses


            @dataclasses.dataclass
            class Environment(contextlib.AbstractContextManager):
                arg: str

                def __exit__(self, *exc_info):
                    pass
        '''))
        self.assertEqual(run_python_test.load_run_environment(f"{path}:Environment a").arg, "a")

    def test_failed_load_not_registered(self):
        missing = os.path.join(self.dir.name, "missing.py")
        with self.assertRaises(click.ClickException):
            run_python_test.load_run_environment(f"{missing}:Recording")
        self.assertNotIn("_run_environment_missing", sys.modules)

    def test_load_from_module(self):
        module = types.ModuleType("run_environment_test_module")
        exec(ENVIRONMENT_MODULE, module.__dict__)
        sys.modules[module.__name__] = module
        with run_python_test.load_run_environment("run_environment_test_module:Recording a b"):
            pass
        self.assertEqual(module.events, [("enter", ("a", "b")), ("exit", ("a", "b"))])

    def test_invalid_specs(self):
        for spec in ("", "  ", "'unmatched", "no-colon", f"{self.env_path}:", ":Recording", f"{self.env_path}:Missing",
                     os.path.join(self.dir.name, "missing.py") + ":Recording", "no_such_module_for_test:Recording"):
            with self.subTest(spec=spec), self.assertRaises(click.ClickException):
                run_python_test.load_run_environment(spec)

    def test_metadata_environment_wraps_run(self):
        script = self._script('''
            app: ${APP}
            environment: ${ENV_DIR}/environment.py:Recording arg1
            script-args: --commissioning-method on-network
        ''')
        events = []

        def main_impl(*args):
            events.append(("run", args[-2], args[-1]))

        with mock.patch.object(run_python_test, "main_impl", side_effect=main_impl):
            run_python_test.main.main(args=["--load-from-env", self._env_file(), "--script", script], standalone_mode=False)

        self.assertEqual(events, [("run", ("arg1",), ("test-prefix",))])

    def test_environment_entered_around_main_impl(self):
        environment = mock.MagicMock()
        environment.__enter__.return_value = (("app-prefix",), ())
        states = []

        def main_impl(*args):
            states.append((environment.__enter__.call_count, environment.__exit__.call_count, args[-2:]))

        with mock.patch.object(run_python_test, "load_run_environment", return_value=environment) as load, \
                mock.patch.object(run_python_test, "main_impl", side_effect=main_impl):
            run_python_test.main.main(args=["--app", self.app, "--script", self._script("app: x"),
                                            "--environment", f"{self.env_path}:Recording"], standalone_mode=False)
        load.assert_called_once_with(f"{self.env_path}:Recording")
        self.assertEqual(states, [(1, 0, (("app-prefix",), ()))])
        environment.__exit__.assert_called_once()

    def test_no_environment(self):
        main_impl = self._run_main(["--app", self.app, "--script", self._script("app: x")])
        self.assertEqual(main_impl.call_args.args[-2:], ((), ()))

    def test_environment_with_ble_wifi_rejected(self):
        script = self._script('''
            app: ${APP}
            environment: ${ENV_DIR}/environment.py:Recording
            script-args: --commissioning-method ble-wifi
        ''')
        with self.assertRaisesRegex(click.ClickException, "BLE-WiFi"):
            self._run_main(["--load-from-env", self._env_file(), "--script", script])


if __name__ == "__main__":
    unittest.main()
