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

from __future__ import annotations

import argparse
import contextlib
import glob
import json
import logging
import mmap
import os
import re
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

logger = logging.getLogger(__name__)

SUBSYSTEMS = [
    ("src/app", "src/app/"),
    ("src/transport", "src/transport/"),
    ("src/protocols", "src/protocols/"),
    ("src/ble", "src/ble/"),
    ("src/inet", "src/inet/"),
    ("src/platform/Linux", "src/platform/Linux/"),
    ("src/platform/android", "src/platform/android/"),
    ("src/controller", "src/controller/"),
    ("examples/android", "examples/android/"),
    ("examples/tv-casting-app/android", "examples/tv-casting-app/android/"),
    ("examples/tv-app/android", "examples/tv-app/android/"),
    ("examples", "examples/"),
]

EXCLUDE_PATTERNS = [
    "*/zzz_generated/*",
    "*/connectedhomeip/third_party/*",
    "/usr/*",
    "*/src/app/util/mock/*",
    "*/tests/*",
    "*/testing/*",
]


def _parse_fn_record(body: str) -> tuple[int, int | None, str] | None:
    """Parses 2-field FN:<line>,<name> or 3-field FN:<start>,<end>,<name>."""
    parts = body.split(",", 2)
    if len(parts) < 2:
        return None
    try:
        start_line = int(parts[0])
    except ValueError:
        return None
    if len(parts) == 3:
        try:
            end_line = int(parts[1])
            return start_line, end_line, parts[2]
        except ValueError:
            # 2-field FN whose C++ function name contains a comma.
            return start_line, None, f"{parts[1]},{parts[2]}"
    return start_line, None, parts[1]


def parse_lcov_info(info_content: str) -> dict[str, dict[str, int]]:
    """
    Parses lcov/info tracefile content into file-level line and function coverage statistics.
    Merges duplicate SF records for the same file by unioning lines/functions and summing hits.
    Returns:
        dict[source_path, {"lines_found": int, "lines_hit": int, "functions_found": int, "functions_hit": int}]
    """
    merged: dict[str, dict] = {}
    current_file = None
    rec_lines: dict[int, int] = {}
    rec_funcs: dict[str, int] = {}
    rec_lf = 0
    rec_lh = 0
    rec_fnf = 0
    rec_fnh = 0

    for line in info_content.splitlines():
        line = line.strip()
        if line.startswith("SF:"):
            current_file = line[3:].strip()
            rec_lines = {}
            rec_funcs = {}
            rec_lf = 0
            rec_lh = 0
            rec_fnf = 0
            rec_fnh = 0
        elif line.startswith("DA:"):
            # Format: DA:<line_number>,<execution_count>[,<checksum>]
            parts = line[3:].split(",")
            if len(parts) >= 2:
                try:
                    lineno = int(parts[0])
                    hits = int(parts[1])
                    rec_lines[lineno] = rec_lines.get(lineno, 0) + hits
                except ValueError:
                    pass
        elif line.startswith("FN:"):
            parsed = _parse_fn_record(line[3:])
            if parsed is not None:
                rec_funcs.setdefault(parsed[2], 0)
        elif line.startswith("FNDA:"):
            parts = line[5:].split(",", 1)
            if len(parts) == 2:
                try:
                    hits = int(parts[0])
                    rec_funcs[parts[1]] = rec_funcs.get(parts[1], 0) + hits
                except ValueError:
                    pass
        elif line.startswith("LF:"):
            with contextlib.suppress(ValueError):
                rec_lf = int(line[3:])
        elif line.startswith("LH:"):
            with contextlib.suppress(ValueError):
                rec_lh = int(line[3:])
        elif line.startswith("FNF:"):
            with contextlib.suppress(ValueError):
                rec_fnf = int(line[4:])
        elif line.startswith("FNH:"):
            with contextlib.suppress(ValueError):
                rec_fnh = int(line[4:])
        elif line == "end_of_record":
            if current_file:
                entry = merged.setdefault(
                    current_file,
                    {
                        "line_hits": {},
                        "func_hits": {},
                        "fallback_lf": 0,
                        "fallback_lh": 0,
                        "fallback_fnf": 0,
                        "fallback_fnh": 0,
                    },
                )
                if rec_lines:
                    for ln, count in rec_lines.items():
                        entry["line_hits"][ln] = entry["line_hits"].get(ln, 0) + count
                elif rec_lf > 0 or rec_lh > 0:
                    entry["fallback_lf"] = max(entry["fallback_lf"], rec_lf)
                    entry["fallback_lh"] = min(
                        entry["fallback_lf"], entry["fallback_lh"] + rec_lh
                    )
                if rec_funcs:
                    for fn_name, count in rec_funcs.items():
                        entry["func_hits"][fn_name] = (
                            entry["func_hits"].get(fn_name, 0) + count
                        )
                elif rec_fnf > 0 or rec_fnh > 0:
                    entry["fallback_fnf"] = max(entry["fallback_fnf"], rec_fnf)
                    entry["fallback_fnh"] = min(
                        entry["fallback_fnf"], entry["fallback_fnh"] + rec_fnh
                    )
            current_file = None

    files_stats: dict[str, dict[str, int]] = {}
    for sf_path, entry in merged.items():
        if entry["line_hits"]:
            lines_found = len(entry["line_hits"])
            lines_hit = sum(1 for c in entry["line_hits"].values() if c > 0)
        else:
            lines_found = entry["fallback_lf"]
            lines_hit = entry["fallback_lh"]
        if entry["func_hits"]:
            functions_found = len(entry["func_hits"])
            functions_hit = sum(1 for c in entry["func_hits"].values() if c > 0)
        else:
            functions_found = entry["fallback_fnf"]
            functions_hit = entry["fallback_fnh"]
        files_stats[sf_path] = {
            "lines_found": lines_found,
            "lines_hit": lines_hit,
            "functions_found": functions_found,
            "functions_hit": functions_hit,
        }
    return files_stats


