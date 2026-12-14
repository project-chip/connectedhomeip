#!/usr/bin/env bash

#
# Copyright (c) 2022 Project CHIP Authors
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

set -e

BUILD_DEBUG=false
BUILD_ALL_CLUSTERS=false
BUILD_TV_APP=false
BUILD_TV_CASTING_APP=false
EXPLICIT_TARGET=false

while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug-only)
            BUILD_DEBUG=true
            EXPLICIT_TARGET=true
            shift
            ;;
        --all-clusters-only)
            BUILD_ALL_CLUSTERS=true
            EXPLICIT_TARGET=true
            shift
            ;;
        --tv-app-only)
            BUILD_TV_APP=true
            EXPLICIT_TARGET=true
            shift
            ;;
        --tv-casting-app-only)
            BUILD_TV_CASTING_APP=true
            EXPLICIT_TARGET=true
            shift
            ;;
        *)
            echo "Unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

if [[ "$EXPLICIT_TARGET" == false ]]; then
    BUILD_DEBUG=true
    BUILD_ALL_CLUSTERS=true
    BUILD_TV_APP=true
    BUILD_TV_CASTING_APP=true
fi

CHIP_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
if [[ -z "${CHIP_ROOT_PATH}" ]]; then
    CHIP_ROOT_PATH=""
fi

set -x

env

cd "${ROOT_PATH:-$CHIP_ROOT}"

IS_CI=false
if [[ "${GITHUB_ACTION_RUN:-0}" == "1" ]]; then
    IS_CI=true
else
    case "${CI:-}" in
        "" | 0 | [Ff][Aa][Ll][Ss][Ee] | [Nn][Oo] | [Oo][Ff][Ff])
            ;;
        *)
            IS_CI=true
            ;;
    esac
fi

if [[ "$IS_CI" != true ]]; then
    echo "Ensure submodules for Linux builds are checked out"
    ./scripts/checkout_submodules.py --allow-changing-global-git-config --shallow --platform linux
fi

echo "Setup build environment"
source "./scripts/activate.sh"

# Enable standalone_chip_tool_build=false: OnOffClusterTest is not in CIRQUE_TESTS,
# and skipping standalone chip-tool + building only Cirque's required targets cuts
# out/debug from ~4,054 ninja steps to ~1,896.
DEBUG_GN_ARGS=(
    'target_os="all"'
    'chip_logging_backend="stdio"'
    'chip_build_tests=false'
    'chip_enable_wifi=false'
    'chip_im_force_fabric_quota_check=true'
    'enable_default_builds=false'
    'enable_host_gcc_build=true'
    'enable_standalone_chip_tool_build=false'
    'enable_linux_lit_icd_app_build=true'
    'chip_device_config_enable_joint_fabric=true'
)

# Disable Thread MeshCoP proxy (third_party/ot-commissioner + libevent) since
# Cirque Linux E2E apps do not use it.
STANDALONE_APP_ARGS=(
    'chip_inet_config_enable_ipv4=false'
    'chip_logging_backend="stdio"'
    'chip_build_tests=false'
    'chip_im_force_fabric_quota_check=true'
    'chip_support_thread_meshcop=false'
)

USE_CCACHE=false
if [[ "${CCACHE_DISABLE:-0}" != "1" ]] && command -v ccache >/dev/null 2>&1; then
    USE_CCACHE=true
    export CCACHE_NOHASHDIR=1
    export CCACHE_BASEDIR="$CHIP_ROOT"
    if [[ "$IS_CI" == true ]]; then
        if [[ -z "${CCACHE_DIR:-}" ]]; then
            export CCACHE_DIR="$CHIP_ROOT/.ccache"
        fi
        export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-5G}"
    fi
    export CCACHE_COMPILERCHECK="content"
    export CCACHE_SLOPPINESS="include_file_mtime,time_macros"
    export CCACHE_COMPRESS=1
    export CCACHE_COMPRESSLEVEL=6
    if [[ -n "${CCACHE_DIR:-}" ]]; then
        mkdir -p "$CCACHE_DIR"
    fi
    DEBUG_GN_ARGS+=('pw_command_launcher="ccache"')
    STANDALONE_APP_ARGS+=('pw_command_launcher="ccache"')
