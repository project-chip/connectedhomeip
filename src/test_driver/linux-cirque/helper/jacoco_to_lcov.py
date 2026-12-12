# Copyright (c) 2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

from __future__ import annotations

import argparse
import contextlib
import glob
import logging
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

try:
    import defusedxml.ElementTree as ET
except ImportError:
    import xml.etree.ElementTree as ET

logger = logging.getLogger(__name__)

_EXCLUDED_CLASS_EXACT = frozenset({
    "CoverageDumpHelper.class",
    "CoverageReceiver.class",
    "R.class",
    "BuildConfig.class",
})
_EXCLUDED_CLASS_PREFIXES = (
    "CoverageDumpHelper$",
    "CoverageReceiver$",
    "R$",
)
_EXCLUDES_REL_PATH = os.path.join(
    "outputs", "cirque-coverage", "cirque-coverage-excludes.txt"
)


def _glob_to_regex(pattern: str) -> re.Pattern[str]:
    """Compiles an Ant-style class-path glob matching cirque-coverage.gradle."""
    parts = [r"\A"]
    i = 0
    n = len(pattern)
    while i < n:
        c = pattern[i]
        if c == "*" and i + 1 < n and pattern[i + 1] == "*":
            if i + 2 < n and pattern[i + 2] == "/":
                parts.append("(?:.*/)?")
                i += 3
            else:
                parts.append(".*")
                i += 2
        elif c == "*":
            parts.append("[^/]*")
            i += 1
        elif c == "?":
            parts.append("[^/]")
            i += 1
        else:
            parts.append(re.escape(c))
            i += 1
    parts.append(r"\Z")
    return re.compile("".join(parts))


def _load_module_excludes(module_root: str) -> list[str]:
    """Loads Ant-style exclude globs emitted for a Gradle module, if present."""
    excludes_path = os.path.join(module_root, _EXCLUDES_REL_PATH)
    if not os.path.isfile(excludes_path):
        return []
    patterns: list[str] = []
    with open(excludes_path, encoding="utf-8") as f:
        for raw_line in f:
            line = raw_line.strip()
            if not line or line.startswith("#"):
                continue
            patterns.append(line)
    return patterns


def find_java_binary() -> str:
    """Returns the executable path to ``java`` from ``JAVA_HOME`` or ``PATH``.

    Raises:
        RuntimeError: If no executable Java runtime binary is available.
    """
    java_home = os.environ.get("JAVA_HOME", "")
    if java_home:
        candidate = os.path.join(java_home, "bin", "java")
        if os.path.isfile(candidate) and os.access(candidate, os.X_OK):
            return candidate
    java_on_path = shutil.which("java")
    if (
        java_on_path
        and os.path.isfile(java_on_path)
        and os.access(java_on_path, os.X_OK)
    ):
        return java_on_path
    msg = (
        "Java runtime not found; set JAVA_HOME or install java on PATH to run "
        "jacococli.jar."
    )
    logger.error("%s", msg)
    raise RuntimeError(msg)