def compute_metrics(files_stats: dict[str, dict[str, int]], chip_root: Path | None = None) -> dict:
    """
    Aggregates file stats into overall and per-subsystem metrics.
    """
    total_lf = 0
    total_lh = 0
    total_fnf = 0
    total_fnh = 0

    subsystem_aggregates = {
        name: {"lines_found": 0, "lines_hit": 0, "functions_found": 0, "functions_hit": 0, "file_count": 0}
        for name, _ in SUBSYSTEMS
    }

    chip_root_str = str(chip_root.resolve()) if chip_root else ""

    for file_path, stats in files_stats.items():
        total_lf += stats["lines_found"]
        total_lh += stats["lines_hit"]
        total_fnf += stats["functions_found"]
        total_fnh += stats["functions_hit"]

        # Normalize relative to repo root if present
        rel_path = file_path
        if chip_root_str and rel_path.startswith(chip_root_str):
            rel_path = os.path.relpath(rel_path, chip_root_str)

        for name, prefix in SUBSYSTEMS:
            if rel_path.startswith(prefix) or f"/{prefix}" in rel_path:
                subsystem_aggregates[name]["lines_found"] += stats["lines_found"]
                subsystem_aggregates[name]["lines_hit"] += stats["lines_hit"]
                subsystem_aggregates[name]["functions_found"] += stats["functions_found"]
                subsystem_aggregates[name]["functions_hit"] += stats["functions_hit"]
                subsystem_aggregates[name]["file_count"] += 1
                break

    line_pct = (total_lh / total_lf * 100.0) if total_lf > 0 else 0.0
    func_pct = (total_fnh / total_fnf * 100.0) if total_fnf > 0 else 0.0

    subsystems_output = {}
    for name, _ in SUBSYSTEMS:
        s = subsystem_aggregates[name]
        s_lf = s["lines_found"]
        s_lh = s["lines_hit"]
        s_fnf = s["functions_found"]
        s_fnh = s["functions_hit"]
        subsystems_output[name] = {
            "file_count": s["file_count"],
            "lines_found": s_lf,
            "lines_hit": s_lh,
            "line_coverage_pct": round((s_lh / s_lf * 100.0) if s_lf > 0 else 0.0, 2),
            "functions_found": s_fnf,
            "functions_hit": s_fnh,
            "function_coverage_pct": round((s_fnh / s_fnf * 100.0) if s_fnf > 0 else 0.0, 2),
        }

    return {
        "overall": {
            "total_files": len(files_stats),
            "lines_found": total_lf,
            "lines_hit": total_lh,
            "line_coverage_pct": round(line_pct, 2),
            "functions_found": total_fnf,
            "functions_hit": total_fnh,
            "function_coverage_pct": round(func_pct, 2),
        },
        "subsystems": subsystems_output,
    }


def generate_markdown_summary(summary_data: dict, title: str = "Matter Virtual-Home Coverage Summary") -> str:
    overall = summary_data["overall"]
    subsystems = summary_data["subsystems"]

    lines = [
        f"# {title}",
        "",
        "## Overall Coverage",
        "",
        "| Metric | Total | Covered | Coverage % |",
        "| :--- | :--- | :--- | :--- |",
        f"| **Lines** | {overall['lines_found']:,} | {overall['lines_hit']:,} | **{overall['line_coverage_pct']:.2f}%** |",
        f"| **Functions** | {overall['functions_found']:,} | {overall['functions_hit']:,} | **{overall['function_coverage_pct']:.2f}%** |",
        f"| **Instrumented Files** | {overall['total_files']:,} | - | - |",
        "",
        "## Subsystem Breakdown",
        "",
        "| Subsystem | Files | Lines Total | Lines Hit | Line % | Funcs Total | Funcs Hit | Func % |",
        "| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |",
    ]

    for name, _ in SUBSYSTEMS:
        s = subsystems.get(name, {})
        lf = s.get("lines_found", 0)
        lh = s.get("lines_hit", 0)
        lp = s.get("line_coverage_pct", 0.0)
        fnf = s.get("functions_found", 0)
        fnh = s.get("functions_hit", 0)
        fp = s.get("function_coverage_pct", 0.0)
        files = s.get("file_count", 0)
        lines.append(f"| `{name}` | {files} | {lf:,} | {lh:,} | {lp:.2f}% | {fnf:,} | {fnh:,} | {fp:.2f}% |")

    lines.append("")
    return "\n".join(lines)


def run_command(
    cmd: list[str], check: bool = True, capture_output: bool = True,
    timeout: int | None = None
) -> subprocess.CompletedProcess:
    logger.info("Executing: %s", " ".join(cmd))
    return subprocess.run(
        cmd,
        check=check,
        stdout=subprocess.PIPE if capture_output else None,
        stderr=subprocess.PIPE if capture_output else None,
        text=True,
        timeout=timeout,
    )


# lcov and genhtml exit before doing any work when --ignore-errors names a
# category they do not know. Categories differ across lcov versions: lcov 2.0
# (the chip-build-cirque CI image) rejects 'range', which lcov 2.4 accepts.
_UNKNOWN_IGNORE_ERROR_RE = re.compile(
    r"unknown argument for --ignore-errors:\s*'?([\w-]+)'?")