fi

if [[ "${CIRQUE_COVERAGE:-0}" == "1" ]]; then
    echo "Enabling code coverage instrumentation (use_coverage=true)"
    DEBUG_GN_ARGS+=('use_coverage=true')
    STANDALONE_APP_ARGS+=('use_coverage=true')
fi

echo "Build: GN configure"
gn_pids=()

if [[ "$BUILD_DEBUG" == true ]]; then
    mkdir -p out/debug
    gn --root="$CHIP_ROOT" gen --check --fail-on-unused-args out/debug --args="${DEBUG_GN_ARGS[*]}" &
    gn_pids+=($!)
fi

if [[ "$BUILD_ALL_CLUSTERS" == true ]]; then
    mkdir -p out/debug/standalone
    # Enable Wi-Fi so BleMobileDeviceTest (--network wifi) and WiFiSwitchNetworkTest
    # can provision the app over BLE/Wi-Fi.
    gn --root="$CHIP_ROOT/examples/all-clusters-app/linux" gen --check --fail-on-unused-args out/debug/standalone --args="${STANDALONE_APP_ARGS[*]} chip_enable_wifi=true" &
    gn_pids+=($!)
fi

if [[ "$BUILD_TV_APP" == true ]]; then
    mkdir -p out/debug/tv-app
    # Disable Wi-Fi for tv-app, which communicates over IP/mDNS and uses the
    # default Linux OpenSSL crypto backend matching chip-cirque-device-base.
    gn --root="$CHIP_ROOT/examples/tv-app/linux" gen --check --fail-on-unused-args out/debug/tv-app --args="${STANDALONE_APP_ARGS[*]} chip_enable_wifi=false" &
    gn_pids+=($!)
fi

if [[ "$BUILD_TV_CASTING_APP" == true ]]; then
    mkdir -p out/debug/tv-casting-app
    gn --root="$CHIP_ROOT/examples/tv-casting-app/linux" gen --check --fail-on-unused-args out/debug/tv-casting-app --args="${STANDALONE_APP_ARGS[*]} chip_enable_wifi=false" &
    gn_pids+=($!)
fi

gn_failed=0
for pid in "${gn_pids[@]}"; do
    wait "$pid" || gn_failed=1
done
if ((gn_failed != 0)); then
    exit 1
fi

# Run ninja builds sequentially to avoid OOM on 4-vCPU/16GB CI runners while
# still reusing ccache entries across builds.
if [[ "$BUILD_DEBUG" == true ]]; then
    echo "Build: Ninja build (only the targets needed for Cirque tests)"
    time ninja -C out/debug \
        linux_x64_gcc/chip-echo-requester \
        linux_x64_gcc/chip-echo-responder \
        linux_x64_gcc/chip-im-initiator \
        linux_x64_gcc/chip-im-responder \
        linux_x64_gcc/gen/src/controller/python/matter-controller-wheels.pw_pystamp \
        linux_x64_gcc/phony/src/python_testing/matter_testing_infrastructure/matter-testing.wheel \
        linux_lit_icd_app
fi

if [[ "$BUILD_ALL_CLUSTERS" == true ]]; then
    echo "Build: Build all-clusters-app which has different configs than some other samples above."
    time ninja -C out/debug/standalone
fi

if [[ "$BUILD_TV_APP" == true ]]; then
    echo "Build: Build tv-app for TvCastingTest."
    time ninja -C out/debug/tv-app
fi

if [[ "$BUILD_TV_CASTING_APP" == true ]]; then
    echo "Build: Build tv-casting-app for TvCastingTest."
    time ninja -C out/debug/tv-casting-app
fi

if [[ "$USE_CCACHE" == true ]]; then
    ccache --show-stats || true
fi