def _group_module_class_dirs(
    class_dirs: list[str],
    chip_root: str = "",
) -> list[tuple[str, list[str]]]:
    """Groups existing class directories under their sorted Gradle module roots.

    Each directory is grouped under the parent immediately before the first
    ``intermediates`` or ``tmp`` path segment (skipping ancestor segments above
    ``chip_root`` or the OS temporary directory so checkouts located under a
    ``tmp`` parent do not collapse across modules). Directories without either
    marker form standalone single-element groups.

    Args:
        class_dirs: Directories containing compiled ``.class`` files.
        chip_root: Optional repository root constraining segment inspection.

    Returns:
        Deterministically sorted ``(module_root, class_dirs)`` pairs.
    """
    existing = sorted(
        {os.path.normpath(d) for d in class_dirs if d and os.path.isdir(d)}
    )
    if not existing:
        return []

    abs_paths = [os.path.abspath(d) for d in existing]
    abs_root = Path(os.path.abspath(chip_root)) if chip_root else None
    temp_root = Path(os.path.abspath(tempfile.gettempdir()))
    common_parts: tuple[str, ...] = ()
    if len(abs_paths) > 1:
        try:
            common_parts = Path(os.path.commonpath(abs_paths)).parts
        except ValueError:
            common_parts = ()

    groups: dict[str, list[str]] = {}
    for norm_dir, abs_str in zip(existing, abs_paths):
        abs_path = Path(abs_str)
        parts = abs_path.parts
        start_idx = 1 if abs_path.is_absolute() else 0
        anchored_to_root = False
        if abs_root is not None:
            with contextlib.suppress(ValueError):
                rel = abs_path.relative_to(abs_root)
                start_idx = len(parts) - len(rel.parts)
                anchored_to_root = True
        if not anchored_to_root:
            with contextlib.suppress(ValueError):
                rel_tmp = abs_path.relative_to(temp_root)
                start_idx = max(start_idx, len(parts) - len(rel_tmp.parts))

        module_root = abs_str
        for idx in range(start_idx, len(parts)):
            part = parts[idx]
            if part == "intermediates":
                module_root = str(Path(*parts[:idx]))
                break
            if part == "tmp":
                is_kotlin_tmp = (
                    idx + 1 < len(parts) and parts[idx + 1] == "kotlin-classes"
                )
                if anchored_to_root or idx >= len(common_parts) or is_kotlin_tmp:
                    module_root = str(Path(*parts[:idx]))
                    break
        groups.setdefault(module_root, []).append(norm_dir)

    return [(key, sorted(groups[key])) for key in sorted(groups)]


def group_class_dirs_by_module(
    class_dirs: list[str],
    chip_root: str = "",
) -> list[list[str]]:
    """Groups existing class directories by their Gradle module root.

    Returns deterministically sorted groups of normalized existing class dirs.
    """
    return [
        dirs
        for _module_root, dirs in _group_module_class_dirs(
            class_dirs, chip_root=chip_root
        )
    ]


def _is_excluded_class_file(filename: str) -> bool:
    """Returns True for generated or coverage helper class files to omit."""
    if filename in _EXCLUDED_CLASS_EXACT:
        return True
    return filename.endswith(".class") and filename.startswith(
        _EXCLUDED_CLASS_PREFIXES
    )


def _stage_module_classfiles(
    module_dirs: list[str],
    stage_dir: str,
    exclude_patterns: list[re.Pattern[str]] | None = None,
) -> int:
    """Stages loose, non-excluded ``*.class`` files for one module directory set.

    Ignores ``.jar`` files and non-class entries, excludes coverage helper,
    Android generated, and glob-matched classes, and keeps the first sorted
    source when multiple directories within the same module share a relative path.
    """
    seen_rel: set[str] = set()
    staged_count = 0
    compiled_excludes = exclude_patterns or []
    for cdir in sorted(module_dirs):
        for dirpath, dirnames, filenames in os.walk(cdir):
            dirnames.sort()
            for fname in sorted(filenames):
                if not fname.endswith(".class") or _is_excluded_class_file(fname):
                    continue
                src_path = os.path.join(dirpath, fname)
                if not os.path.isfile(src_path):
                    continue
                rel_path = os.path.relpath(src_path, cdir)
                posix_rel = rel_path.replace(os.sep, "/").replace("\\", "/")
                if any(pat.match(posix_rel) for pat in compiled_excludes):
                    continue
                if posix_rel in seen_rel:
                    continue
                seen_rel.add(posix_rel)
                dst_path = os.path.join(stage_dir, rel_path)
                os.makedirs(os.path.dirname(dst_path), exist_ok=True)
                abs_src = os.path.abspath(src_path)
                try:
                    os.symlink(abs_src, dst_path)
                except OSError:
                    shutil.copy2(abs_src, dst_path)
                staged_count += 1
    return staged_count


