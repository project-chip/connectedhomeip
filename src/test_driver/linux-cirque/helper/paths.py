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


def _resolve_binary_path(*candidate_rel_paths):
    for rel_path in candidate_rel_paths:
        candidate = CHIP_REPO_PATH / rel_path
        if candidate.is_file():
            return candidate
    return CHIP_REPO_PATH / candidate_rel_paths[0]


def _resolve_binary_esc(*candidate_rel_paths):
    return shlex.quote(str(_resolve_binary_path(*candidate_rel_paths)))


CHIP_ALL_CLUSTERS_APP_FRAGMENT = "standalone/chip-all-clusters-app"
CHIP_ALL_CLUSTERS_APP_PATH = _resolve_binary_path(
    "out/debug" / Path(CHIP_ALL_CLUSTERS_APP_FRAGMENT),
    "out/linux-x64-all-clusters/chip-all-clusters-app",
    "out/standalone/chip-all-clusters-app",
)
CHIP_ALL_CLUSTERS_APP_ESC = shlex.quote(str(CHIP_ALL_CLUSTERS_APP_PATH))
CHIP_ECHO_REQUESTER_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/linux_x64_gcc/chip-echo-requester"))
CHIP_ECHO_RESPONDER_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/linux_x64_gcc/chip-echo-responder"))
CHIP_IM_INITIATOR_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/linux_x64_gcc/chip-im-initiator"))
CHIP_IM_RESPONDER_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/linux_x64_gcc/chip-im-responder"))
CHIP_LIGHTING_APP_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/standalone/chip-lighting-app"))
CHIP_SILABS_LIGHTING_APP_FRAGMENT = "standalone/chip-silabs-lighting-app"
CHIP_SILABS_LIGHTING_APP_PATH = _resolve_binary_path(
    "out/arm-silabs/chip-silabs-lighting-app",
    "out/debug" / Path(CHIP_SILABS_LIGHTING_APP_FRAGMENT),
    "out/linux-x64-silabs-lighting/chip-silabs-lighting-app",
    "out/standalone/chip-silabs-lighting-app",
)
CHIP_SILABS_LIGHTING_APP_ESC = shlex.quote(str(CHIP_SILABS_LIGHTING_APP_PATH))
CHIP_SILABS_LIT_ICD_APP_FRAGMENT = "standalone/chip-silabs-lit-icd-app"
CHIP_SILABS_LIT_ICD_APP_PATH = _resolve_binary_path(
    "out/arm-silabs-thread/chip-silabs-lit-icd-app",
    "out/debug" / Path(CHIP_SILABS_LIT_ICD_APP_FRAGMENT),
    "out/standalone/chip-silabs-lit-icd-app",
)
CHIP_SILABS_LIT_ICD_APP_ESC = shlex.quote(str(CHIP_SILABS_LIT_ICD_APP_PATH))
CHIP_SILABS_LOCK_APP_FRAGMENT = "standalone/chip-silabs-lock-app"
CHIP_SILABS_LOCK_APP_PATH = _resolve_binary_path(
    "out/arm-silabs-thread/chip-silabs-lock-app",
    "out/debug" / Path(CHIP_SILABS_LOCK_APP_FRAGMENT),
    "out/standalone/chip-silabs-lock-app",
)
CHIP_SILABS_LOCK_APP_ESC = shlex.quote(str(CHIP_SILABS_LOCK_APP_PATH))
CHIP_SILABS_LOCK_APP_NOPERSIST_PATH = _resolve_binary_path(
    "out/arm-silabs-thread/chip-silabs-lock-app-nopersist",
    "out/debug/standalone/chip-silabs-lock-app-nopersist",
    "out/standalone/chip-silabs-lock-app-nopersist",
)
CHIP_SILABS_LOCK_APP_NOPERSIST_ESC = shlex.quote(str(CHIP_SILABS_LOCK_APP_NOPERSIST_PATH))
QEMU_ARM_PATH = _resolve_binary_path(
    "out/host_libs/qemu-arm",
    "out/debug/qemu-arm",
)
QEMU_ARM_ESC = shlex.quote(str(QEMU_ARM_PATH))
ARM_SYSROOT_PATH = CHIP_REPO_PATH / ".environment/cipd/packages/pigweed/clang_sysroot"
ARM_SYSROOT_ESC = shlex.quote(str(ARM_SYSROOT_PATH))
PTY_BRIDGE_LINUX_PATH = _resolve_binary_path(
    "out/host_libs/pty_bridge_linux",
    "out/debug/pty_bridge_linux",
)
PTY_BRIDGE_LINUX_ESC = shlex.quote(str(PTY_BRIDGE_LINUX_PATH))
SILABS_PTY_UNIX_BRIDGE_PATH = Path(__file__).resolve().parent / "silabs_pty_unix_bridge.py"
SILABS_PTY_UNIX_BRIDGE_ESC = shlex.quote(str(SILABS_PTY_UNIX_BRIDGE_PATH))
CHIP_TOOL_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/standalone/chip-tool"))
CHIP_TV_APP_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/tv-app/chip-tv-app"))
CHIP_TV_CASTING_APP_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/tv-casting-app/chip-tv-casting-app"))
LIT_ICD_APP_ESC = shlex.quote(str(CHIP_REPO_PATH / "out/debug/lit_icd/lit-icd-app"))

# Built by scripts/build/build_examples.py --target android-x64-chip-tool.
CHIP_TOOL_APK_PATH = _resolve_binary_path(
    "out/android-x64-chip-tool/outputs/apk/debug/app-debug.apk",
    "examples/android/CHIPTool/app/build/outputs/apk/debug/app-debug.apk",
    "out/android-arm64-chip-tool/outputs/apk/debug/app-debug.apk",
)
CHIP_TOOL_APK_ESC = shlex.quote(str(CHIP_TOOL_APK_PATH))

MATTER_CONTROLLER_WHEEL_DIR_PATH = CHIP_REPO_PATH / "out/debug/linux_x64_gcc/obj/src/controller/python/matter-controller-wheels"
MATTER_TESTING_WHEEL_DIR_PATH = (CHIP_REPO_PATH / "out/debug/linux_x64_gcc/obj/src/python_testing/"
                                 "matter_testing_infrastructure/matter-testing._build_wheel")
MATTER_CONTROLLER_WHEELS = ["matter_clusters", "matter_core", "matter_repl"]
MATTER_CONTROLLER_INSTALL_WHEELS = (
    f"pip3 install --break-system-packages --find-links {shlex.quote(str(MATTER_CONTROLLER_WHEEL_DIR_PATH))} "
    f"{' '.join(MATTER_CONTROLLER_WHEELS)}")
