#!/usr/bin/env bash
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

# Shared host JDK discovery and read-only Docker mount helpers for Cirque
# coverage reporting (sourced by scripts/tests/cirque_tests.sh and
# .github/workflows/cirque.yaml).

cirque_resolve_java_home() {
    local candidate java_home_dir=""
    for candidate in "${JAVA_HOME_17_X64:-}" "${JAVA_HOME:-}"; do
        if [[ -n "$candidate" && -x "$candidate/bin/java" ]]; then
            java_home_dir="$candidate"
            break
        fi
    done
    if [[ -z "$java_home_dir" ]] && command -v java >/dev/null 2>&1; then
        local java_bin_real
        java_bin_real="$(readlink -f "$(command -v java)")"
        java_home_dir="$(dirname "$(dirname "$java_bin_real")")"
    fi
    if [[ -n "$java_home_dir" && -x "$java_home_dir/bin/java" ]]; then
        realpath "$java_home_dir"
        return 0
    fi
    return 1
}

# Appends `--volume <mount>:<mount>:ro` to the named bash array unless
# host_path is already covered by one of the caller's mounted directories.
# Paths under /usr/lib/jvm mount the whole /usr/lib/jvm tree read-only so
# internal Debian/Ubuntu JDK symlinks resolve inside the container.
cirque_append_ro_mount_if_needed() {
    local -n _cirque_mount_args="$1"
    local host_path="$2"
    shift 2

    [[ -n "$host_path" && -d "$host_path" ]] || return 0
    local host_real
    host_real="$(realpath "$host_path")"

    case "$host_real" in
        /usr/lib/jvm | /usr/lib/jvm/*)
            _cirque_mount_args+=(--volume /usr/lib/jvm:/usr/lib/jvm:ro)
            return 0
            ;;
    esac

    local candidate mount_dest mount_real
    for candidate in "$@"; do
        [[ -n "$candidate" ]] || continue
        mount_dest="$(realpath -s -m -- "$candidate")"
        if [[ -n "$mount_dest" && "$mount_dest" != "/" ]]; then
            if [[ "$host_real" == "$mount_dest" || "$host_real" == "$mount_dest"/* ]]; then
                return 0
            fi
        fi
        if [[ -e "$candidate" ]]; then
            mount_real="$(realpath -- "$candidate")"
            if [[ -n "$mount_real" && "$mount_real" != "/" ]]; then
                if [[ "$host_real" == "$mount_real" || "$host_real" == "$mount_real"/* ]]; then
                    return 0
                fi
            fi
        fi
    done

    _cirque_mount_args+=(--volume "$host_real:$host_real:ro")
}

# Appends `--env JAVA_HOME=<java_home_real>` and any needed read-only volume
# mount to the named bash array.
cirque_append_java_docker_args() {
    local arr_name="$1"
    local -n _cirque_java_args="$arr_name"
    local java_home_real="$2"
    shift 2

    [[ -n "$java_home_real" && -x "$java_home_real/bin/java" ]] || return 1
    _cirque_java_args+=(--env "JAVA_HOME=$java_home_real")
    cirque_append_ro_mount_if_needed "$arr_name" "$java_home_real" "$@"
}