def run_with_supported_ignore_errors(
    base_cmd: list[str], ignore_errors: list[str], check: bool = True,
    timeout: int | None = None
) -> subprocess.CompletedProcess:
    """Runs an lcov/genhtml command, dropping rejected --ignore-errors values.

    Retries without each category the installed tool reports as unknown, so a
    single category list works across lcov versions.
    """
    categories = list(ignore_errors)
    while True:
        cmd = list(base_cmd)
        if categories:
            cmd += ["--ignore-errors", ",".join(categories)]
        res = run_command(cmd, check=False, timeout=timeout)
        if res.returncode != 0:
            match = _UNKNOWN_IGNORE_ERROR_RE.search(res.stderr or "")
            if match and match.group(1) in categories:
                logger.warning(
                    "%s does not support --ignore-errors category '%s'; "
                    "retrying without it", base_cmd[0], match.group(1))
                categories.remove(match.group(1))
                continue
            if check:
                raise subprocess.CalledProcessError(
                    res.returncode, cmd, output=res.stdout, stderr=res.stderr)
        return res


def detect_gcov_tool(out_dir: Path) -> str:
    """Auto-detect gcov tool matching the version of .gcno files in out_dir."""
    env_gcov = os.environ.get("CIRQUE_GCOV_TOOL")
    if env_gcov:
        found = shutil.which(env_gcov)
        if found:
            return found

    target_major = None
    for gcno_file in out_dir.rglob("*.gcno"):
        try:
            with open(gcno_file, "rb") as f:
                magic = f.read(4)
                ver_bytes = f.read(4)
                # GCC gcno magic is b"oncg" (little-endian)
                # ver_bytes in little-endian: e.g. b"*33B" -> "B33*" (GCC 13)
                if magic == b"oncg" and len(ver_bytes) == 4:
                    ver_str = ver_bytes[::-1].decode("ascii", errors="ignore")
                    if (
                        ver_str.startswith("B")
                        and len(ver_str) >= 2
                        and ver_str[1].isdigit()
                    ):
                        target_major = str(10 + int(ver_str[1]))
                        break
                    if (
                        ver_str.startswith("A")
                        and len(ver_str) >= 2
                        and ver_str[1].isdigit()
                    ):
                        target_major = str(int(ver_str[1]))
                        break
        except (OSError, UnicodeDecodeError) as e:
            logger.debug("Failed reading gcno file %s: %s", gcno_file, e)

    candidates = []
    if target_major:
        candidates.append(f"gcov-{target_major}")
    candidates.extend(["gcov-13", "gcov-14", "gcov-15", "gcov"])

    for candidate in candidates:
        found = shutil.which(candidate)
        if found:
            return found
    return "gcov"


def detect_lcov_parallel_jobs() -> int:
    """Returns the job count to pass to lcov/genhtml --parallel, or 0 if unused.

    lcov >= 2.0 supports `--parallel N`; older releases reject the flag, so the
    version is probed first. CIRQUE_COVERAGE_JOBS overrides the job count
    (0 or 1 disables parallel processing).
    """
    override = os.environ.get("CIRQUE_COVERAGE_JOBS", "").strip()
    try:
        out = subprocess.run(["lcov", "--version"], capture_output=True,
                             text=True, timeout=30, check=False).stdout
    except (OSError, subprocess.SubprocessError):
        return 0
    match = re.search(r"(\d+)\.(\d+)", out or "")
    if not match or int(match.group(1)) < 2:
        return 0
    if override:
        try:
            jobs = int(override)
        except ValueError:
            jobs = 0
    else:
        jobs = os.cpu_count() or 1
    return jobs if jobs > 1 else 0


def coverage_capture_timeout() -> int:
    """Returns the per-command lcov timeout in seconds (CIRQUE_COVERAGE_TIMEOUT)."""
    try:
        return max(60, int(os.environ.get("CIRQUE_COVERAGE_TIMEOUT", "1800")))
    except ValueError:
        return 1800


def canonicalize_lcov_symlinks(raw_info: Path, chip_root: Path) -> None:
    """Normalizes CI workspace prefixes and GN example symlink paths back to chip_root."""
    if not raw_info.exists():
        return
    chip_root_str = str(chip_root.resolve())
    content = raw_info.read_text(errors="replace")
    updated_lines = []
    changed = False
    for line in content.splitlines():
        if line.startswith("SF:"):
            path = line[3:]
            # Unconditionally normalize CI container/runner checkout prefixes
            # (e.g. /__w/connectedhomeip/connectedhomeip/...) to chip_root.
            path = re.sub(
                r"^(/__w/[^/]+/[^/]+|/home/runner/work/[^/]+/[^/]+)(?=/|$)",
                chip_root_str,
                path,
            )
            path = re.sub(r"/examples/.+?/third_party/connectedhomeip/", "/", path)
            if "/../" in path or "/./" in path:
                path = os.path.normpath(path)
            if not path.startswith(chip_root_str + "/"):
                m = re.search(r"/(src|examples)/.*", path)
                if m:
                    suffix = m.group(0).lstrip("/")
                    if (chip_root / suffix).exists():
                        path = f"{chip_root_str}/{suffix}"
            new_line = f"SF:{path}"
            if new_line != line:
                changed = True
            updated_lines.append(new_line)
        else:
            updated_lines.append(line)
    if changed:
        raw_info.write_text("\n".join(updated_lines) + "\n")


def _file_line_count(
    sf_path: str, cache: dict[str, int | None]
) -> int | None:
    if sf_path in cache:
        return cache[sf_path]
    try:
        p = Path(sf_path)
        cache[sf_path] = (
            len(p.read_bytes().splitlines()) if p.is_file() else None
        )
    except OSError:
        cache[sf_path] = None
    return cache[sf_path]


