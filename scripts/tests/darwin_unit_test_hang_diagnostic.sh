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
# "Build on Darwin (clang, simulated)" job does and runs it in several ways,
# each with a time limit. A run that does not finish gets its process tree and
# call stacks printed, then is killed.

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

section "build (asan)"
gn --root="$CHIP_ROOT" gen --check --fail-on-unused-args out/asan --args="$COMMON_ARGS is_asan=true" || exit 1
ASAN_BIN="$(test_binary out/asan)"
RUN_STAMP="$(ninja -C out/asan -t targets all | grep -o "^[^ ]*/$TEST_NAME._run.pw_pystamp" | head -n 1)"
echo "asan test binary: $ASAN_BIN, test-run step: $RUN_STAMP"
# Build everything the test-run step needs, so the timed run below only runs the test.
RUN_INPUTS="$(ninja -C out/asan -t query "$RUN_STAMP" | sed -n '/input:/,/outputs:/p' | grep -v -E 'input:|outputs:' | sed -E 's/^ *(\|\|? )?//')"
# shellcheck disable=SC2086
ninja -C out/asan "$ASAN_BIN" $RUN_INPUTS || exit 1

section "build (no sanitizer)"
gn --root="$CHIP_ROOT" gen --check --fail-on-unused-args out/plain --args="$COMMON_ARGS" || exit 1
PLAIN_BIN="$(test_binary out/plain)"
echo "plain test binary: $PLAIN_BIN"
ninja -C out/plain "$PLAIN_BIN" || exit 1

run_variant "asan binary, direct, no sudo" 30 "out/asan/$ASAN_BIN"
run_variant "asan binary, direct, sudo" 30 sudo "out/asan/$ASAN_BIN"
run_variant "asan binary, direct, sudo, MallocNanoZone=0" 30 sudo env MallocNanoZone=0 "out/asan/$ASAN_BIN"
run_variant "plain binary, direct, sudo" 30 sudo "out/plain/$PLAIN_BIN"
run_variant "asan, ninja test-run step, no sudo" 90 ninja -v -C out/asan "$RUN_STAMP"
rm -f "out/asan/$RUN_STAMP"
run_variant "asan, ninja test-run step, sudo (as gn_tests.sh)" 90 sudo ninja -v -C out/asan "$RUN_STAMP"

section "summary"
printf '%s\n' "${RESULTS[@]}"
