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
REPO_DIR=$SOURCE_DIR/../../
TEST_DIR=$REPO_DIR/src/test_driver/linux-cirque
export PYTHONPATH="$REPO_DIR/third_party/cirque/repo${PYTHONPATH:+:$PYTHONPATH}"

LOG_DIR=${LOG_DIR:-$(mktemp -d)}
GITHUB_ACTION_RUN=${GITHUB_ACTION_RUN:-"0"}
# Upper bound for a single test, in seconds.
CIRQUE_TEST_TIMEOUT=${CIRQUE_TEST_TIMEOUT:-900}
# Every container Cirque creates for this invocation carries this label, so
# cleanup only removes containers that belong to this run.
CIRQUE_RUN_LABEL="org.project-chip.cirque-test-run=${CIRQUE_RUN_ID:-$$}"

# Container runtime selection: auto (default), docker, or podman.
# CONTAINER_CLI can also be overridden explicitly (e.g. CONTAINER_CLI=podman).
CIRQUE_CONTAINER_RUNTIME=${CIRQUE_CONTAINER_RUNTIME:-"auto"}
case "$CIRQUE_CONTAINER_RUNTIME" in
    auto | docker | podman) ;;
    *)
        echo "Unsupported CIRQUE_CONTAINER_RUNTIME: $CIRQUE_CONTAINER_RUNTIME (expected auto, docker, or podman)" >&2
        exit 2
        ;;