def sanitize_lcov_out_of_range_lines(info_path: Path) -> int:
    """Drops DA/BRDA/FN records exceeding the source file's physical line count.

    Clang's `llvm-cov export -format=lcov` can emit an EOF counter at
    `line_count + 1` (e.g. `DA:85,...` on 84-line `StatusCodeList.h`), which
    causes `genhtml` parallel workers to abort with a `(range)` error before
    writing `html/index.html`.
    """
    if not info_path.exists():
        return 0
    line_count_cache: dict[str, int | None] = {}
    content = info_path.read_text(errors="replace")
    out_lines: list[str] = []
    current_max_line: int | None = None
    removed = 0
    block_removed = 0
    block_da_total = 0
    block_da_hit = 0
    stripped_funcs: set = set()
    block_fn_total = 0
    block_fn_hit = 0

    for line in content.splitlines():
        stripped = line.strip()
        if stripped.startswith("SF:"):
            sf_path = stripped[3:].strip()
            current_max_line = _file_line_count(sf_path, line_count_cache)
            block_removed = 0
            block_da_total = 0
            block_da_hit = 0
            stripped_funcs.clear()
            block_fn_total = 0
            block_fn_hit = 0
            out_lines.append(line)
        elif current_max_line is not None and stripped.startswith("DA:"):
            parts = stripped[3:].split(",")
            try:
                lineno = int(parts[0])
                hit = int(parts[1]) if len(parts) > 1 else 0
            except ValueError:
                out_lines.append(line)
                continue
            if lineno > current_max_line or lineno < 1:
                removed += 1
                block_removed += 1
                continue
            block_da_total += 1
            if hit > 0:
                block_da_hit += 1
            out_lines.append(line)
        elif current_max_line is not None and stripped.startswith("FN:"):
            parsed_fn = _parse_fn_record(stripped[3:])
            if parsed_fn is None:
                out_lines.append(line)
                continue
            start_line, end_line, func_name = parsed_fn
            out_of_range = (
                start_line > current_max_line
                or start_line < 1
                or (end_line is not None and (end_line > current_max_line or end_line < 1))
            )
            if out_of_range:
                stripped_funcs.add(func_name)
                removed += 1
                block_removed += 1
                continue
            block_fn_total += 1
            out_lines.append(line)
        elif current_max_line is not None and stripped.startswith("FNDA:"):
            parts = stripped[5:].split(",", 1)
            if len(parts) > 1 and parts[1] in stripped_funcs:
                removed += 1
                block_removed += 1
                continue
            try:
                if int(parts[0]) > 0:
                    block_fn_hit += 1
            except ValueError:
                pass
            out_lines.append(line)
        elif current_max_line is not None and stripped.startswith("BRDA:"):
            first_field = stripped[5:].split(",", 1)[0]
            try:
                lineno = int(first_field)
            except ValueError:
                out_lines.append(line)
                continue
            if lineno > current_max_line or lineno < 1:
                removed += 1
                block_removed += 1
                continue
            out_lines.append(line)
        elif stripped.startswith("FNF:") and stripped_funcs:
            out_lines.append(f"FNF:{block_fn_total}")
        elif stripped.startswith("FNH:") and stripped_funcs:
            out_lines.append(f"FNH:{block_fn_hit}")
        elif stripped.startswith("LF:") and block_removed > 0:
            out_lines.append(f"LF:{block_da_total}")
        elif stripped.startswith("LH:") and block_removed > 0:
            out_lines.append(f"LH:{block_da_hit}")
        elif stripped == "end_of_record":
            current_max_line = None
            block_removed = 0
            stripped_funcs.clear()
            block_fn_total = 0
            block_fn_hit = 0
            out_lines.append(line)
        else:
            out_lines.append(line)

    if removed > 0:
        info_path.write_text("\n".join(out_lines) + "\n")
        logger.info("Sanitized %d out-of-range coverage line record(s) in %s",
                    removed, info_path)
    return removed


# clang-built ARM32 Silabs apps (scripts/build/gn_gen_cirque_silabs_arm32.sh
# with CIRQUE_COVERAGE=1) write LLVM .profraw files instead of gcov .gcda.
LLVM_COVERAGE_BINARIES = [
    "out/arm-silabs/chip-silabs-lighting-app",
    "out/arm-silabs-thread/chip-silabs-lit-icd-app",
    "out/arm-silabs-thread/chip-silabs-lock-app",
    "out/android-x64-chip-tool/lib/jni/x86_64/libCHIPController.so",
    "out/android-x64-tv-casting-app/lib/jni/x86_64/libTvCastingApp.so",
    "out/android-x64-tv-server/lib/jni/x86_64/libTvApp.so",
]


def has_llvm_coverage_mapping(binary: Path) -> bool:
    """Returns True if binary was built with -fcoverage-mapping."""
    try:
        with open(binary, "rb") as f, mmap.mmap(
                f.fileno(), 0, access=mmap.ACCESS_READ) as data:
            return data.find(b"__llvm_covmap") != -1
    except (OSError, ValueError):
        return False


def _find_llvm_tool(
    tool_name: str, chip_root: Path, *, prefer_ndk: bool = False
) -> Path | None:
    ndk_candidates: list[Path] = []
    for env_var in ("ANDROID_NDK_ROOT", "ANDROID_NDK_HOME"):
        ndk_root = os.environ.get(env_var)
        if ndk_root:
            ndk_candidates.append(
                Path(ndk_root) / "toolchains/llvm/prebuilt/linux-x86_64/bin" / tool_name
            )
    for pattern in (
        "/opt/android/*/toolchains/llvm/prebuilt/linux-x86_64/bin/" + tool_name,
        "/opt/android/sdk/ndk/*/toolchains/llvm/prebuilt/linux-x86_64/bin/" + tool_name,
    ):
        ndk_candidates.extend(
            sorted((Path(p) for p in glob.glob(pattern)), reverse=True)
        )

    host_candidates: list[Path] = [
        chip_root / ".environment/cipd/packages/pigweed/bin" / tool_name,
    ]
    for name in (
        tool_name,
        *(f"{tool_name}-{v}" for v in (21, 20, 19, 18, 17, 16, 15, 14, 13)),
    ):
        found = shutil.which(name)
        if found:
            host_candidates.append(Path(found))
    for pattern in (
        "/usr/lib/llvm-*/bin/" + tool_name,
        "/opt/*/bin/" + tool_name,
    ):
        host_candidates.extend(
            sorted((Path(p) for p in glob.glob(pattern)), reverse=True)
        )

    candidates = (
        [*ndk_candidates, *host_candidates]
        if prefer_ndk
        else [*host_candidates, *ndk_candidates]
    )
    for candidate in candidates:
        if os.access(str(candidate), os.X_OK):
            return candidate
    return None


