#!/usr/bin/env python3
# Copyright (c) 2022 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#   http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# py_matter_idl may not be installed in the pigweed venv.
# Reference it directly from the source tree.
from python_path import PythonPath

with PythonPath('py_matter_idl', relative_to=__file__):
    from matter.idl.generators.path_resolution import expand_path_for_idl
    from matter.idl.generators.registry import GENERATORS, CodeGenerator
    from matter.idl.generators.storage import FileSystemGeneratorStorage, GeneratorStorage
    from matter.idl.matter_idl_parser import CreateParser

import http.client
import logging
import os.path
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

import click
from tools.zap.clang_format import getClangFormatBinary

try:
    import coloredlogs
    _has_coloredlogs = True
except ImportError:
    _has_coloredlogs = False

log = logging.getLogger(__name__)

KTFMT_VERSION = "0.58"
KTFMT_JAR_NAME = f"ktfmt-{KTFMT_VERSION}-with-dependencies.jar"
KTFMT_JAR_URL = f"https://repo1.maven.org/maven2/com/facebook/ktfmt/{KTFMT_VERSION}/{KTFMT_JAR_NAME}"
KTFMT_DOWNLOAD_ATTEMPTS = 4
KTFMT_DOWNLOAD_TIMEOUT_SECONDS = 30
KTFMT_RETRY_INITIAL_DELAY_SECONDS = 2.0


def download_file_with_retry(
    url: str,
    dest: Path,
    max_attempts: int = KTFMT_DOWNLOAD_ATTEMPTS,
    timeout: float = KTFMT_DOWNLOAD_TIMEOUT_SECONDS,
    initial_delay: float = KTFMT_RETRY_INITIAL_DELAY_SECONDS,
    sleep_fn=time.sleep,
) -> Path:
    """Downloads url to dest, retrying transient HTTP and network errors."""
    if max_attempts < 1:
        raise ValueError("max_attempts must be at least 1")

    # Maven Central rejects default urllib user-agent with HTTP 403.
    request = urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'})

    for attempt in range(1, max_attempts + 1):
        try:
            with urllib.request.urlopen(request, timeout=timeout) as response, open(dest, "wb") as out_file:
                shutil.copyfileobj(response, out_file)
                headers = getattr(response, "headers", None)
                content_length = headers.get("Content-Length") if headers is not None else None
                if content_length is not None:
                    try:
                        expected_length = int(content_length)
                    except ValueError as exc:
                        raise http.client.HTTPException(f"Invalid Content-Length header: {content_length!r}") from exc
                    actual_length = out_file.tell()
                    if actual_length < expected_length:
                        raise urllib.error.ContentTooShortError(
                            f"retrieval incomplete: got only {actual_length} out of {expected_length} bytes",
                            (dest.as_posix(), headers),
                        )
            return dest
        except (urllib.error.URLError, http.client.HTTPException, TimeoutError, OSError) as exc:
            dest.unlink(missing_ok=True)
            if attempt == max_attempts:
                log.error("Failed to download '%s' after %d attempts: %s", url, max_attempts, exc)
                raise
            if isinstance(exc, urllib.error.HTTPError):
                exc.close()
            delay = initial_delay * (2 ** (attempt - 1))
            log.warning(
                "Download of '%s' failed (attempt %d/%d): %s; retrying in %.1fs",
                url,
                attempt,
                max_attempts,
                exc,
                delay,
            )
            sleep_fn(delay)

    raise AssertionError("unreachable")


def format_kotlin_files(paths: list[str]) -> None:
    """Formats generated Kotlin files in place using ktfmt."""
    log.info("Prettifying %d kotlin files:", len(paths))
    for name in paths:
        log.info("    '%s'", name)

    with tempfile.TemporaryDirectory(prefix='ktfmt') as tmpdir:
        jar_path = download_file_with_retry(KTFMT_JAR_URL, Path(tmpdir) / KTFMT_JAR_NAME)
        subprocess.check_call(['java', '-jar', jar_path.as_posix(), '--google-style'] + paths)


def format_cpp_files(paths: list[str]) -> None:
    """Formats generated C/C++ files in place using clang-format."""
    log.debug("Formatting cpp_files: '%s'", paths)
    subprocess.check_call([getClangFormatBinary(), "-i"] + paths)


class ListGeneratedFilesStorage(GeneratorStorage):
    """
    A storage that prints out file names that would have content in them.
    """

    def __init__(self):
        super().__init__()

    def get_existing_data(self, relative_path: str):
        return None  # stdout has no pre-existing data

    def write_new_data(self, relative_path: str, content: str):
        print(relative_path)


# Supported log levels, mapping string values required for argument
# parsing into logging constants
__LOG_LEVELS__ = logging.getLevelNamesMapping()