def _resolve_source_path(
    pkg_path: str,
    source_file: str,
    source_dirs: list[str] | None,
    chip_root: str,
    require_existing: bool = False,
) -> str | None:
    """Resolves a Java/Kotlin source file relative to ``source_dirs`` or ``chip_root``.

    Returns ``None`` when ``require_existing`` is True and no candidate path is
    an existing file.
    """
    for sd in source_dirs or []:
        if not sd:
            continue
        base = sd if os.path.isabs(sd) else os.path.join(chip_root, sd)
        candidate = os.path.join(base, pkg_path, source_file)
        if os.path.isfile(candidate):
            return os.path.abspath(candidate)
    root_candidate = os.path.join(chip_root, pkg_path, source_file)
    if os.path.isfile(root_candidate):
        return os.path.abspath(root_candidate)
    if require_existing:
        return None
    return os.path.normpath(root_candidate)


def _parse_jacoco_xml(
    xml_file: str,
    chip_root: str,
    source_dirs: list[str] | None,
    merged_lines: dict[str, dict[int, int]],
    merged_methods: dict[str, dict[str, tuple[int, int]]],
    require_existing: bool = False,
) -> None:
    """Parses line and method counters from a JaCoCo XML file into merged maps."""
    try:
        tree = ET.parse(xml_file)
    except (ET.ParseError, OSError, ValueError) as exc:
        msg = f"Failed to parse JaCoCo XML report {xml_file}: {exc}"
        logger.error("%s", msg)
        raise RuntimeError(msg) from exc

    root = tree.getroot()
    for package in root.findall("package"):
        pkg_name = package.get("name") or ""
        for cls_elem in package.findall("class"):
            src_name = cls_elem.get("sourcefilename") or ""
            class_name = cls_elem.get("name") or ""
            simple_class = class_name.rsplit("/", 1)[-1]
            if not src_name or not simple_class:
                continue
            filepath = _resolve_source_path(
                pkg_name,
                src_name,
                source_dirs,
                chip_root,
                require_existing=require_existing,
            )
            if filepath is None:
                continue
            file_methods = merged_methods.setdefault(filepath, {})
            for method_elem in cls_elem.findall("method"):
                m_name = method_elem.get("name") or ""
                m_desc = method_elem.get("desc") or ""
                line_str = method_elem.get("line")
                if not m_name or line_str is None:
                    continue
                try:
                    line_no = int(line_str)
                except ValueError:
                    continue
                if line_no <= 0:
                    continue
                method_counter = None
                for counter in method_elem.findall("counter"):
                    if counter.get("type") == "METHOD":
                        method_counter = counter
                        break
                if method_counter is None:
                    continue
                try:
                    covered = int(method_counter.get("covered", "0"))
                except ValueError:
                    continue
                hit = 1 if covered > 0 else 0
                method_key = f"{simple_class}.{m_name}{m_desc}"
                existing = file_methods.get(method_key)
                if existing is None:
                    file_methods[method_key] = (line_no, hit)
                else:
                    file_methods[method_key] = (
                        min(existing[0], line_no),
                        max(existing[1], hit),
                    )

        for sourcefile in package.findall("sourcefile"):
            src_name = sourcefile.get("name") or ""
            if not src_name:
                continue
            filepath = _resolve_source_path(
                pkg_name,
                src_name,
                source_dirs,
                chip_root,
                require_existing=require_existing,
            )
            if filepath is None:
                continue
            file_lines = merged_lines.setdefault(filepath, {})
            for line in sourcefile.findall("line"):
                nr = line.get("nr")
                ci = line.get("ci")
                if nr is None or ci is None:
                    continue
                try:
                    line_no = int(nr)
                    ci_val = int(ci)
                except ValueError:
                    continue
                if line_no <= 0 or ci_val < 0:
                    continue
                file_lines[line_no] = max(file_lines.get(line_no, 0), ci_val)