def _is_android_binary(binary: Path, chip_root: Path) -> bool:
    try:
        rel = binary.resolve().relative_to(chip_root.resolve()).as_posix()
    except ValueError:
        rel = binary.as_posix()
    return rel.startswith("out/android-") or "/out/android-" in rel


def append_llvm_profraw_coverage(
    out_dir, output_dir, chip_root, raw_info, timeout: int | None = None
):
    profraw_files = sorted((out_dir / "profraw").rglob("*.profraw"))
    if not profraw_files:
        return False

    binaries = [chip_root / b for b in LLVM_COVERAGE_BINARIES]
    for so in chip_root.glob("out/android-*/lib/jni/*/*.so"):
        if so not in binaries:
            binaries.append(so)

    binaries = [b for b in binaries if has_llvm_coverage_mapping(b)]
    if not binaries:
        return False

    if timeout is None:
        timeout = coverage_capture_timeout()

    android_binaries = [b for b in binaries if _is_android_binary(b, chip_root)]
    host_binaries = [b for b in binaries if not _is_android_binary(b, chip_root)]

    # Group binaries by matching (llvm-profdata, llvm-cov) toolchain pair so
    # Android NDK .profraw/.so use NDK LLVM tools while ARM32/host binaries use
    # Pigweed/system LLVM tools. When both resolve to the same pair, merge once.
    tool_groups: dict[tuple[Path, Path], list[Path]] = {}
    for group_bins, prefer_ndk in ((host_binaries, False), (android_binaries, True)):
        if not group_bins:
            continue
        llvm_profdata = _find_llvm_tool(
            "llvm-profdata", chip_root, prefer_ndk=prefer_ndk
        )
        llvm_cov = _find_llvm_tool("llvm-cov", chip_root, prefer_ndk=prefer_ndk)
        if llvm_profdata is None or llvm_cov is None:
            logger.warning(
                "Skipping LLVM profraw coverage (prefer_ndk=%s): "
                "llvm-profdata=%s llvm-cov=%s",
                prefer_ndk,
                llvm_profdata,
                llvm_cov,
            )
            continue
        pair = (llvm_profdata.resolve(), llvm_cov.resolve())
        tool_groups.setdefault(pair, []).extend(group_bins)

    if not tool_groups:
        return False

    ignore_regex = "|".join([
        f"^{re.escape(str(chip_root.resolve()))}/third_party/.*",
        r".*/third_party/connectedhomeip/third_party/.*",
        r".*/zzz_generated/.*",
        r"^/usr/include/.*",
        r"^/usr/lib/.*",
        r".*/src/app/util/mock/.*",
        r".*/src/.*/tests/.*",
        r".*/src/.*/testing/.*",
    ])

    all_lcov_chunks: list[str] = []
    for idx, ((llvm_profdata, llvm_cov), group_bins) in enumerate(tool_groups.items()):
        profdata = output_dir / (
            "llvm_merged.profdata" if idx == 0 else f"llvm_merged_{idx}.profdata"
        )
        tmp_profdata = output_dir / f"tmp_{idx}.profdata"

        t_merge = time.monotonic()
        merged_ok = False
        try:
            subprocess.run(
                [
                    str(llvm_profdata),
                    "merge",
                    "-sparse",
                    *map(str, profraw_files),
                    "-o",
                    str(profdata),
                ],
                check=True,
                capture_output=True,
                timeout=timeout,
            )
            merged_ok = True
        except subprocess.TimeoutExpired as e:
            logger.warning(
                "llvm-profdata batch merge timed out after %ss: %s", timeout, e
            )
        except subprocess.CalledProcessError:
            valid_files = []
            for f in profraw_files:
                try:
                    subprocess.run(
                        [
                            str(llvm_profdata),
                            "merge",
                            "-sparse",
                            str(f),
                            "-o",
                            str(tmp_profdata),
                        ],
                        check=True,
                        capture_output=True,
                        timeout=timeout,
                    )
                    valid_files.append(f)
                except subprocess.SubprocessError:
                    pass
            tmp_profdata.unlink(missing_ok=True)
            if valid_files:
                try:
                    subprocess.run(
                        [
                            str(llvm_profdata),
                            "merge",
                            "-sparse",
                            *map(str, valid_files),
                            "-o",
                            str(profdata),
                        ],
                        check=True,
                        capture_output=True,
                        timeout=timeout,
                    )
                    merged_ok = True
                except subprocess.SubprocessError as e:
                    logger.warning("llvm-profdata merge failed: %s", e)
        logger.info(
            "CIRQUE_COVERAGE_TIMINGS: llvm merge=%.2fs",
            time.monotonic() - t_merge,
        )
        if not merged_ok:
            logger.warning(
                "Failed to merge any .profraw files with %s for %d binary(ies)",
                llvm_profdata,
                len(group_bins),
            )
            continue

        def _export_binary(
            binary: Path, _llvm_cov: Path = llvm_cov, _profdata: Path = profdata
        ) -> str:
            export_cmd = [
                str(_llvm_cov),
                "export",
                "-format=lcov",
                "-ignore-filename-regex",
                ignore_regex,
                "-instr-profile",
                str(_profdata),
                "-object",
                str(binary),
            ]
            try:
                return subprocess.run(
                    export_cmd,
                    check=True,
                    capture_output=True,
                    text=True,
                    timeout=timeout,
                ).stdout
            except subprocess.TimeoutExpired as e:
                logger.warning(
                    "llvm-cov export timed out after %ss for %s: %s",
                    timeout,
                    binary,
                    e,
                )
                return ""
            except subprocess.CalledProcessError as e:
                logger.warning(
                    "llvm-cov export failed for %s: %s\nStderr: %s",
                    binary,
                    e,
                    e.stderr,
                )
                return ""

        t_export = time.monotonic()
        max_workers = min(len(group_bins), os.cpu_count() or 1)
        with ThreadPoolExecutor(max_workers=max_workers) as executor:
            lcov_chunks = [
                out for out in executor.map(_export_binary, group_bins) if out.strip()
            ]
        logger.info(
            "CIRQUE_COVERAGE_TIMINGS: llvm export=%.2fs",
            time.monotonic() - t_export,
        )
        all_lcov_chunks.extend(lcov_chunks)

    if not all_lcov_chunks:
        return False
    with open(raw_info, "a") as f:
        for chunk in all_lcov_chunks:
            f.write("\n" + chunk)
    return True


