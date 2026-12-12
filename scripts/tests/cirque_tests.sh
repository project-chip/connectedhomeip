#!/usr/bin/env bash

#
# Copyright (c) 2020 Project CHIP Authors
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
# Don't warn about unreachable commands in this file:
# shellcheck disable=SC2317

SOURCE=${BASH_SOURCE[0]}
SOURCE_DIR=$(cd "$(dirname "$SOURCE")" >/dev/null 2>&1 && pwd)
REPO_DIR=$(cd "$SOURCE_DIR/../.." >/dev/null 2>&1 && pwd)
TEST_DIR=$REPO_DIR/src/test_driver/linux-cirque
export PYTHONPATH="$REPO_DIR/third_party/cirque/repo${PYTHONPATH:+:$PYTHONPATH}"

LOG_DIR_EXPLICIT=0
if [[ -n "${LOG_DIR:-}" ]]; then
    LOG_DIR_EXPLICIT=1
fi
LOG_DIR=${LOG_DIR:-$(mktemp -d)}
GITHUB_ACTION_RUN=${GITHUB_ACTION_RUN:-"0"}
# Upper bound for a single test, in seconds.
CIRQUE_TEST_TIMEOUT=${CIRQUE_TEST_TIMEOUT:-900}
# Every container Cirque creates for this invocation carries this label, so
# cleanup only removes containers that belong to this run.
CIRQUE_RUN_LABEL="org.project-chip.cirque-test-run=${CIRQUE_RUN_ID:-$$}"

# The image build will clone its own ot-br-posix checkout due to limitations of git submodule.
# Using the same ot-br-posix version as chip
OPENTHREAD=$REPO_DIR/third_party/openthread/repo
OPENTHREAD_CHECKOUT=$(cd "$REPO_DIR" && git rev-parse :third_party/openthread/repo)
OT_BR_POSIX_CHECKOUT=$(cd "$REPO_DIR" && git rev-parse :third_party/ot-br-posix/repo)

CIRQUE_CACHE_PATH=${GITHUB_CACHE_PATH:-"/tmp/cirque-cache/"}
OT_SIMULATION_CACHE="$CIRQUE_CACHE_PATH/ot-simulation-cmake.tgz"
OT_SIMULATION_CACHE_STAMP_FILE="$CIRQUE_CACHE_PATH/ot-simulation.commit"

# Append test name here to add more tests for run_all_tests
#
# NOTE:
#   "InteractionModelTest" is currently disabled due to it overriding
#   internal data model methods (for example it says "CommandExists" for
#   paths where endpoint/cluster do not)
CIRQUE_TESTS=(
    "EchoTest"
    "EchoOverTcpTest"
    "FailsafeTest"
    "MobileDeviceTest"
    "CommissioningTest"
    "IcdDeviceTest"
    "SplitCommissioningTest"
    "CommissioningFailureTest"
    "CommissioningFailureOnReportTest"
    "PythonCommissioningTest"
    "CommissioningWindowTest"
    "SubscriptionResumptionTest"
    "SubscriptionResumptionCapacityTest"
    "SubscriptionResumptionTimeoutTest"
    "BleMobileDeviceTest:thread"
    "BleMobileDeviceTest:wifi"
    "TvCastingTest"
    "WiFiSwitchNetworkTest"
)

# Android emulator tests, run by run_android_tests. They need /dev/kvm, the
# cirque-android-runner image (third_party/cirque/repo/cirque/nodes/
# Dockerfile.android_runner), an Android SDK with a Pixel_6_API_34 AVD
# (ANDROID_HOME, ANDROID_AVD_HOME) and the APKs built by
# scripts/build/build_examples.py (android-x64-chip-tool, android-x64-tv-server,
# android-x64-tv-casting-app).
CIRQUE_ANDROID_TESTS=(
    "AndroidBleWiFiMobileDeviceTest"
    "AndroidBleThreadMobileDeviceTest"
    "AndroidTvCastingTest"
)

BOLD_GREEN_TEXT="\033[1;32m"
BOLD_YELLOW_TEXT="\033[1;33m"
BOLD_RED_TEXT="\033[1;31m"
RESET_COLOR="\033[0m"

function __cirquetest_port_5000_open() {
    python3 -c '
import socket, sys
with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
    s.settimeout(1.0)
    sys.exit(0 if s.connect_ex(("127.0.0.1", 5000)) == 0 else 1)
'
}