def _write_lcov_atomic(
    output: str,
    merged_lines: dict[str, dict[int, int]],
    merged_methods: dict[str, dict[str, tuple[int, int]]],
) -> None:
    """Writes sorted LCOV line and method records via a sibling temp file."""
    out_dir = os.path.dirname(os.path.abspath(output))
    os.makedirs(out_dir, exist_ok=True)
    fd, tmp_path = tempfile.mkstemp(
        prefix=".jacoco_lcov_", suffix=".tmp", dir=out_dir
    )
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            for filepath in sorted(set(merged_lines) | set(merged_methods)):
                f.write("TN:\n")
                f.write(f"SF:{filepath}\n")
                methods = merged_methods.get(filepath, {})
                sorted_methods = sorted(
                    methods.items(), key=lambda item: (item[1][0], item[0])
                )
                fnh = 0
                for m_name, (m_line, _m_hit) in sorted_methods:
                    f.write(f"FN:{m_line},{m_name}\n")
                for m_name, (_m_line, m_hit) in sorted_methods:
                    f.write(f"FNDA:{m_hit},{m_name}\n")
                    if m_hit > 0:
                        fnh += 1
                f.write(f"FNF:{len(sorted_methods)}\n")
                f.write(f"FNH:{fnh}\n")
                lines = merged_lines.get(filepath, {})
                lh = 0
                for line_no, hits in sorted(lines.items()):
                    f.write(f"DA:{line_no},{hits}\n")
                    if hits > 0:
                        lh += 1
                f.write(f"LF:{len(lines)}\n")
                f.write(f"LH:{lh}\n")
                f.write("end_of_record\n")
        os.replace(tmp_path, output)
    except BaseException:
        with contextlib.suppress(OSError):
            os.unlink(tmp_path)
        raise