def append_jacoco_ec_coverage(
    out_dir, output_dir, chip_root, raw_info, timeout: int | None = None
):
    ec_files = list((out_dir / "profraw").rglob("*.ec"))
    if not ec_files:
        return False

    if timeout is None:
        timeout = coverage_capture_timeout()

    t_jacoco = time.monotonic()
    class_dirs = []
    for d in chip_root.glob("out/android-*/**/classes"):
        if "/instrumented/" not in str(d):
            class_dirs.append(str(d))
    for d in chip_root.glob("out/android-*/**/kotlin-classes"):
        if "/instrumented/" not in str(d):
            class_dirs.append(str(d))
    for d in chip_root.glob("examples/**/classes"):
        if "/instrumented/" not in str(d):
            class_dirs.append(str(d))
    for d in chip_root.glob("examples/**/kotlin-classes"):
        if "/instrumented/" not in str(d):
            class_dirs.append(str(d))

    source_dirs = []
    for p in [
        "examples/android/CHIPTool/app/src/main/java",
        "examples/tv-casting-app/android/App/app/src/main/java",
        "examples/tv-app/android/App/platform-app/src/main/java",
        "examples/tv-app/android/App/content-app/src/main/java",
        "examples/tv-casting-app/android/App/app/src/main/jni",
        "examples/tv-app/android/java/src",
        "src/platform/android/java",
        "src/controller/java/src",
        "src/controller/java/generated/java",
    ]:
        for d in chip_root.glob(p):
            source_dirs.append(str(d))

    try:
        subprocess.run(
            [
                sys.executable,
                str(chip_root / "src/test_driver/linux-cirque/helper/jacoco_to_lcov.py"),
                "--ec-dir",
                str(out_dir / "profraw"),
                "--class-dirs",
                ",".join(class_dirs),
                "--source-dirs",
                ",".join(source_dirs),
                "--output",
                str(output_dir / "jacoco.info"),
                "--chip-root",
                str(chip_root),
            ],
            check=True,
            timeout=timeout,
        )
        with open(str(output_dir / "jacoco.info")) as f_in, open(raw_info, "a") as f_out:
            f_out.write("\n" + f_in.read())
        logger.info(
            "CIRQUE_COVERAGE_TIMINGS: jacoco=%.2fs",
            time.monotonic() - t_jacoco,
        )
        return True
    except Exception as e:
        logger.warning("Failed to generate jacoco report: %s", e)
        return False


def _clean_stale_outputs(
    output_dir: Path, *, preserve: set[Path] | None = None
) -> None:
    """Removes stale coverage artifacts from output_dir before regenerating."""
    protected = preserve or set()
    stale_names = (
        "lcov_raw.info",
        "lcov.info",
        "jacoco.info",
        "llvm_merged.profdata",
        "tmp.profdata",
        "coverage_summary.json",
        "coverage_summary.md",
    )
    for name in stale_names:
        target = output_dir / name
        if target.exists() and target.resolve() not in protected:
            target.unlink(missing_ok=True)
    for extra in list(output_dir.glob("llvm_merged_*.profdata")) + list(
        output_dir.glob("tmp_*.profdata")
    ):
        if extra.resolve() not in protected:
            extra.unlink(missing_ok=True)
    html_dir = output_dir / "html"
    if html_dir.exists() and html_dir.resolve() not in protected:
        shutil.rmtree(html_dir, ignore_errors=True)


