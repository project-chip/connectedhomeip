#!/usr/bin/env bash

#
# Copyright (c) 2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#

# Temporary CI diagnostic, not for merge. Builds one unit test the way the
# "Build on Darwin (clang, simulated)" job does, once with each installed
# Xcode, and runs it with a time limit. A run that does not finish gets its
# process tree and call stacks printed, then is killed.

CHIP_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$CHIP_ROOT" || exit 1

source "$CHIP_ROOT/scripts/activate.sh"

TEST_NAME=TestSpan
COMMON_ARGS='target_os="all" enable_host_clang_build=false'
RESULTS=()

section() {
    echo
    echo "==================== $* ===================="
}

# Prints the ninja output path of the test executable in build dir $1.
test_binary() {
    ninja -C "$1" -t targets all | grep -E "(^|/)$TEST_NAME: " | grep -v ': phony' | head -n 1 | cut -d: -f1
}

dump_and_kill() {
    echo "--- process tree"
    ps -axo pid,ppid,user,stat,etime,command | grep -E "ninja|python|run_test|$TEST_NAME" | grep -v grep
    local pid
    for pid in $(pgrep -x "$TEST_NAME") $(pgrep -f "pw_unit_test.test_runner"); do
        echo "--- sample of pid $pid"
        sudo sample "$pid" 3 -file "/tmp/sample.$pid.txt" >/dev/null 2>&1
        sudo cat "/tmp/sample.$pid.txt"
    done
    sudo pkill -9 -x "$TEST_NAME"
    sudo pkill -9 -x ninja
    sudo pkill -9 -f "pw_unit_test.test_runner"
}

# run_variant <label> <limit seconds> <command...>
run_variant() {
    local label="$1" limit="$2"
    shift 2
    section "$label"
    echo "+ $*"
    "$@" >"/tmp/variant.log" 2>&1 &
    local pid=$! waited=0
    while kill -0 "$pid" 2>/dev/null && [ "$waited" -lt "$limit" ]; do
        sleep 1
        waited=$((waited + 1))
    done
    if kill -0 "$pid" 2>/dev/null; then
        echo "RESULT: still running after ${limit}s"
        RESULTS+=("HUNG    $label")
        dump_and_kill
        wait "$pid" 2>/dev/null
    else
        wait "$pid"
        local status=$?
        echo "RESULT: exit $status after ${waited}s"
        RESULTS+=("exit $status  $label")
    fi
    echo "--- output (last 40 lines)"
    tail -n 40 /tmp/variant.log
}

section "environment"
sw_vers
uname -a
xcodebuild -version
xcrun clang --version
echo "python3: $(command -v python3) $(python3 --version 2>&1)"
python3 -c 'import sys; print("base:", sys.base_prefix)'
sudo -V | head -n 1
sudo sh -c 'echo "PATH under sudo: $PATH"; command -v ninja python3'

section "installed Xcodes"
ls -d /Applications/Xcode*.app
echo "selected: $(xcode-select -p)"

# Builds the ASan test with each installed Xcode and runs it directly.
for app in /Applications/Xcode*.app; do
    # Skip symlinks so that each Xcode is tried once.
    [ -L "$app" ] && continue
    # These hung in run 50052018593; only the newer ones are left to try.
    case "$app" in
        *Xcode_16.4.app | *Xcode_26.0.app | *Xcode_26.0.1.app | *Xcode_26.1.app | *Xcode_26.1.1.app) continue ;;
    esac
    export DEVELOPER_DIR="$app/Contents/Developer"
    name="$(basename "$app" .app)"
    out="out/asan-$name"

    section "build with $name"
    xcodebuild -version
    xcrun clang --version | head -n 1
    xcrun --show-sdk-path
    if ! gn --root="$CHIP_ROOT" gen --check --fail-on-unused-args "$out" --args="$COMMON_ARGS is_asan=true"; then
        RESULTS+=("gn gen failed  $name")
        continue
    fi
    bin="$(test_binary "$out")"
    if ! ninja -C "$out" "$bin" >"/tmp/build.$name.log" 2>&1; then
        tail -n 40 "/tmp/build.$name.log"
        RESULTS+=("build failed  $name")
        continue
    fi
    otool -L "$out/$bin" | grep -i asan
    otool -l "$out/$bin" | grep -A2 LC_RPATH | grep path
    run_variant "asan test built with $name" 30 "$out/$bin"
done

section "summary"
printf '%s\n' "${RESULTS[@]}"