def run_jacoco_cli(
    jacoco_cli: str,
    ec_files: list[str],
    class_dirs: list[str],
    source_dirs: list[str],
    output: str,
    chip_root: str,
    timeout: int = 600,
    exclude_patterns: list[str] | None = None,
) -> bool:
    """Runs ``jacococli.jar report --xml`` per Gradle module and merges to LCOV.

    Each module group's loose ``.class`` files are staged into an isolated temp
    directory (excluding generated and coverage helper classes, and ignoring
    ``.jar`` archives) so class-ID collisions across modules cannot abort the
    report. A single monotonic deadline spans all module invocations.

    Args:
        jacoco_cli: Path to ``jacococli.jar``.
        ec_files: Paths to JaCoCo ``.ec`` execution data files.
        class_dirs: Directories containing uninstrumented compiled classes.
        source_dirs: Source root directories for resolving Java/Kotlin paths.
        output: Destination LCOV tracefile path.
        chip_root: Repository root directory.
        timeout: Shared wall-clock timeout in seconds across all modules.
        exclude_patterns: Optional extra Ant-style globs of relative ``.class``
            paths to exclude across all modules in addition to each module's
            ``outputs/cirque-coverage/cirque-coverage-excludes.txt``.

    Returns:
        True if at least one module was processed and LCOV output was written;
        False when ``ec_files`` is empty or no eligible ``.class`` files exist.

    Raises:
        RuntimeError: If ``jacococli.jar`` or Java is unavailable, or if any
            module invocation fails, times out, or produces invalid/empty XML.
    """
    if not jacoco_cli or not os.path.isfile(jacoco_cli):
        msg = (
            f"Specified jacococli.jar does not exist: {jacoco_cli}"
            if jacoco_cli
            else "jacococli.jar path is required to process JaCoCo .ec files"
        )
        logger.error("%s", msg)
        raise RuntimeError(msg)

    sorted_ec = sorted(set(ec_files))
    if not sorted_ec:
        logger.warning(
            "Skipping jacococli.jar: no .ec execution data files provided"
        )
        return False

    module_groups = _group_module_class_dirs(class_dirs, chip_root=chip_root)
    if not module_groups:
        logger.warning(
            "Skipping jacococli.jar: no existing class directories found"
        )
        return False

    extra_excludes = [
        _glob_to_regex(pattern) for pattern in (exclude_patterns or []) if pattern
    ]

    with tempfile.TemporaryDirectory() as tmpdir:
        staged_modules: list[tuple[list[str], str]] = []
        for idx, (module_root, module_dirs) in enumerate(module_groups):
            stage_dir = os.path.join(tmpdir, f"module_{idx}")
            os.makedirs(stage_dir, exist_ok=True)
            module_excludes = [
                _glob_to_regex(pattern)
                for pattern in _load_module_excludes(module_root)
            ] + extra_excludes
            if (
                _stage_module_classfiles(
                    module_dirs, stage_dir, exclude_patterns=module_excludes
                )
                > 0
            ):
                staged_modules.append((module_dirs, stage_dir))

        if not staged_modules:
            logger.warning(
                "Skipping jacococli.jar: no eligible .class files staged across %d module(s)",
                len(module_groups),
            )
            return False

        java_bin = find_java_binary()
        merged_lines: dict[str, dict[int, int]] = {}
        merged_methods: dict[str, dict[str, tuple[int, int]]] = {}
        deadline = time.monotonic() + timeout

        for idx, (module_dirs, staged_dir) in enumerate(staged_modules):
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                msg = (
                    f"jacococli.jar report timed out after {timeout}s before "
                    f"module {idx + 1}/{len(staged_modules)} ({module_dirs[0]})"
                )
                logger.error("%s", msg)
                raise RuntimeError(msg)

            module_xml = os.path.join(tmpdir, f"jacoco_{idx}.xml")
            cmd = [
                java_bin,
                "-jar",
                jacoco_cli,
                "report",
                *sorted_ec,
                "--classfiles",
                staged_dir,
                "--xml",
                module_xml,
            ]
            try:
                res = subprocess.run(
                    cmd,
                    capture_output=True,
                    text=True,
                    timeout=remaining,
                    check=False,
                )
            except subprocess.TimeoutExpired as exc:
                msg = (
                    f"jacococli.jar report timed out after {timeout}s on "
                    f"{module_dirs[0]}: {exc}"
                )
                logger.error("%s", msg)
                raise RuntimeError(msg) from exc
            except OSError as exc:
                msg = f"Failed to invoke jacococli.jar ({jacoco_cli}): {exc}"
                logger.error("%s", msg)
                raise RuntimeError(msg) from exc

            if res.returncode != 0:
                stderr = (res.stderr or "").strip()
                msg = (
                    f"jacococli.jar report failed for {module_dirs[0]} "
                    f"(returncode={res.returncode}): {stderr}"
                )
                logger.error("%s", msg)
                raise RuntimeError(msg)

            if not os.path.isfile(module_xml) or os.path.getsize(module_xml) == 0:
                msg = (
                    f"jacococli.jar report did not produce a non-empty XML "
                    f"report at {module_xml} for {module_dirs[0]}"
                )
                logger.error("%s", msg)
                raise RuntimeError(msg)

            _parse_jacoco_xml(
                module_xml,
                chip_root,
                source_dirs,
                merged_lines,
                merged_methods,
                require_existing=bool(source_dirs),
            )

        if not merged_lines and not merged_methods:
            logger.warning(
                "Skipping LCOV output: no resolvable source records in JaCoCo XML"
            )
            return False

        _write_lcov_atomic(output, merged_lines, merged_methods)
        return True


def process_ec(
    ec_dirs: list[str] | None,
    class_dirs: list[str],
    source_dirs: list[str],
    output: str,
    chip_root: str = "",
    jacoco_cli: str | None = None,
    timeout: int = 600,
    exclude_patterns: list[str] | None = None,
) -> bool:
    """Converts JaCoCo ``.ec`` execution data into an LCOV tracefile via ``jacococli.jar``.

    Args:
        ec_dirs: Directories searched recursively for ``*.ec`` files.
        class_dirs: Directories containing compiled uninstrumented ``.class`` files.
        source_dirs: Source root directories for mapping packages to source files.
        output: Destination LCOV tracefile path.
        chip_root: Repository root directory.
        jacoco_cli: Required path to ``jacococli.jar``.
        timeout: Shared wall-clock timeout in seconds across all module reports.
        exclude_patterns: Optional extra Ant-style globs of relative ``.class``
            paths to exclude across all modules.

    Returns:
        True if LCOV output was written, False if no coverage data or source
        records were produced.

    Raises:
        RuntimeError: If ``jacoco_cli`` is missing/invalid or ``jacococli.jar``
            execution fails.
    """
    if not jacoco_cli or not os.path.isfile(jacoco_cli):
        msg = (
            f"Specified jacococli.jar does not exist: {jacoco_cli}"
            if jacoco_cli
            else "jacococli.jar path is required to process JaCoCo .ec files"
        )
        logger.error("%s", msg)
        raise RuntimeError(msg)

    ec_files: list[str] = []
    for d in ec_dirs or []:
        if d:
            ec_files.extend(
                sorted(glob.glob(os.path.join(d, "**", "*.ec"), recursive=True))
            )

    return run_jacoco_cli(
        jacoco_cli,
        ec_files,
        class_dirs,
        source_dirs,
        output,
        chip_root,
        timeout=timeout,
        exclude_patterns=exclude_patterns,
    )