def generate_coverage_report(out_dir: Path, output_dir: Path, chip_root: Path,
                             skip_genhtml: bool = False) -> tuple[str, str]:
    """
    Executes lcov capture on out_dir, excludes unwanted directories, generates html,
    and produces summary json/md files.
    """
    out_dir = out_dir.resolve()
    chip_root = chip_root.resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    _clean_stale_outputs(output_dir)
    raw_info = output_dir / "lcov_raw.info"
    filtered_info = output_dir / "lcov.info"
    html_dir = output_dir / "html"

    lcov_ignore_errors = [
        "format", "unsupported", "inconsistent", "unused", "gcov", "negative",
        "version", "empty", "source", "count",
    ]

    # Auto-detect gcov tool version matching compiler
    gcov_tool = detect_gcov_tool(out_dir)
    jobs = detect_lcov_parallel_jobs()
    timeout = coverage_capture_timeout()
    parallel_args = ["--parallel", str(jobs)] if jobs else []
    logger.info("lcov parallel jobs: %s, per-command timeout: %ss",
                jobs or "disabled", timeout)

    # Step 1: Capture coverage data
    t_capture = time.monotonic()
    raw_info.unlink(missing_ok=True)
    capture_cmd = [
        "lcov", "--capture",
        "--gcov-tool", gcov_tool,
        "--directory", str(out_dir),
        "--output-file", str(raw_info),
        "--rc", "geninfo_unexecuted_blocks=1",
        *parallel_args,
    ]
    try:
        run_with_supported_ignore_errors(
            capture_cmd, lcov_ignore_errors, check=True, timeout=timeout)
    except subprocess.TimeoutExpired as e:
        logger.error("lcov capture timed out after %ss: %s", timeout, e)
        raise
    except subprocess.CalledProcessError as e:
        logger.warning("lcov capture warning/error (continuing if info created): %s\nStderr: %s", e, e.stderr)
    logger.info(
        "CIRQUE_COVERAGE_TIMINGS: lcov capture=%.2fs",
        time.monotonic() - t_capture,
    )

    gcov_captured = raw_info.exists() and raw_info.stat().st_size > 0
    if not gcov_captured:
        # A run may exercise only the clang ARM32 apps (no .gcda files).
        raw_info.write_text("")

    llvm_appended = append_llvm_profraw_coverage(
        out_dir, output_dir, chip_root, raw_info, timeout=timeout
    )
    jacoco_appended = append_jacoco_ec_coverage(
        out_dir, output_dir, chip_root, raw_info, timeout=timeout
    )
    if not gcov_captured and not llvm_appended and not jacoco_appended:

        logger.error("lcov failed to generate %s", raw_info)
        raise RuntimeError(f"Failed to generate {raw_info}")

    canonicalize_lcov_symlinks(raw_info, chip_root)
    sanitize_lcov_out_of_range_lines(raw_info)

    # Build anchored exclude patterns using chip_root to prevent false stripping
    exclude_patterns = [
        "*/zzz_generated/*",
        "*/third_party/*",
        f"{chip_root}/third_party/*",
        f"{chip_root}/out/*",
        f"{out_dir}/*",
        "/usr/include/*",
        "/usr/lib/*",
        f"{chip_root}/src/app/util/mock/*",
        f"{chip_root}/src/*/tests/*",
        f"{chip_root}/src/*/testing/*",
    ]

    # Step 2: Remove excluded patterns
    t_remove = time.monotonic()
    remove_cmd = [
        "lcov", "--remove", str(raw_info),
        *exclude_patterns,
        "--output-file", str(filtered_info),
    ]
    try:
        run_with_supported_ignore_errors(
            remove_cmd, lcov_ignore_errors, check=True, timeout=timeout)
    except subprocess.TimeoutExpired as e:
        logger.error("lcov remove timed out after %ss: %s", timeout, e)
        raise
    except subprocess.CalledProcessError as e:
        logger.warning("lcov remove warning: %s\nStderr: %s", e, e.stderr)
        # If remove fails, fallback to raw_info
        shutil.copyfile(raw_info, filtered_info)
    logger.info(
        "CIRQUE_COVERAGE_TIMINGS: lcov remove=%.2fs",
        time.monotonic() - t_remove,
    )

    # Remove the large unfiltered intermediate tracefile (~31 MB) once
    # filtered_info has been written so CI log archives stay under Chrome's
    # 50 MB SafeBrowsing / Enterprise Connector zip inspection limit.
    if filtered_info.exists() and filtered_info.stat().st_size > 0:
        raw_info.unlink(missing_ok=True)

    if os.environ.get("CIRQUE_SKIP_GENHTML", "0") == "1":
        skip_genhtml = True

    # Step 3: Run genhtml
    if not skip_genhtml:
        _run_genhtml(
            filtered_info, html_dir, parallel_args, timeout, chip_root=chip_root
        )

    # Step 4: Parse info and generate json & markdown
    return _write_coverage_summaries(
        filtered_info, output_dir, chip_root, str(out_dir)
    )


def _run_genhtml(
    filtered_info: Path,
    html_dir: Path,
    parallel_args: list[str],
    timeout: int,
    chip_root: Path | None = None,
) -> None:
    t_genhtml = time.monotonic()
    # lcov 2.0 rejects 'range' (it is dropped there); out-of-range records
    # were already removed by sanitize_lcov_out_of_range_lines().
    genhtml_ignore_errors = [
        "inconsistent",
        "corrupt",
        "unsupported",
        "empty",
        "format",
        "range",
        "source",
        "count",
        "mismatch",
        "category",
        "unmapped",
        "unused",
    ]
    base_genhtml_cmd = [
        "genhtml",
        str(filtered_info),
        "--output-directory",
        str(html_dir),
        "--rc",
        "max_message_count=1000",
        "--header-title",
        "Matter Cirque Virtual-Home Coverage",
        "--synthesize-missing",
    ]
    if chip_root is not None:
        resolved_root = str(chip_root.resolve())
        for ci_prefix in (
            "/__w/connectedhomeip/connectedhomeip",
            "/home/runner/work/connectedhomeip/connectedhomeip",
        ):
            if resolved_root != ci_prefix:
                base_genhtml_cmd.extend(
                    ["--substitute", f"s#{ci_prefix}#{resolved_root}#g"]
                )
    genhtml_cmd = [*base_genhtml_cmd, *parallel_args]
    try:
        res = run_with_supported_ignore_errors(
            genhtml_cmd, genhtml_ignore_errors, check=False, timeout=timeout
        )
        if (
            res.returncode != 0 or not (html_dir / "index.html").is_file()
        ) and parallel_args:
            logger.warning(
                "genhtml with %s did not produce index.html "
                "(returncode=%s); retrying without --parallel.\nStderr: %s",
                " ".join(parallel_args),
                res.returncode,
                res.stderr,
            )
            res = run_with_supported_ignore_errors(
                base_genhtml_cmd,
                genhtml_ignore_errors,
                check=False,
                timeout=timeout,
            )
        if not (html_dir / "index.html").is_file():
            logger.warning(
                "genhtml did not produce %s (returncode=%s)\nStderr: %s",
                html_dir / "index.html",
                res.returncode,
                res.stderr,
            )
    except Exception as e:
        logger.warning("genhtml failed: %s", e)
    logger.info(
        "CIRQUE_COVERAGE_TIMINGS: genhtml=%.2fs",
        time.monotonic() - t_genhtml,
    )