function __cirquetest_pid_owns_port_5000() {
    python3 -c '
import os, sys

pid = sys.argv[1]
listen_locals_v4 = {"0100007F:1388", "00000000:1388"}
listen_locals_v6 = {
    "00000000000000000000000001000000:1388",
    "00000000000000000000000000000000:1388",
    "0000000000000000FFFF00000100007F:1388",
}

inodes = set()
for path, locals_set in (
    ("/proc/net/tcp", listen_locals_v4),
    ("/proc/net/tcp6", listen_locals_v6),
):
    try:
        with open(path, encoding="utf-8") as fh:
            next(fh, None)
            for line in fh:
                parts = line.split()
                if len(parts) >= 10 and parts[3] == "0A" and parts[1].upper() in locals_set:
                    inodes.add(f"socket:[{parts[9]}]")
    except OSError:
        continue

if not inodes:
    sys.exit(1)

fd_dir = f"/proc/{pid}/fd"
try:
    for entry in os.listdir(fd_dir):
        try:
            if os.readlink(os.path.join(fd_dir, entry)) in inodes:
                sys.exit(0)
        except OSError:
            continue
except OSError:
    sys.exit(1)

sys.exit(1)
' "$1"
}

function __cirquetest_start_flask() {
    echo 'Start Flask'
    FLASK_PID=""
    FLASK_CLEANED=0
    if __cirquetest_port_5000_open; then
        echo "Port 5000 on 127.0.0.1 is already in use; refusing to probe a stale Flask instance" >&2
        return 1
    fi
    cd "$REPO_DIR"/third_party/cirque/repo
    # When running the ManualTests, if Ctrl-C is send to the shell, it will stop flask as well.
    # This is not expected. Start a new session to prevent it from receiving signals
    setsid bash -c 'exec env FLASK_APP=cirque/restservice/service.py \
        FLASK_DEBUG=0 \
        CIRQUE_DOCKER_LABELS="'"$CIRQUE_RUN_LABEL"'" \
        CIRQUE_SKIP_GLOBAL_PRUNE="1" \
        PATH="'"$PATH"'":"'"$REPO_DIR"'"/third_party/openthread/repo/build/simulation/examples/apps/ncp/ \
        python3 -m flask run >"'"$LOG_DIR"'"/"'"$CURRENT_TEST"'"/flask.log 2>&1' &
    FLASK_PID=$!
    echo "Flask running in backgroud with pid $FLASK_PID"
    for _ in $(seq 1 30); do
        if ! kill -0 "$FLASK_PID" >/dev/null 2>&1; then
            echo "Flask process $FLASK_PID exited before becoming ready"
            return 1
        fi
        if __cirquetest_pid_owns_port_5000 "$FLASK_PID" &&
            curl -sf --max-time 5 http://127.0.0.1:5000/get_homes >/dev/null 2>&1; then
            return 0
        fi
        sleep 1
    done
    echo "Flask did not answer after 30 readiness probes"
    return 1
}