esac
_cirquetest_trimmed_docker_host="${DOCKER_HOST:-}"
_cirquetest_trimmed_docker_host="${_cirquetest_trimmed_docker_host#"${_cirquetest_trimmed_docker_host%%[![:space:]]*}"}"
_cirquetest_trimmed_docker_host="${_cirquetest_trimmed_docker_host%"${_cirquetest_trimmed_docker_host##*[![:space:]]}"}"
if [[ -z "${CONTAINER_CLI:-}" ]]; then
    if [[ "$CIRQUE_CONTAINER_RUNTIME" = "podman" ]]; then
        CONTAINER_CLI="podman"
    elif [[ "$CIRQUE_CONTAINER_RUNTIME" = "docker" ]]; then
        CONTAINER_CLI="docker"
    elif [[ "$_cirquetest_trimmed_docker_host" == *[Pp][Oo][Dd][Mm][Aa][Nn]* ]] || { command -v podman >/dev/null 2>&1 && { ! command -v docker >/dev/null 2>&1 || ! docker info >/dev/null 2>&1; }; }; then
        CONTAINER_CLI="podman"
        CIRQUE_CONTAINER_RUNTIME="podman"
    else
        CONTAINER_CLI="docker"
    fi
elif [[ "$CIRQUE_CONTAINER_RUNTIME" = "auto" && "$(basename "$CONTAINER_CLI")" = "podman" ]]; then
    CIRQUE_CONTAINER_RUNTIME="podman"
fi
export CIRQUE_CONTAINER_RUNTIME CONTAINER_CLI

# Resolve DOCKER_HOST for Podman using the same precedence as Cirque's
# create_container_client() so CLI commands and docker-py/Flask children
# always target the same endpoint.
if [[ "$CIRQUE_CONTAINER_RUNTIME" = "podman" || "$(basename "$CONTAINER_CLI")" = "podman" ]]; then
    _cirquetest_default_xdg="${XDG_RUNTIME_DIR:-}"
    _cirquetest_default_xdg="${_cirquetest_default_xdg#"${_cirquetest_default_xdg%%[![:space:]]*}"}"
    _cirquetest_default_xdg="${_cirquetest_default_xdg%"${_cirquetest_default_xdg##*[![:space:]]}"}"
    if [[ -z "$_cirquetest_default_xdg" ]]; then
        _cirquetest_default_xdg="/run/user/$(id -u)"
    fi
    while [[ "$_cirquetest_default_xdg" != "/" && "$_cirquetest_default_xdg" == */ ]]; do
        _cirquetest_default_xdg="${_cirquetest_default_xdg%/}"
    done
    _cirquetest_default_podman_socket="unix://${_cirquetest_default_xdg%/}/podman/podman.sock"

    _cirquetest_podman_socket="${CIRQUE_PODMAN_SOCKET:-}"
    _cirquetest_podman_socket="${_cirquetest_podman_socket#"${_cirquetest_podman_socket%%[![:space:]]*}"}"
    _cirquetest_podman_socket="${_cirquetest_podman_socket%"${_cirquetest_podman_socket##*[![:space:]]}"}"

    if [[ -n "$_cirquetest_podman_socket" ]]; then
        if [[ "$_cirquetest_podman_socket" == *"://"* ]]; then
            DOCKER_HOST="$_cirquetest_podman_socket"
        else
            DOCKER_HOST="unix://$_cirquetest_podman_socket"
        fi
    elif [[ "$_cirquetest_trimmed_docker_host" == *[Pp][Oo][Dd][Mm][Aa][Nn]* ]]; then
        DOCKER_HOST="$_cirquetest_trimmed_docker_host"
    else
        DOCKER_HOST="$_cirquetest_default_podman_socket"
    fi
    export DOCKER_HOST

    _cirquetest_trimmed_container_host="${CONTAINER_HOST:-}"
    _cirquetest_trimmed_container_host="${_cirquetest_trimmed_container_host#"${_cirquetest_trimmed_container_host%%[![:space:]]*}"}"
    _cirquetest_trimmed_container_host="${_cirquetest_trimmed_container_host%"${_cirquetest_trimmed_container_host##*[![:space:]]}"}"
    if [[ -z "$_cirquetest_trimmed_container_host" ]]; then
        if [[ "$DOCKER_HOST" != "$_cirquetest_default_podman_socket" ]]; then
            CONTAINER_HOST="$DOCKER_HOST"
            export CONTAINER_HOST
        fi
    elif [[ "$_cirquetest_trimmed_container_host" != "$DOCKER_HOST" ]]; then
        echo "WARNING: CONTAINER_HOST ($CONTAINER_HOST) differs from DOCKER_HOST ($DOCKER_HOST); Podman CLI calls and the Cirque client may use different engines." >&2
    fi
    unset _cirquetest_default_xdg _cirquetest_default_podman_socket _cirquetest_podman_socket _cirquetest_trimmed_container_host
fi
unset _cirquetest_trimmed_docker_host

function __cirquetest_subuid_span() {
    local subuid_file="${CIRQUE_SUBUID_FILE:-/etc/subuid}"
    local user_name="$1"
    local user_uid="$2"
    if [[ ! -r "$subuid_file" ]]; then
        echo 0
        return 0
    fi
    awk -F: -v u="$user_name" -v uid="$user_uid" '
        /^[[:space:]]*(#|$)/ { next }
        ($1 == u || $1 == uid) && $3 ~ /^[0-9]+$/ { sum += $3 }
        END { print sum + 0 }
    ' "$subuid_file"
}

function __cirquetest_storage_conf_has_ignore_chown() {
    local conf_file="$1"
    [[ -r "$conf_file" ]] || return 1
    awk '
        /^[[:space:]]*\[/ {
            in_opt = ($0 ~ /^[[:space:]]*\[storage\.options(\.overlay)?\][[:space:]]*(#.*)?$/)
            next
        }
        in_opt && /^[[:space:]]*ignore_chown_errors[[:space:]]*=[[:space:]]*"?true"?[[:space:]]*(#.*)?$/ {
            found = 1
            exit
        }
        END { exit(found ? 0 : 1) }
    ' "$conf_file"
}

function __cirquetest_storage_conf_get() {
    local conf_file="$1"
    local key="$2"
    [[ -r "$conf_file" ]] || return 1
    awk -v k="$key" '
        /^[[:space:]]*\[/ {
            in_storage = ($0 ~ /^[[:space:]]*\[storage\][[:space:]]*(#.*)?$/)
            next
        }
        in_storage && $0 ~ "^[[:space:]]*" k "[[:space:]]*=" {
            val = $0
            sub("^[^=]*=[[:space:]]*", "", val)
            sub(/[[:space:]]*(#.*)?$/, "", val)
            gsub(/^["'\'']|["'\'']$/, "", val)
            print val
            exit
        }
    ' "$conf_file"
}

# Provide an isolated CONTAINERS_STORAGE_CONF fallback for rootless Podman
# when subuid range < 100000 and existing config lacks ignore_chown_errors,
# without mutating ~/.config/containers/storage.conf.
function __cirquetest_configure_podman_storage() {
    if [[ -n "${CONTAINERS_STORAGE_CONF:-}" ]]; then
        return 0
    fi
    if [[ "$CIRQUE_CONTAINER_RUNTIME" != "podman" && "$(basename "$CONTAINER_CLI")" != "podman" ]]; then
        return 0
    fi
    local user_uid user_name
    user_uid=$(id -u)
    if ((user_uid == 0)); then
        return 0
    fi
    user_name=$(id -un 2>/dev/null || printf '%s' "${USER:-}")
    local subuid_span
    subuid_span=$(__cirquetest_subuid_span "$user_name" "$user_uid")
    if ((subuid_span >= 100000)); then
        return 0
    fi

    local user_storage_conf="${XDG_CONFIG_HOME:-$HOME/.config}/containers/storage.conf"
    local sys_storage_conf="${CIRQUE_SYS_STORAGE_CONF:-/etc/containers/storage.conf}"
    if [[ -r "$user_storage_conf" ]]; then
        if __cirquetest_storage_conf_has_ignore_chown "$user_storage_conf"; then
            return 0
        fi
    elif __cirquetest_storage_conf_has_ignore_chown "$sys_storage_conf"; then
        return 0
    fi

    local driver="" graphroot="" runroot="" info_line=""
    if command -v "$CONTAINER_CLI" >/dev/null 2>&1; then
        info_line=$(CONTAINER_HOST= "$CONTAINER_CLI" info --format '{{.Store.GraphDriverName}}|{{.Store.GraphRoot}}|{{.Store.RunRoot}}' 2>/dev/null || true)
        if [[ "$info_line" == *"|"* ]]; then
            IFS='|' read -r driver graphroot runroot <<<"$info_line"
        fi
    fi
    [[ "$driver" != "<no value>" ]] || driver=""
    [[ "$graphroot" != "<no value>" ]] || graphroot=""
    [[ "$runroot" != "<no value>" ]] || runroot=""

    local conf_src
    for conf_src in "$user_storage_conf" "$sys_storage_conf"; do
        [[ -r "$conf_src" ]] || continue
        [[ -n "$driver" ]] || driver=$(__cirquetest_storage_conf_get "$conf_src" "driver" || true)
        [[ -n "$graphroot" ]] || graphroot=$(__cirquetest_storage_conf_get "$conf_src" "graphroot" || true)
        [[ -n "$runroot" ]] || runroot=$(__cirquetest_storage_conf_get "$conf_src" "runroot" || true)
    done
    driver="${driver:-overlay}"

    mkdir -p "$LOG_DIR"
    local fallback_conf="$LOG_DIR/podman-storage.conf"
    {
        printf '[storage]\n'
        printf 'driver = "%s"\n' "$driver"
        if [[ -n "$graphroot" ]]; then
            printf 'graphroot = "%s"\n' "$graphroot"
        fi
        if [[ -n "$runroot" ]]; then
            printf 'runroot = "%s"\n' "$runroot"
        fi
        printf '\n[storage.options]\n'
        printf 'ignore_chown_errors = "true"\n'
        printf '\n[storage.options.overlay]\n'
        printf 'ignore_chown_errors = "true"\n'
    } >"$fallback_conf"
    export CONTAINERS_STORAGE_CONF="$fallback_conf"
}

__cirquetest_configure_podman_storage

# Sudo-free Python virtual environment resolution:
# Prepend CIRQUE_VENV/bin to PATH whenever a Cirque venv already exists (and
# CIRQUE_USE_VENV is not explicitly 0) so bootstrap, run_test, and Flask
# invocations pick up the venv's python3 and flask automatically.
CIRQUE_VENV=${CIRQUE_VENV:-${VIRTUAL_ENV:-$HOME/.cache/cirque-venv}}
if [[ "${CIRQUE_USE_VENV:-}" != "0" && -x "$CIRQUE_VENV/bin/python3" ]]; then
    case ":$PATH:" in
        *":$CIRQUE_VENV/bin:"*) ;;
        *) export PATH="$CIRQUE_VENV/bin:$PATH" ;;
    esac
fi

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
        CIRQUE_CONTAINER_RUNTIME="'"$CIRQUE_CONTAINER_RUNTIME"'" \
        CONTAINER_CLI="'"$CONTAINER_CLI"'" \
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
            "$CONTAINER_CLI" logs "$cid" >"$DEVICE_LOG_DIR/timeout_${cid:0:12}.log" 2>&1 || true
        done < <("$CONTAINER_CLI" ps -aq --filter "label=$CIRQUE_RUN_LABEL" 2>/dev/null)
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
    # container networks attached to them.
    local labeled_cids net_name
    local -a networks_to_remove=()
    labeled_cids=$("$CONTAINER_CLI" ps -aq --filter "label=$CIRQUE_RUN_LABEL" 2>/dev/null || true)
    if [[ -n "$labeled_cids" ]]; then
        while IFS= read -r net_name; do
            case "$net_name" in
                "" | bridge | host | none | podman) ;;
                *) networks_to_remove+=("$net_name") ;;
            esac
        done < <(
            # shellcheck disable=SC2086
            "$CONTAINER_CLI" inspect --format '{{range $k,$v := .NetworkSettings.Networks}}{{$k}} {{end}}' $labeled_cids 2>/dev/null |
                tr ' ' '\n' | sort -u || true
        )
        # shellcheck disable=SC2086
        "$CONTAINER_CLI" rm -f $labeled_cids >/dev/null 2>&1 || true
        if ((${#networks_to_remove[@]} > 0)); then
            "$CONTAINER_CLI" network rm "${networks_to_remove[@]}" >/dev/null 2>&1 || true
        fi
    fi
    FLASK_PID=""
    if [[ -f "$LOG_DIR/$CURRENT_TEST"/flask.log ]]; then
        mv "$LOG_DIR/$CURRENT_TEST"/flask.log "$LOG_DIR/$CURRENT_TEST"/flask.log.old
        cat "$LOG_DIR/$CURRENT_TEST"/flask.log.old | sed 's/\\n/\n/g' | sed 's/\\t/ /g' >"$LOG_DIR/$CURRENT_TEST"/flask.log
        rm "$LOG_DIR/$CURRENT_TEST"/flask.log.old
    fi
    __cirquetest_ensure_logs_readable
}

function __cirquetest_ensure_logs_readable() {
    # Container runs as root while host CI steps (e.g. actions/upload-artifact)
    # run non-root; ensure root-created logs and .pcap files are readable.
    if [[ -n "${LOG_DIR:-}" && -d "$LOG_DIR" ]]; then
        chmod -R a+rX "$LOG_DIR" 2>/dev/null || true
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

# Tag for a chip-cirque-device-base image built from the ot-br-posix checkout
# pinned in this tree. Bootstrap uses it when the published <version> image
# bakes a different checkout; cirque_device_base_img.yaml publishes it after an
# ot-br-posix bump.
function cirquetest_base_image_qualified_tag() {
    local cirque_base_dir="$REPO_DIR/integrations/docker/images/stage-2/chip-cirque-device-base"
    local base_version
    base_version=${DOCKER_BUILD_VERSION:-$(sed 's/ .*//' "$cirque_base_dir/version")}
    local cache_hash
    cache_hash=$("$cirque_base_dir/cachekey.sh" | shasum | awk '{ print substr($1, 1, 12) }')
    echo "${base_version}-${cache_hash}"
}

function __cirquetest_should_use_venv() {
    if [[ "${CIRQUE_USE_VENV:-}" = "1" || -n "${VIRTUAL_ENV:-}" ]]; then
        return 0
    fi
    if [[ "${CIRQUE_USE_VENV:-}" = "0" ]]; then
        return 1
    fi
    if [[ "$(id -u)" -ne 0 || "$CIRQUE_CONTAINER_RUNTIME" = "podman" || "$(basename "$CONTAINER_CLI")" = "podman" ]]; then
        return 0
    fi
    return 1
}

function __cirquetest_check_host_deps() {
    if ! command -v socat >/dev/null 2>&1; then
        echo "ERROR: 'socat' is required for Cirque runtime. Please install socat." >&2
        return 1
    fi
    if ! command -v Xvnc >/dev/null 2>&1; then
        echo "WARNING: 'Xvnc' not found; continuing without VNC support (only needed for Xvnc capability)." >&2
    fi
}

function __cirquetest_bootstrap_python() {
    local cirque_repo="$REPO_DIR/third_party/cirque/repo"
    if __cirquetest_should_use_venv; then
        __cirquetest_check_host_deps || return 1
        if [[ ! -x "$CIRQUE_VENV/bin/python3" ]]; then
            mkdir -p "$(dirname "$CIRQUE_VENV")"
            python3 -m venv --system-site-packages "$CIRQUE_VENV"
        fi
        case ":$PATH:" in
            *":$CIRQUE_VENV/bin:"*) ;;
            *) export PATH="$CIRQUE_VENV/bin:$PATH" ;;
        esac
        local venv_python="$CIRQUE_VENV/bin/python3"
        # Isolate from ~/.local so stale user-site packages do not shadow the venv,
        # while --system-site-packages keeps apt-installed gi/dbus available.
        PYTHONNOUSERSITE=1 "$venv_python" -m pip install pycodestyle==2.5.0 wheel 'setuptools<82'
        (
            cd "$cirque_repo"
            PYTHONNOUSERSITE=1 NO_GRPC=1 "$venv_python" -m pip install --no-deps --no-build-isolation -e .
        )
        PYTHONNOUSERSITE=1 "$venv_python" -m pip install -r "$cirque_repo/requirements_nogrpc.txt"
    else
        (
            cd "$cirque_repo"
            pip3 install --break-system-packages pycodestyle==2.5.0 wheel
            make NO_GRPC=1 CONTAINER_CLI="$CONTAINER_CLI" install -j
            pip3 install --break-system-packages -r requirements_nogrpc.txt
        )
    fi
}

function __cirquetest_ensure_image() {
    local image="$1"
    if "$CONTAINER_CLI" image inspect "$image" >/dev/null 2>&1; then
        return 0
    fi
    local pull_err
    pull_err=$(mktemp)
    if "$CONTAINER_CLI" pull "$image" >/dev/null 2>"$pull_err"; then
        rm -f "$pull_err"
        return 0
    fi
    echo "WARNING: failed to pull $image:" >&2
    cat "$pull_err" >&2
    rm -f "$pull_err"
    return 1
}

function cirquetest_bootstrap() {
    set -ex

    __cirquetest_bootstrap_python

    cd "$REPO_DIR"/third_party/cirque/repo
    if [[ -d /home/runner/work/connectedhomeip/connectedhomeip ]]; then
        git config --global --add safe.directory /home/runner/work/connectedhomeip/connectedhomeip
    fi

    local cirque_base_dir="$REPO_DIR/integrations/docker/images/stage-2/chip-cirque-device-base"
    local base_version
    base_version=${DOCKER_BUILD_VERSION:-$(sed 's/ .*//' "$cirque_base_dir/version")}
    local image_ref="ghcr.io/${DOCKER_BUILD_ORG:-project-chip}/${DOCKER_BUILD_IMAGE:-chip-cirque-device-base}"
    local build_args=(--latest --build-arg "OT_BR_POSIX_CHECKOUT=$OT_BR_POSIX_CHECKOUT")
    local build_version="$base_version"
    local have_base_image=false
    if __cirquetest_ensure_image "$image_ref:$base_version"; then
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
            baked_checkout=$("$CONTAINER_CLI" image inspect --format '{{range .Config.Env}}{{println .}}{{end}}' "$image_ref:$base_version" 2>/dev/null | sed -n 's/^OT_BR_POSIX_CHECKOUT=//p' | head -n 1 || true)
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
            build_version=$(cirquetest_base_image_qualified_tag)
        fi
    fi

    # Podman/Buildah rejects tagged references in --cache-from and does not
    # consume Docker BUILDKIT_INLINE_CACHE metadata, so only pass --cache-from
    # for non-Podman CLIs.
    if [[ "$build_version" != "$base_version" && "$(basename "$CONTAINER_CLI")" != "podman" ]]; then
        if [[ "$have_base_image" = true ]]; then
            build_args+=(--cache-from "$image_ref:$base_version")
        elif [[ "$base_version" =~ ^[0-9]+$ ]] && ((10#$base_version > 0)); then
            local prev_image="$image_ref:$((10#$base_version - 1))"
            if __cirquetest_ensure_image "$prev_image"; then
                build_args+=(--cache-from "$prev_image")
            fi
        fi
    fi

    DOCKER_BUILD_VERSION="$build_version" CONTAINER_CLI="$CONTAINER_CLI" "$cirque_base_dir/build.sh" "${build_args[@]}"

    __cirquetest_build_ot_lazy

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

    # After test finished, the container is preserved and networks will not be deleted
    # when running locally, which aids debugging, while CI sets CLEANUP_DOCKER_FOR_CI=1.
    if [[ "$CLEANUP_DOCKER_FOR_CI" = "1" ]]; then
        echo "Do $CONTAINER_CLI network prune"
        # Cirque creates HomeLan networks before attaching containers and does not
        # apply CIRQUE_DOCKER_LABELS to container networks, so prune any remaining
        # unattached networks in CI after __cirquetest_clean_flask removes containers.
        "$CONTAINER_CLI" network prune -f >/dev/null 2>&1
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

    __cirquetest_ensure_logs_readable

    if [[ "$GITHUB_ACTION_RUN" = "1" ]]; then
        echo -e "[$BOLD_YELLOW_TEXT""INFO""$RESET_COLOR] Logs will be uploaded to artifacts."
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

if [[ "${BASH_SOURCE[0]}" = "$0" ]]; then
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
fi