def _write_coverage_summaries(
    filtered_info: Path,
    output_dir: Path,
    chip_root: Path,
    source_desc: str,
) -> tuple[str, str]:
    info_content = filtered_info.read_text(errors="replace")
    file_stats = parse_lcov_info(info_content)
    metrics = compute_metrics(file_stats, chip_root=chip_root)

    total_files = metrics.get("overall", {}).get("total_files", 0)
    if total_files == 0:
        logger.warning(
            "::warning::Coverage report generated 0 instrumented files! "
            "Check path normalization, lcov exclude filters, and inputs "
            "in %s",
            source_desc,
        )

    json_path = output_dir / "coverage_summary.json"
    md_path = output_dir / "coverage_summary.md"

    json_path.write_text(json.dumps(metrics, indent=2))
    md_summary = generate_markdown_summary(metrics)
    md_path.write_text(md_summary)

    logger.info("Coverage summary generated at %s and %s", json_path, md_path)
    return str(json_path), str(md_path)


def merge_coverage_tracefiles(
    tracefiles: list[Path],
    output_dir: Path,
    chip_root: Path,
    skip_genhtml: bool = False,
) -> tuple[str, str]:
    """Merges pre-captured tracefiles, runs genhtml, and writes summaries."""
    if not tracefiles:
        raise ValueError("No tracefiles provided to merge_coverage_tracefiles")
    for tf in tracefiles:
        if not tf.is_file() or tf.stat().st_size == 0:
            raise FileNotFoundError(
                f"Coverage tracefile missing or empty: {tf}"
            )

    chip_root = chip_root.resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    _clean_stale_outputs(output_dir, preserve={tf.resolve() for tf in tracefiles})
    filtered_info = output_dir / "lcov.info"
    html_dir = output_dir / "html"

    lcov_ignore_errors = [
        "format",
        "unsupported",
        "inconsistent",
        "unused",
        "gcov",
        "negative",
        "version",
        "empty",
        "source",
        "count",
        "mismatch",
        "corrupt",
    ]
    jobs = detect_lcov_parallel_jobs()
    timeout = coverage_capture_timeout()
    parallel_args = ["--parallel", str(jobs)] if jobs else []
    logger.info(
        "lcov parallel jobs: %s, per-command timeout: %ss",
        jobs or "disabled",
        timeout,
    )

    t_merge = time.monotonic()
    add_args = sum([["--add-tracefile", str(tf)] for tf in tracefiles], [])
    merge_cmd = ["lcov", *add_args, "--output-file", str(filtered_info)]
    run_with_supported_ignore_errors(
        merge_cmd, lcov_ignore_errors, check=True, timeout=timeout
    )
    logger.info(
        "CIRQUE_COVERAGE_TIMINGS: lcov merge=%.2fs",
        time.monotonic() - t_merge,
    )

    canonicalize_lcov_symlinks(filtered_info, chip_root)
    sanitize_lcov_out_of_range_lines(filtered_info)

    if os.environ.get("CIRQUE_SKIP_GENHTML", "0") == "1":
        skip_genhtml = True

    if not skip_genhtml:
        _run_genhtml(
            filtered_info, html_dir, parallel_args, timeout, chip_root=chip_root
        )

    return _write_coverage_summaries(
        filtered_info,
        output_dir,
        chip_root,
        ", ".join(str(tf) for tf in tracefiles),
    )


def main():
    logging.basicConfig(
        level=logging.INFO, format="[%(levelname)s] %(message)s"
    )
    parser = argparse.ArgumentParser(
        description="Cirque Code Coverage Report Generator"
    )
    parser.add_argument(
        "--out-dir",
        required=False,
        type=Path,
        help="Directory containing .gcda/.gcno files",
    )
    parser.add_argument(
        "--output-dir",
        required=True,
        type=Path,
        help="Target directory for coverage artifacts",
    )
    parser.add_argument(
        "--chip-root",
        type=Path,
        default=Path(__file__).resolve().parents[4],
        help="CHIP repo root directory",
    )
    parser.add_argument(
        "--skip-genhtml",
        action="store_true",
        help="Skip genhtml execution",
    )
    parser.add_argument(
        "--merge-tracefiles",
        nargs="+",
        type=Path,
        help="Merge pre-captured lcov tracefiles into output-dir",
    )

    args = parser.parse_args()
    if args.merge_tracefiles:
        merge_coverage_tracefiles(
            args.merge_tracefiles,
            args.output_dir,
            args.chip_root,
            args.skip_genhtml,
        )
    else:
        if args.out_dir is None:
            parser.error(
                "--out-dir is required unless --merge-tracefiles is specified"
            )
        generate_coverage_report(
            args.out_dir,
            args.output_dir,
            args.chip_root,
            args.skip_genhtml,
        )


if __name__ == "__main__":
    main()
