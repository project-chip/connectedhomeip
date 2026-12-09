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
import json
import logging
import os
import re
import shutil
import subprocess
import tempfile
import time
from pathlib import Path

logger = logging.getLogger(__name__)

SUBSYSTEMS = [
    ("src/app", "src/app/"),
    ("src/transport", "src/transport/"),
    ("src/protocols", "src/protocols/"),
    ("src/ble", "src/ble/"),
    ("src/inet", "src/inet/"),
    ("src/platform/Linux", "src/platform/Linux/"),
    ("src/controller", "src/controller/"),
    ("examples", "examples/"),
]

_LCOV_IGNORE_ERRORS = [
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
    "range",
    "mismatch",
    "corrupt",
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
                with contextlib.suppress(ValueError):
                    lineno = int(parts[0])
                    hits = int(parts[1])
                    rec_lines[lineno] = rec_lines.get(lineno, 0) + hits
        elif line.startswith("FN:"):
            parsed = _parse_fn_record(line[3:])
            if parsed is not None:
                rec_funcs.setdefault(parsed[2], 0)
        elif line.startswith("FNDA:"):
            parts = line[5:].split(",", 1)
            if len(parts) == 2:
                with contextlib.suppress(ValueError):
                    hits = int(parts[0])
                    rec_funcs[parts[1]] = rec_funcs.get(parts[1], 0) + hits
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

    chip_root_str = os.path.normpath(str(chip_root.resolve())) if chip_root else ""
    chip_root_prefix = (
        chip_root_str.rstrip(os.sep) + os.sep if chip_root_str else ""
    )
    example_subsystems = [
        (name, prefix) for name, prefix in SUBSYSTEMS if prefix.startswith("examples/")
    ]

    for file_path, stats in files_stats.items():
        total_lf += stats["lines_found"]
        total_lh += stats["lines_hit"]
        total_fnf += stats["functions_found"]
        total_fnh += stats["functions_hit"]

        # Normalize path and strip chip_root only on a directory boundary.
        norm_path = os.path.normpath(file_path)
        if chip_root_prefix and norm_path.startswith(chip_root_prefix):
            rel_path = os.path.relpath(norm_path, chip_root_str)
        else:
            rel_path = norm_path
        rel_path = rel_path.replace("\\", "/")

        # Check examples/ before /src/<subsys>/ so example sources containing
        # a nested src/ directory (e.g. examples/android/.../src/...) are
        # attributed to the example subsystem rather than core src/.
        candidates = (
            example_subsystems
            if rel_path.startswith("examples/") or "/examples/" in rel_path
            else SUBSYSTEMS
        )
        for name, prefix in candidates:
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
        (
            f"| **Functions** | {overall['functions_found']:,} | {overall['functions_hit']:,} "
            f"| **{overall['function_coverage_pct']:.2f}%** |"
        ),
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
    """Returns a per-command lcov/genhtml timeout strictly smaller than CIRQUE_COVERAGE_TIMEOUT."""
    try:
        total = int(os.environ.get("CIRQUE_COVERAGE_TIMEOUT", "1800"))
    except ValueError:
        total = 1800
    # Leave a fixed margin so Python's TimeoutExpired handler fires before the
    # outer `timeout` wrapper in cirque_tests.sh kills the process.
    return total - 60 if total > 120 else max(1, total - 5)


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
                lambda _m: chip_root_str,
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


def _clean_stale_outputs(
    output_dir: Path, *, preserve: set[Path] | None = None
) -> None:
    """Removes stale coverage artifacts from output_dir before regenerating."""
    protected = preserve or set()
    stale_names = (
        "lcov_raw.info",
        "lcov.info",
        "coverage_summary.json",
        "coverage_summary.md",
    )
    for name in stale_names:
        target = output_dir / name
        if target.exists() and target.resolve() not in protected:
            target.unlink(missing_ok=True)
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

    lcov_ignore_errors = list(_LCOV_IGNORE_ERRORS)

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

    if not raw_info.exists() or raw_info.stat().st_size == 0:
        logger.error("lcov failed to generate %s", raw_info)
        raise RuntimeError(f"Failed to generate {raw_info}")

    canonicalize_lcov_symlinks(raw_info, chip_root)

    # Build anchored exclude patterns using chip_root to prevent false stripping
    # when the repo itself is checked out under a /third_party/ path.
    exclude_patterns = [
        "*/zzz_generated/*",
        f"{chip_root}/third_party/*",
        f"{chip_root}/.environment/*",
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
        logger.error("lcov remove failed: %s\nStderr: %s", e, e.stderr)
        raise RuntimeError(f"lcov --remove failed for {raw_info}") from e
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
    # lcov 2.0 rejects 'range'; run_with_supported_ignore_errors() drops it there.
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
        escaped_root = (
            resolved_root.replace("\\", "\\\\")
            .replace("#", "\\#")
            .replace("$", "\\$")
            .replace("@", "\\@")
        )
        base_genhtml_cmd.extend(
            [
                "--substitute",
                f"s#^(/__w/[^/]+/[^/]+|/home/runner/work/[^/]+/[^/]+)(?=/|$)#{escaped_root}#",
            ]
        )
        gh_workspace = os.environ.get("GITHUB_WORKSPACE", "").rstrip("/")
        if (
            gh_workspace
            and gh_workspace != resolved_root
            and not re.match(
                r"^(/__w/[^/]+/[^/]+|/home/runner/work/[^/]+/[^/]+)$",
                gh_workspace,
            )
        ):
            escaped_ws = re.escape(gh_workspace).replace("#", "\\#")
            base_genhtml_cmd.extend(
                [
                    "--substitute",
                    f"s#^{escaped_ws}(?=/|$)#{escaped_root}#",
                ]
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
            shutil.rmtree(html_dir, ignore_errors=True)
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
    if not filtered_info.is_file() or filtered_info.stat().st_size == 0:
        logger.warning(
            "::warning::Coverage tracefile is missing or empty: %s",
            filtered_info,
        )
        info_content = ""
    else:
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

    lcov_ignore_errors = list(_LCOV_IGNORE_ERRORS)
    jobs = detect_lcov_parallel_jobs()
    timeout = coverage_capture_timeout()
    parallel_args = ["--parallel", str(jobs)] if jobs else []
    logger.info(
        "lcov parallel jobs: %s, per-command timeout: %ss",
        jobs or "disabled",
        timeout,
    )

    t_merge = time.monotonic()
    tmp_merged = output_dir / f".lcov.info.tmp.{os.getpid()}"
    try:
        with tempfile.TemporaryDirectory() as staging_dir:
            staged_tracefiles: list[Path] = []
            for idx, tf in enumerate(tracefiles):
                staged = Path(staging_dir) / f"shard_{idx}.info"
                shutil.copyfile(tf, staged)
                canonicalize_lcov_symlinks(staged, chip_root)
                staged_tracefiles.append(staged)

            add_args = sum(
                [["--add-tracefile", str(tf)] for tf in staged_tracefiles], []
            )
            merge_cmd = [
                "lcov",
                *add_args,
                *parallel_args,
                "--output-file",
                str(tmp_merged),
            ]
            run_with_supported_ignore_errors(
                merge_cmd, lcov_ignore_errors, check=True, timeout=timeout
            )
        canonicalize_lcov_symlinks(tmp_merged, chip_root)
        os.replace(tmp_merged, filtered_info)
    finally:
        tmp_merged.unlink(missing_ok=True)
    logger.info(
        "CIRQUE_COVERAGE_TIMINGS: lcov merge=%.2fs",
        time.monotonic() - t_merge,
    )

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


def _build_arg_parser() -> argparse.ArgumentParser:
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
    return parser


def main():
    logging.basicConfig(
        level=logging.INFO, format="[%(levelname)s] %(message)s"
    )
    parser = _build_arg_parser()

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