def process_xml(
    xml_file: str,
    output: str,
    chip_root: str = "",
    source_dirs: list[str] | None = None,
) -> None:
    """Converts a single JaCoCo XML report (lines and methods) into LCOV.

    Resolves each ``<package>/<sourcefile>`` entry against ``source_dirs``
    first and falls back to ``chip_root`` when no source root contains the file.

    Args:
        xml_file: Path to the JaCoCo XML report.
        output: Destination LCOV tracefile path.
        chip_root: Repository root directory.
        source_dirs: Optional list of Java/Kotlin source root directories.
    """
    merged_lines: dict[str, dict[int, int]] = {}
    merged_methods: dict[str, dict[str, tuple[int, int]]] = {}
    _parse_jacoco_xml(
        xml_file, chip_root, source_dirs, merged_lines, merged_methods
    )
    _write_lcov_atomic(output, merged_lines, merged_methods)


def main() -> None:
    """CLI entry point for converting JaCoCo ``.ec`` or XML reports to LCOV."""
    logging.basicConfig(
        level=logging.INFO, format="[%(levelname)s] %(message)s"
    )
    parser = argparse.ArgumentParser(
        description="Convert JaCoCo .ec execution data or XML reports to LCOV."
    )
    parser.add_argument(
        "--ec-dir", action="append", help="Directory with .ec files"
    )
    parser.add_argument("--class-dirs", help="Comma separated class dirs")
    parser.add_argument("--source-dirs", help="Comma separated source dirs")
    parser.add_argument(
        "--jacoco-cli",
        help="Path to jacococli.jar for official XML report generation",
    )
    parser.add_argument(
        "--xml",
        dest="xml_opt",
        help="Path to a single JaCoCo XML report to convert to LCOV",
    )
    parser.add_argument(
        "--exclude-pattern",
        action="append",
        dest="exclude_patterns",
        help="Repeatable Ant-style glob of relative .class paths to exclude",
    )
    parser.add_argument(
        "--timeout",
        type=int,
        default=600,
        help="Shared timeout in seconds across jacococli.jar invocations",
    )
    parser.add_argument("--output", required=True)
    parser.add_argument("--chip-root", required=True)
    parser.add_argument("xml_file", nargs="?", help="Path to a JaCoCo XML report")
    args = parser.parse_args()

    if args.xml_opt and args.xml_file:
        parser.error("Specify either --xml or positional xml_file, not both")
    xml_input = args.xml_opt or args.xml_file
    source_dirs = [d for d in (args.source_dirs or "").split(",") if d]

    try:
        if xml_input:
            process_xml(
                xml_input, args.output, args.chip_root, source_dirs=source_dirs
            )
        else:
            if not args.ec_dir:
                parser.error(
                    "--ec-dir is required unless an XML file is provided"
                )
            class_dirs = [d for d in (args.class_dirs or "").split(",") if d]
            ok = process_ec(
                args.ec_dir,
                class_dirs,
                source_dirs,
                args.output,
                args.chip_root,
                jacoco_cli=args.jacoco_cli,
                timeout=args.timeout,
                exclude_patterns=args.exclude_patterns,
            )
            if not ok:
                sys.exit(1)
    except RuntimeError:
        sys.exit(1)


if __name__ == "__main__":
    main()
