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

import os
import shlex
from pathlib import Path

# _PATH is the pathlib.Path representation of the path.
# _STR are string representation of the path.
# _ESC are the escaped string representation of the path, which can be used in shell commands.

CHIP_REPO_PATH = next(filter(lambda p: (p / 'SPECIFICATION_VERSION').is_file(), Path(__file__).parents))
CHIP_REPO_STR = str(CHIP_REPO_PATH)
CONTROLLER_TEST_SCRIPTS_DIR_PATH = CHIP_REPO_PATH / "src/controller/python/tests/scripts"
PYTHON_TESTING_DIR_PATH = CHIP_REPO_PATH / "src/python_testing"
MATTER_DEVELOPMENT_PAA_ROOT_CERTS_ESC = shlex.quote(str(CHIP_REPO_PATH / "credentials/development/paa-root-certs"))

CHIP_ALL_CLUSTERS_APP_FRAGMENT = "standalone/chip-all-clusters-app"
CHIP_ALL_CLUSTERS_APP_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug" / CHIP_ALL_CLUSTERS_APP_FRAGMENT))
CHIP_ECHO_REQUESTER_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/linux_x64_gcc/chip-echo-requester"))
CHIP_ECHO_RESPONDER_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/linux_x64_gcc/chip-echo-responder"))
CHIP_IM_INITIATOR_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/linux_x64_gcc/chip-im-initiator"))
CHIP_IM_RESPONDER_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/linux_x64_gcc/chip-im-responder"))
CHIP_LIGHTING_APP_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/standalone/chip-lighting-app"))
CHIP_TOOL_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/standalone/chip-tool"))
CHIP_TV_APP_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/tv-app/chip-tv-app"))
CHIP_TV_CASTING_APP_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/tv-casting-app/chip-tv-casting-app"))
LIT_ICD_APP_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/lit_icd/lit-icd-app"))


def android_out_dir(target: str) -> Path:
    """Resolves the Android build output directory, preferring -coverage when active and present."""
    cov_dir = CHIP_REPO_PATH / "out" / f"{target}-coverage"
    std_dir = CHIP_REPO_PATH / "out" / target
    if cov_dir.is_dir() and (os.environ.get("CIRQUE_COVERAGE") == "1" or not std_dir.is_dir()):
        return cov_dir
    return std_dir


# Built by scripts/build/build_examples.py --target android-x64-chip-tool[-coverage].
CHIP_TOOL_APK_PATH = android_out_dir("android-x64-chip-tool") / "outputs/apk/debug/app-debug.apk"

MATTER_CONTROLLER_WHEEL_DIR_PATH = CHIP_REPO_PATH / "out/debug/linux_x64_gcc/obj/src/controller/python/matter-controller-wheels"
MATTER_TESTING_WHEEL_DIR_PATH = (CHIP_REPO_PATH / "out/debug/linux_x64_gcc/obj/src/python_testing/"
                                 "matter_testing_infrastructure/matter-testing._build_wheel")
MATTER_CONTROLLER_WHEELS = ["matter_clusters", "matter_core", "matter_repl"]
MATTER_CONTROLLER_INSTALL_WHEELS = (
    f"pip3 install --break-system-packages --find-links {shlex.quote(str(MATTER_CONTROLLER_WHEEL_DIR_PATH))} "
    f"{' '.join(MATTER_CONTROLLER_WHEELS)}")