@click.command()
@click.option(
    '--log-level',
    default='INFO',
    type=click.Choice(__LOG_LEVELS__.keys(), case_sensitive=False),
    help='Determines the verbosity of script output')
@click.option(
    '--generator', '-g',
    default='java-jni',
    help='What code generator to run.  The choices are: '+'|'.join(GENERATORS.keys())+'. ' +
         'When using custom, provide the plugin path using `--generator custom:<path_to_plugin>:<plugin_module_name>` syntax. ' +
         'For example, `--generator custom:./my_plugin:my_plugin_module` will load `./my_plugin/my_plugin_module/__init.py__` ' +
         'that defines a subclass of CodeGenerator named CustomGenerator.')
@click.option(
    '--option',
    multiple=True,
    help="Extra generator options, of the form: --option key:value")
@click.option(
    '--output-dir',
    type=click.Path(exists=False),
    default=".",
    help='Where to generate the code')
@click.option(
    '--dry-run',
    default=False,
    is_flag=True,
    help='If to actually generate')
@click.option(
    '--name-only',
    default=False,
    is_flag=True,
    help='Output just a list of file names that would be generated')
@click.option(
    '--expected-outputs',
    type=click.Path(exists=True),
    default=None,
    help='A file containing all expected outputs. Script will fail if outputs do not match')
@click.option(
    '--format/--no-format',
    'format_output',
    default=True,
    help='Format generated Kotlin and C/C++ files (default: enabled)')
@click.argument(
    'idl_path',
    type=click.Path(exists=True))
def main(log_level, generator, option, output_dir, dry_run, name_only, expected_outputs, format_output, idl_path):
    """
    Parses MATTER IDL files (.matter) and performs SDK code generation
    as set up by the program arguments.
    """
    if _has_coloredlogs:
        coloredlogs.install(level=__LOG_LEVELS__[
                            log_level], fmt='%(asctime)s %(levelname)-7s %(message)s')
    else:
        logging.basicConfig(
            level=__LOG_LEVELS__[log_level],
            format='%(asctime)s %(levelname)-7s %(message)s',
            datefmt='%Y-%m-%d %H:%M:%S'
        )

    if name_only:
        storage = ListGeneratedFilesStorage()
    else:
        storage = FileSystemGeneratorStorage(output_dir)

    log.info("Parsing idl from '%s'", idl_path)
    with open(idl_path) as f:
        idl_tree = CreateParser().parse(f.read(), file_name=idl_path)

    plugin_module = None
    if generator.startswith('custom:'):
        # check that the plugin path is provided
        custom_params = generator.split(':')
        if len(custom_params) != 3:
            log.fatal("Custom generator format not valid. Please use --generator custom:<path>:<module>")
            sys.exit(1)
        (generator, plugin_path, plugin_module) = custom_params

        log.info("Using CustomGenerator at plugin path '%s.%s'", plugin_path, plugin_module)
        sys.path.append(plugin_path)
        generator = 'CUSTOM'

    extra_args = {}
    for o in option:
        if ':' not in o:
            log.fatal("Please specify options as '<key>:<value>'. %r is not valid. ", o)
            sys.exit(1)
        key, value = o.split(':')
        extra_args[key] = value

    log.info("Running code generator '%s'", generator)
    generator = CodeGenerator.FromString(generator).Create(storage, idl=idl_tree, plugin_module=plugin_module, **extra_args)
    generator.render(dry_run)

    if format_output and not dry_run and not name_only:
        outputs = [os.path.join(output_dir, name) for name in storage.generated_paths if name]

        # Split output files by extension.
        name_dict = {}
        for name in outputs:
            _, extension = os.path.splitext(name)
            name_dict.setdefault(extension, []).append(name)

        if kt_files := name_dict.get('.kt'):
            log.debug("Formatting kt_files: '%s'", kt_files)
            format_kotlin_files(kt_files)

        cpp_files = []
        for ext in [".h", ".cpp", ".c", ".hpp"]:
            cpp_files.extend(name_dict.get(ext, []))
        if cpp_files:
            format_cpp_files(cpp_files)

    if expected_outputs:
        with open(expected_outputs) as fin:
            expected = set()
            for line in fin.readlines():
                line = line.strip()
                for expanded_path in expand_path_for_idl(idl_tree, line):
                    expected.add(expanded_path)

            if expected != storage.generated_paths:
                log.fatal("expected and generated files do not match.")

                extra = storage.generated_paths - expected
                missing = expected - storage.generated_paths

                for name in extra:
                    log.fatal("   '%s' was generated but not expected", name)

                for name in missing:
                    log.fatal("   '%s' was expected but not generated", name)

                sys.exit(1)

    log.info("Done")


if __name__ == '__main__':
    main(auto_envvar_prefix='CHIP')