function __cirquetest_clean_flask() {
    if [[ "${FLASK_CLEANED:-0}" = "1" ]]; then
        return 0
    fi
    FLASK_CLEANED=1
    local timed_out="${1:-0}"
    echo "Cleanup Flask pid $FLASK_PID"
    local cid
    if [[ "$timed_out" = "1" && -n "$DEVICE_LOG_DIR" && -d "$DEVICE_LOG_DIR" ]]; then
        while IFS= read -r cid; do
            [[ -n "$cid" ]] || continue
            docker logs "$cid" >"$DEVICE_LOG_DIR/timeout_${cid:0:12}.log" 2>&1 || true
        done < <(docker ps -aq --filter "label=$CIRQUE_RUN_LABEL" 2>/dev/null)
    fi
    if [[ -n "$FLASK_PID" ]]; then
        if kill -0 "$FLASK_PID" >/dev/null 2>&1; then
            local homes_json home_id
            homes_json=$(curl -sf --max-time 5 http://127.0.0.1:5000/get_homes 2>/dev/null || true)
            if [[ -n "$homes_json" ]]; then
                while IFS= read -r home_id; do
                    [[ -n "$home_id" ]] || continue
                    curl -sf --max-time 30 "http://127.0.0.1:5000/destroy_home/$home_id" >/dev/null 2>&1 || true
                done < <(python3 -c '
import json, sys
try:
    data = json.load(sys.stdin)
except Exception:
    sys.exit(0)
if isinstance(data, (dict, list)):
    for home_id in data:
        if isinstance(home_id, str) and home_id:
            print(home_id)
' <<<"$homes_json")
            fi
            kill -SIGTERM -"$FLASK_PID" >/dev/null 2>&1 || true
            local waited=0
            while kill -0 "$FLASK_PID" >/dev/null 2>&1 && ((waited < 10)); do
                sleep 1
                waited=$((waited + 1))
            done
            if kill -0 "$FLASK_PID" >/dev/null 2>&1; then
                kill -SIGKILL -"$FLASK_PID" >/dev/null 2>&1 || true
            fi
        fi
        wait "$FLASK_PID" 2>/dev/null || true
    fi
    # Remove containers left behind by this run (e.g. when a test timed out
    # or Flask exited before destroying its home) along with any non-default
    # Docker networks attached to them.
    local labeled_cids net_name
    local -a networks_to_remove=()
    labeled_cids=$(docker ps -aq --filter "label=$CIRQUE_RUN_LABEL" 2>/dev/null || true)
    if [[ -n "$labeled_cids" ]]; then
        while IFS= read -r net_name; do
            case "$net_name" in
                "" | bridge | host | none) ;;
                *) networks_to_remove+=("$net_name") ;;
            esac
        done < <(
            # shellcheck disable=SC2086
            docker inspect --format '{{range $k,$v := .NetworkSettings.Networks}}{{$k}} {{end}}' $labeled_cids 2>/dev/null |
                tr ' ' '\n' | sort -u || true
        )
        # shellcheck disable=SC2086
        docker rm -f $labeled_cids >/dev/null 2>&1 || true
        if ((${#networks_to_remove[@]} > 0)); then
            docker network rm "${networks_to_remove[@]}" >/dev/null 2>&1 || true
        fi
    fi
    FLASK_PID=""
    if [[ -f "$LOG_DIR/$CURRENT_TEST"/flask.log ]]; then
        mv "$LOG_DIR/$CURRENT_TEST"/flask.log "$LOG_DIR/$CURRENT_TEST"/flask.log.old
        cat "$LOG_DIR/$CURRENT_TEST"/flask.log.old | sed 's/\\n/\n/g' | sed 's/\\t/ /g' >"$LOG_DIR/$CURRENT_TEST"/flask.log
        rm "$LOG_DIR/$CURRENT_TEST"/flask.log.old
    fi
}

function __cirquetest_on_interrupt() {
    local sig="$1"
    local child_pid="${2:-}"
    trap - EXIT INT TERM
    if [[ -n "$child_pid" ]] && kill -0 "$child_pid" >/dev/null 2>&1; then
        kill -"$sig" "$child_pid" >/dev/null 2>&1 || true
        wait "$child_pid" 2>/dev/null || true
    fi
    __cirquetest_clean_flask 0
    if [[ "$sig" = "TERM" ]]; then
        exit 143
    fi
    exit 130
}

function __cirquetest_build_ot() {
    echo -e "[$BOLD_YELLOW_TEXT""INFO""$RESET_COLOR] Cache miss, build openthread simulation."
    script/cmake-build simulation -DOT_THREAD_VERSION=1.2 -DOT_MTD=OFF -DOT_FTD=OFF -DWEB_GUI=0 -DNETWORK_MANAGER=0 -DREST_API=0 -DNAT64=0 -DOT_LOG_OUTPUT=PLATFORM_DEFINED -DOT_LOG_LEVEL=DEBG
    mkdir -p "$(dirname "$OT_SIMULATION_CACHE")"
    tar czf "$OT_SIMULATION_CACHE" build
    echo "$OPENTHREAD_CHECKOUT" >"$OT_SIMULATION_CACHE_STAMP_FILE"
}

function __cirquetest_build_ot_lazy() {
    pushd .
    cd "$REPO_DIR"/third_party/openthread/repo
    ([[ -f "$OT_SIMULATION_CACHE_STAMP_FILE" ]] &&
        [[ "$(cat "$OT_SIMULATION_CACHE_STAMP_FILE")" = "$OPENTHREAD_CHECKOUT" ]] &&
        [[ -f "$OT_SIMULATION_CACHE" ]] &&
        tar zxf "$OT_SIMULATION_CACHE") ||
        __cirquetest_build_ot
    popd
}

function __cirquetest_self_hash() {
    shasum "$SOURCE" | awk '{ print $1 }'
}

function cirquetest_cachekey() {
    echo "$("$REPO_DIR"/integrations/docker/images/stage-2/chip-cirque-device-base/cachekey.sh).openthread.$OPENTHREAD_CHECKOUT.cirque_test.$(__cirquetest_self_hash)"
}

function cirquetest_cachekeyhash() {
    cirquetest_cachekey | shasum | awk '{ print $1 }'
}

function __cirquetest_abspath() {
    python3 -c 'import os, sys; print(os.path.realpath(sys.argv[1]))' "$1"
}

function __cirquetest_generate_coverage_report() {
    local out_dir
    local cov_dir
    out_dir="$(__cirquetest_abspath "$1")"
    cov_dir="$(__cirquetest_abspath "$2")"
    local extra_args=()
    local cov_timeout="${CIRQUE_COVERAGE_TIMEOUT:-1800}"
    if [[ "${CIRQUE_SKIP_GENHTML:-0}" = "1" ]]; then
        extra_args+=("--skip-genhtml")
    fi
    local ndk_root="${ANDROID_NDK_ROOT:-${ANDROID_NDK_HOME:-}}"
    if [[ -z "$ndk_root" && -x "$REPO_DIR/out/android-ndk-llvm/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-profdata" ]]; then
        ndk_root="$REPO_DIR/out/android-ndk-llvm"
    fi
    if [[ -n "$ndk_root" && -d "$ndk_root" ]]; then
        ndk_root="$(realpath "$ndk_root")"
    fi
    local java_home_real=""
    # shellcheck source=scripts/tests/cirque_host_tool_mounts.sh
    source "$REPO_DIR/scripts/tests/cirque_host_tool_mounts.sh"
    java_home_real="$(cirque_resolve_java_home || true)"
    mkdir -p "$cov_dir"
    cd "$REPO_DIR"
    local rc=0
    if ! grep -q 'docker\|containerd' /proc/1/cgroup 2>/dev/null && ! test -f /.dockerenv && [[ -x "$REPO_DIR/integrations/docker/images/stage-2/chip-build-cirque/run.sh" ]] && command -v docker >/dev/null 2>&1; then
        local -a docker_extra=()
        docker_extra+=(--env "CIRQUE_COVERAGE_TIMEOUT=$cov_timeout")
        if [[ -n "${CIRQUE_COVERAGE_JOBS:-}" ]]; then
            docker_extra+=(--env "CIRQUE_COVERAGE_JOBS=$CIRQUE_COVERAGE_JOBS")
        fi
        if [[ -n "${CIRQUE_GCOV_TOOL:-}" ]]; then
            docker_extra+=(--env "CIRQUE_GCOV_TOOL=$CIRQUE_GCOV_TOOL")
        fi
        local -a mounted_roots=("$REPO_DIR" /tmp)
        if [[ -d /opt/android ]]; then
            docker_extra+=(--volume /opt/android:/opt/android:ro)
            mounted_roots+=(/opt/android)
        fi
        if [[ -n "$ndk_root" ]]; then
            if [[ -d "$ndk_root" ]]; then
                cirque_append_ro_mount_if_needed docker_extra "$ndk_root" "${mounted_roots[@]}"
                mounted_roots+=("$ndk_root")
            fi
            docker_extra+=(--env "ANDROID_NDK_ROOT=$ndk_root")
        fi
        if [[ -n "$java_home_real" ]]; then
            cirque_append_java_docker_args docker_extra "$java_home_real" "${mounted_roots[@]}"
        fi
        local cov_mount
        for cov_mount in "$out_dir" "$cov_dir"; do
            case "$cov_mount" in
                "$REPO_DIR" | "$REPO_DIR"/* | /tmp | /tmp/*) ;;
                *)
                    docker_extra+=(--volume "$cov_mount:$cov_mount")
                    ;;
            esac
        done
        local container_name="cirque-coverage-$$-${RANDOM}"
        local prev_int prev_term
        prev_int=$(trap -p INT)
        prev_term=$(trap -p TERM)
        trap 'docker rm -f "'"$container_name"'" >/dev/null 2>&1 || true; exit 130' INT
        trap 'docker rm -f "'"$container_name"'" >/dev/null 2>&1 || true; exit 143' TERM
        DOCKER_RUN_DIR="$REPO_DIR" \
            timeout --kill-after=30s "${cov_timeout}s" \
            "$REPO_DIR/integrations/docker/images/stage-2/chip-build-cirque/run.sh" \
            --name "$container_name" \
            --volume /tmp:/tmp \
            "${docker_extra[@]}" \
            -- python3 "$TEST_DIR/helper/coverage_report.py" \
            --out-dir "$out_dir" \
            --output-dir "$cov_dir" \
            --chip-root "$REPO_DIR" \
            "${extra_args[@]}" || rc=$?
        if ((rc != 0)); then
            docker rm -f "$container_name" >/dev/null 2>&1 || true
        fi
        if [[ -n "$prev_int" ]]; then
            eval "$prev_int"
        else
            trap - INT
        fi
        if [[ -n "$prev_term" ]]; then
            eval "$prev_term"
        else
            trap - TERM
        fi
        sudo chown -R "$(id -u):$(id -g)" "$cov_dir" 2>/dev/null || true
    else
        local -a cov_env=(CIRQUE_COVERAGE_TIMEOUT="$cov_timeout")
        if [[ -n "$ndk_root" ]]; then
            cov_env+=(ANDROID_NDK_ROOT="$ndk_root")
            local ndk_bin="$ndk_root/toolchains/llvm/prebuilt/linux-x86_64/bin"
            if [[ -d "$ndk_bin" ]]; then
                cov_env+=(PATH="$ndk_bin:$PATH")
            fi
        fi
        if [[ -n "$java_home_real" ]]; then
            cov_env+=(JAVA_HOME="$java_home_real")
        fi
        env "${cov_env[@]}" \
            timeout --kill-after=30s "${cov_timeout}s" \
            python3 "$TEST_DIR/helper/coverage_report.py" \
            --out-dir "$out_dir" \
            --output-dir "$cov_dir" \
            --chip-root "$REPO_DIR" \
            "${extra_args[@]}" || rc=$?
    fi
    if ((rc != 0)); then
        echo "Warning: Coverage report generation failed (exit code $rc)" >&2
    fi
    return "$rc"
}

function __cirquetest_collect_profile_files() {
    local search_root="${1:-}"
    local dest_root="${2:-}"
    [[ -n "$search_root" && -n "$dest_root" && -d "$search_root" ]] || return 0
    search_root="$(__cirquetest_abspath "$search_root")"
    dest_root="$(__cirquetest_abspath "$dest_root")"
    [[ -n "$search_root" && -n "$dest_root" && "$dest_root" != "/" && -d "$search_root" ]] || return 0
    if [[ "$search_root" == "$dest_root" || "$search_root" == "${dest_root%/}"/* ]]; then
        return 0
    fi
    local dest_parent
    dest_parent="$(dirname "$dest_root")"
    mkdir -p "$dest_parent" || return 1
    local stage_dir=""
    local list_file=""
    local backup_dir=""
    stage_dir="$(mktemp -d "$dest_parent/.cirque_stage.XXXXXX")" || return 1
    list_file="$(mktemp)" || {
        rm -rf "$stage_dir"
        return 1
    }
    if ! (cd "$search_root" && find . -type f \( -name '*.profraw' -o -name '*.ec' \) -print0 >"$list_file"); then
        rm -rf "$stage_dir" "$list_file"
        return 1
    fi
    if [[ -s "$list_file" ]]; then
        if ! (cd "$search_root" && xargs -0 -r cp --parents -t "$stage_dir" <"$list_file"); then
            rm -rf "$stage_dir" "$list_file"
            return 1
        fi
    fi
    rm -f "$list_file"
    if [[ -e "$dest_root" ]]; then
        backup_dir="$(mktemp -d "$dest_parent/.cirque_backup.XXXXXX")" || {
            rm -rf "$stage_dir"
            return 1
        }
        if ! mv "$dest_root" "$backup_dir/old"; then
            rm -rf "$stage_dir" "$backup_dir"
            return 1
        fi
    fi
    if ! mv "$stage_dir" "$dest_root"; then
        if [[ -n "$backup_dir" && -e "$backup_dir/old" ]]; then
            mv "$backup_dir/old" "$dest_root" || true
        fi
        rm -rf "$stage_dir" "$backup_dir"
        return 1
    fi
    if [[ -n "$backup_dir" ]]; then
        rm -rf "$backup_dir"
    fi
}

function __cirquetest_run_coverage_report() {
    local out_dir
    local cov_dir
    out_dir="$(__cirquetest_abspath "$1")"
    cov_dir="$(__cirquetest_abspath "$2")"
    local profile_search_root="${3:-}"
    if [[ -n "$profile_search_root" ]]; then
        __cirquetest_collect_profile_files "$profile_search_root" "$out_dir/profraw" || return 1
    fi
    find "$out_dir" \( -name "*.gcda" -o -name "*.profraw" -o -name "*.ec" \) -exec chown "$(id -u):$(id -g)" {} + 2>/dev/null || true
    chmod -R a+rX "$out_dir" 2>/dev/null || true
    local rc=0
    __cirquetest_generate_coverage_report "$out_dir" "$cov_dir" || rc=$?
    if [[ -f "$cov_dir/coverage_summary.md" ]]; then
        cat "$cov_dir/coverage_summary.md"
    fi
    return "$rc"
}

function cirquetest_coverage_report() {
    local out_dir="${1:-"$REPO_DIR/out/debug"}"
    local cov_dir="${2:-"$REPO_DIR/out/coverage"}"
    echo "Generating coverage report from $out_dir to $cov_dir..."
    local profile_search_root=""
    if [[ "${LOG_DIR_EXPLICIT:-0}" = "1" ]]; then
        profile_search_root="$LOG_DIR"
    fi
    __cirquetest_run_coverage_report "$out_dir" "$cov_dir" "$profile_search_root"
}

function cirquetest_bootstrap() {
    set -ex

    cd "$REPO_DIR"/third_party/cirque/repo
    pip3 install --break-system-packages pycodestyle==2.5.0 wheel

    make NO_GRPC=1 install -j

    git config --global --add safe.directory /home/runner/work/connectedhomeip/connectedhomeip

    local cirque_base_dir="$REPO_DIR/integrations/docker/images/stage-2/chip-cirque-device-base"
    local base_version
    base_version=${DOCKER_BUILD_VERSION:-$(sed 's/ .*//' "$cirque_base_dir/version")}
    local image_ref="ghcr.io/${DOCKER_BUILD_ORG:-project-chip}/${DOCKER_BUILD_IMAGE:-chip-cirque-device-base}"
    local build_args=(--latest --build-arg "OT_BR_POSIX_CHECKOUT=$OT_BR_POSIX_CHECKOUT")
    local build_version="$base_version"
    local have_base_image=false
    if docker image inspect "$image_ref:$base_version" >/dev/null 2>&1 || docker pull "$image_ref:$base_version" >/dev/null 2>&1; then
        have_base_image=true
    fi

    local dirty_status
    dirty_status=$(cd "$REPO_DIR" && git status --porcelain -- integrations/docker/images/stage-2/chip-cirque-device-base)

    if [[ -n "$dirty_status" ]]; then
        local dirty_hash
        dirty_hash=$({
            "$cirque_base_dir/cachekey.sh"
            printf '%s\n' "$dirty_status"
        } | shasum | awk '{ print substr($1, 1, 12) }')
        build_version="${base_version}-dirty-${dirty_hash}"
    else
        local qualify_tag=false
        if [[ "$have_base_image" = true ]]; then
            local baked_checkout
            baked_checkout=$(docker image inspect --format '{{range .Config.Env}}{{println .}}{{end}}' "$image_ref:$base_version" 2>/dev/null | sed -n 's/^OT_BR_POSIX_CHECKOUT=//p' | head -n 1 || true)
            if [[ "$baked_checkout" != "$OT_BR_POSIX_CHECKOUT" ]]; then
                qualify_tag=true
            fi
        else
            # Initial inspect/pull failed, so OT_BR_POSIX_CHECKOUT on
            # $image_ref:$base_version could not be verified. Qualify the tag so
            # build.sh rebuilds instead of reusing an unverified tag if a later
            # pull succeeds.
            qualify_tag=true
        fi
        if [[ "$qualify_tag" = true ]]; then
            local cache_hash
            cache_hash=$("$cirque_base_dir/cachekey.sh" | shasum | awk '{ print substr($1, 1, 12) }')
            build_version="${base_version}-${cache_hash}"
        fi
    fi

    if [[ "$build_version" != "$base_version" ]]; then
        if [[ "$have_base_image" = true ]]; then
            build_args+=(--cache-from "$image_ref:$base_version")
        elif [[ "$base_version" =~ ^[0-9]+$ ]] && ((10#$base_version > 0)); then
            local prev_image="$image_ref:$((10#$base_version - 1))"
            if docker image inspect "$prev_image" >/dev/null 2>&1 || docker pull "$prev_image" >/dev/null 2>&1; then
                build_args+=(--cache-from "$prev_image")
            fi
        fi
    fi

    DOCKER_BUILD_VERSION="$build_version" "$cirque_base_dir/build.sh" "${build_args[@]}"

    __cirquetest_build_ot_lazy
    pip3 install --break-system-packages -r requirements_nogrpc.txt

    echo "OpenThread Version: $OPENTHREAD_CHECKOUT"
    echo "ot-br-posix Version: $OT_BR_POSIX_CHECKOUT"
}

function cirquetest_run_test() {
    # Start Cirque flash server
    local test_spec="$1"
    local test_script="$test_spec"
    local extra_args=()
    shift
    if [[ "$test_spec" == *:* ]]; then
        test_script="${test_spec%%:*}"
        local test_network="${test_spec#*:}"
        export CURRENT_TEST="${test_script}_${test_network}"
        extra_args=(--network "$test_network")
    else
        export CURRENT_TEST="$test_spec"
    fi
    export DEVICE_LOG_DIR="$LOG_DIR/$CURRENT_TEST"/device_logs
    mkdir -p "$DEVICE_LOG_DIR"
    FLASK_PID=""
    FLASK_CLEANED=0
    if [[ "${CIRQUE_COVERAGE:-0}" = "1" && "${CIRQUE_IN_RUN_ALL_TESTS:-0}" != "1" ]]; then
        find "$REPO_DIR/out/debug" \( -name "*.gcda" -o -name "*.profraw" -o -name "*.ec" \) -delete 2>/dev/null || true
        rm -rf "$REPO_DIR/out/debug/profraw" 2>/dev/null || true
    fi
    trap '__cirquetest_on_interrupt INT' INT
    trap '__cirquetest_on_interrupt TERM' TERM
    trap '__cirquetest_clean_flask 0' EXIT
    if ! __cirquetest_start_flask; then
        trap - EXIT INT TERM
        exitcode=1
        __cirquetest_clean_flask 0
        echo "Test log can be found at $DEVICE_LOG_DIR"
        return 1
    fi
    local test_child_pid=""
    CHIP_CIRQUE_BASE_IMAGE="ghcr.io/project-chip/chip-cirque-device-base" \
        timeout --kill-after=30s "${CIRQUE_TEST_TIMEOUT}s" "$TEST_DIR/$test_script.py" "${extra_args[@]}" "$@" &
    test_child_pid=$!
    trap '__cirquetest_on_interrupt INT "'"$test_child_pid"'"' INT
    trap '__cirquetest_on_interrupt TERM "'"$test_child_pid"'"' TERM
    wait "$test_child_pid"
    exitcode=$?
    local timed_out=0
    if [[ $exitcode -eq 124 || $exitcode -eq 137 ]]; then
        echo "$CURRENT_TEST timed out after ${CIRQUE_TEST_TIMEOUT}s"
        timed_out=1
    fi
    trap - EXIT INT TERM
    __cirquetest_clean_flask "$timed_out"
    chmod -R a+rX "$LOG_DIR/$CURRENT_TEST" 2>/dev/null || true

    # After test finished, the container is preserved and networks will not be deleted
    # when running locally, which aids debugging, while CI sets CLEANUP_DOCKER_FOR_CI=1.
    if [[ "$CLEANUP_DOCKER_FOR_CI" = "1" ]]; then
        echo "Do docker network prune"
        # Cirque creates HomeLan networks before attaching containers and does not
        # apply CIRQUE_DOCKER_LABELS to Docker networks, so prune any remaining
        # unattached networks in CI after __cirquetest_clean_flask removes containers.
        docker network prune -f >/dev/null 2>&1
    fi

    # When CIRQUE_IN_RUN_ALL_TESTS is set, coverage capture is deferred to the end of the suite
    if [[ "${CIRQUE_COVERAGE:-0}" = "1" && "${CIRQUE_IN_RUN_ALL_TESTS:-0}" != "1" ]]; then
        local out_dir="$REPO_DIR/out/debug"
        local cov_dir="$LOG_DIR/$CURRENT_TEST/coverage"
        echo "Generating coverage report for $CURRENT_TEST at $cov_dir..."
        __cirquetest_run_coverage_report "$out_dir" "$cov_dir" "$DEVICE_LOG_DIR" || true
    fi
    echo "Test log can be found at $DEVICE_LOG_DIR"
    return "$exitcode"
}

function __cirquetest_run_tests() {
    # shellharden requires quotes around variables, which will break for-each loops
    # This is the workaround
    echo "Logs will be stored at $LOG_DIR"
    test_pass=1
    mkdir -p "$LOG_DIR"
    if [[ "${CIRQUE_COVERAGE:-0}" = "1" ]]; then
        echo "Zeroing coverage counters for aggregated test suite..."
        find "$REPO_DIR/out/debug" \( -name "*.gcda" -o -name "*.profraw" -o -name "*.ec" \) -delete 2>/dev/null || true
        rm -rf "$REPO_DIR/out/debug/profraw" 2>/dev/null || true
        chmod -R a+rX "$REPO_DIR/out/debug" 2>/dev/null || true
    fi
    export CIRQUE_IN_RUN_ALL_TESTS=1
    local test_log
    for test_name in "$@"; do
        echo "[ RUN] $test_name"
        test_log="$LOG_DIR/${test_name//:/_}.log"
        if cirquetest_run_test "$test_name" >"$test_log" 2>&1; then
            echo -e "[$BOLD_GREEN_TEXT""PASS""$RESET_COLOR] $test_name"
        else
            echo -e "[$BOLD_RED_TEXT""FAIL""$RESET_COLOR] $test_name (Exitcode: $exitcode)"
            if [[ "$GITHUB_ACTION_RUN" = "1" && -f "$test_log" ]]; then
                echo "##[group]Failure log tail: $test_name"
                tail -n 120 "$test_log"
                echo "##[endgroup]"
            fi
            test_pass=0
        fi
    done
    unset CIRQUE_IN_RUN_ALL_TESTS

    if [[ "${CIRQUE_COVERAGE:-0}" = "1" ]]; then
        echo -e "[$BOLD_YELLOW_TEXT""INFO""$RESET_COLOR] Generating aggregated Cirque coverage report..."
        __cirquetest_run_coverage_report "$REPO_DIR/out/debug" "$LOG_DIR/aggregated_coverage" "$LOG_DIR" || true
        if [[ -d "$LOG_DIR/aggregated_coverage" ]]; then
            mkdir -p "$LOG_DIR/coverage_report"
            cp -f "$LOG_DIR/aggregated_coverage/coverage_summary."* "$LOG_DIR/coverage_report/" 2>/dev/null || true
            if [[ "${GITHUB_ACTION_RUN:-0}" != "1" ]]; then
                cp -rf "$LOG_DIR/aggregated_coverage/"* "$LOG_DIR/coverage_report/" 2>/dev/null || true
            fi
        fi
    fi

    if ((test_pass)); then
        echo -e "[$BOLD_GREEN_TEXT""PASS""$RESET_COLOR] Test finished, test log can be found at $LOG_DIR"
        return 0
    else
        echo -e "[$BOLD_RED_TEXT""FAIL""$RESET_COLOR] Test failed, test log can be found at $LOG_DIR"
        return 1
    fi
}

function cirquetest_run_all_tests() {
    local shard_spec=""
    local has_shard=false
    while [[ $# -gt 0 ]]; do
        case "$1" in
            --shard)
                if [[ $# -lt 2 || -z "$2" ]]; then
                    echo "ERROR: --shard requires an INDEX/TOTAL argument (e.g. 1/3)" >&2
                    return 2
                fi
                has_shard=true
                shard_spec="$2"
                shift 2
                ;;
            --shard=*)
                shard_spec="${1#--shard=}"
                if [[ -z "$shard_spec" ]]; then
                    echo "ERROR: --shard requires a non-empty INDEX/TOTAL argument (e.g. 1/3)" >&2
                    return 2
                fi
                has_shard=true
                shift
                ;;
            *)
                echo "Unknown argument for run_all_tests: $1" >&2
                return 2
                ;;
        esac
    done

    if [[ "$has_shard" != true ]]; then
        __cirquetest_run_tests "${CIRQUE_TESTS[@]}"
        return $?
    fi

    if [[ ! "$shard_spec" =~ ^([1-9][0-9]*)/([1-9][0-9]*)$ ]]; then
        echo "ERROR: invalid --shard '$shard_spec'; expected 1-based INDEX/TOTAL (e.g. 1/3)" >&2
        return 2
    fi

    local shard_index="${BASH_REMATCH[1]}"
    local shard_total="${BASH_REMATCH[2]}"
    if ((shard_index > shard_total)); then
        echo "ERROR: shard index $shard_index exceeds shard total $shard_total" >&2
        return 2
    fi

    local -a shard_tests=()
    local i
    for ((i = 0; i < ${#CIRQUE_TESTS[@]}; i++)); do
        if ((i % shard_total == shard_index - 1)); then
            shard_tests+=("${CIRQUE_TESTS[$i]}")
        fi
    done

    # A shard that selects nothing must not report PASS (e.g. TOTAL larger than the test list).
    if ((${#shard_tests[@]} == 0)); then
        echo "ERROR: shard $shard_index/$shard_total selects none of the ${#CIRQUE_TESTS[@]} Cirque tests" >&2
        return 2
    fi

    echo "Running Cirque shard $shard_index/$shard_total (${#shard_tests[@]} of ${#CIRQUE_TESTS[@]} tests): ${shard_tests[*]}"
    __cirquetest_run_tests "${shard_tests[@]}"
}

function cirquetest_run_android_tests() {
    __cirquetest_run_tests "${CIRQUE_ANDROID_TESTS[@]}"
}

subcommand=$1
shift

case $subcommand in
    *)
        cirquetest_"$subcommand" "$@"
        exitcode=$?
        if ((exitcode == 127)); then
            echo "Unknown command: $subcommand" >&2
        fi
        exit "$exitcode"
        ;;
esac
