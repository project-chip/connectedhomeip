#!/usr/bin/env python3
#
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
#

import http.client
import io
import os
import subprocess
import sys
import tempfile
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

from click.testing import CliRunner

sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "../..")))

# pylint: disable=wrong-import-position
import codegen  # noqa: E402


class _FakeResponse(io.BytesIO):
    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()
        return False


class _TruncatedResponse:
    def __init__(self, partial: bytes):
        self._partial = partial
        self._sent = False

    def read(self, size: int = -1) -> bytes:
        if not self._sent:
            self._sent = True
            return self._partial
        raise http.client.IncompleteRead(self._partial, expected=len(self._partial) + 10)

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        return False


class _FakeSocket:
    def __init__(self, raw_response: bytes):
        self._raw_response = raw_response

    def makefile(self, mode: str):
        return io.BytesIO(self._raw_response)


def _make_http_response(body: bytes, content_length: int | str) -> http.client.HTTPResponse:
    raw = (
        b"HTTP/1.1 200 OK\r\n"
        + f"Content-Length: {content_length}\r\n".encode("ascii")
        + b"\r\n"
        + body
    )
    response = http.client.HTTPResponse(_FakeSocket(raw))
    response.begin()
    return response


class TestDownloadFileWithRetry(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.dest = Path(self._tmp.name) / "ktfmt.jar"

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_succeeds_on_first_attempt(self) -> None:
        sleeps: list[float] = []
        seen_requests: list[tuple] = []

        def fake_urlopen(request, timeout):
            seen_requests.append((request, timeout))
            return _FakeResponse(b"jar-bytes")

        with mock.patch.object(codegen.urllib.request, "urlopen", side_effect=fake_urlopen):
            result = codegen.download_file_with_retry(
                "https://example.invalid/ktfmt.jar",
                self.dest,
                max_attempts=3,
                timeout=15,
                initial_delay=2.0,
                sleep_fn=sleeps.append,
            )

        self.assertEqual(result, self.dest)
        self.assertEqual(self.dest.read_bytes(), b"jar-bytes")
        self.assertEqual(sleeps, [])
        self.assertEqual(len(seen_requests), 1)
        req, timeout = seen_requests[0]
        self.assertEqual(req.full_url, "https://example.invalid/ktfmt.jar")
        self.assertEqual(req.get_header("User-agent"), "Mozilla/5.0")
        self.assertEqual(timeout, 15)

    def test_retries_transient_errors_with_exponential_backoff(self) -> None:
        sleeps: list[float] = []
        outcomes = [
            urllib.error.HTTPError("https://example.invalid/ktfmt.jar", 404, "Not Found", hdrs=None, fp=None),
            urllib.error.URLError("temporary DNS failure"),
            _TruncatedResponse(b"partial"),
            _FakeResponse(b"complete-jar"),
        ]

        def fake_urlopen(request, timeout):
            outcome = outcomes.pop(0)
            if isinstance(outcome, BaseException):
                raise outcome
            return outcome

        with mock.patch.object(codegen.urllib.request, "urlopen", side_effect=fake_urlopen):
            result = codegen.download_file_with_retry(
                "https://example.invalid/ktfmt.jar",
                self.dest,
                max_attempts=4,
                initial_delay=2.0,
                sleep_fn=sleeps.append,
            )

        self.assertEqual(result, self.dest)
        self.assertEqual(self.dest.read_bytes(), b"complete-jar")
        self.assertEqual(sleeps, [2.0, 4.0, 8.0])

    def test_raises_after_exhausting_retries_and_removes_partial_file(self) -> None:
        sleeps: list[float] = []

        def fake_urlopen(request, timeout):
            return _TruncatedResponse(b"partial-bytes")

        with (
            mock.patch.object(codegen.urllib.request, "urlopen", side_effect=fake_urlopen),
            self.assertRaises(http.client.IncompleteRead),
        ):
            codegen.download_file_with_retry(
                "https://example.invalid/ktfmt.jar",
                self.dest,
                max_attempts=3,
                initial_delay=1.5,
                sleep_fn=sleeps.append,
            )

        self.assertEqual(sleeps, [1.5, 3.0])
        self.assertFalse(self.dest.exists())

    def test_retries_truncated_http_response_on_content_length_mismatch(self) -> None:
        sleeps: list[float] = []
        responses = [
            _make_http_response(b"partial", content_length=20),
            _make_http_response(b"complete-jar", content_length=len(b"complete-jar")),
        ]

        with mock.patch.object(codegen.urllib.request, "urlopen", side_effect=responses):
            result = codegen.download_file_with_retry(
                "https://example.invalid/ktfmt.jar",
                self.dest,
                max_attempts=3,
                initial_delay=1.0,
                sleep_fn=sleeps.append,
            )

        self.assertEqual(result, self.dest)
        self.assertEqual(self.dest.read_bytes(), b"complete-jar")
        self.assertEqual(sleeps, [1.0])

    def test_raises_content_too_short_when_http_response_stays_truncated(self) -> None:
        sleeps: list[float] = []

        def fake_urlopen(request, timeout):
            return _make_http_response(b"short", content_length=64)

        with (
            mock.patch.object(codegen.urllib.request, "urlopen", side_effect=fake_urlopen),
            self.assertRaises(urllib.error.ContentTooShortError),
        ):
            codegen.download_file_with_retry(
                "https://example.invalid/ktfmt.jar",
                self.dest,
                max_attempts=2,
                initial_delay=1.0,
                sleep_fn=sleeps.append,
            )

        self.assertEqual(sleeps, [1.0])
        self.assertFalse(self.dest.exists())

    def test_retries_malformed_content_length_header(self) -> None:
        sleeps: list[float] = []
        responses = [
            _make_http_response(b"partial", content_length="10, 20"),
            _make_http_response(b"complete-jar", content_length=len(b"complete-jar")),
        ]

        with mock.patch.object(codegen.urllib.request, "urlopen", side_effect=responses):
            result = codegen.download_file_with_retry(
                "https://example.invalid/ktfmt.jar",
                self.dest,
                max_attempts=2,
                initial_delay=1.0,
                sleep_fn=sleeps.append,
            )

        self.assertEqual(result, self.dest)
        self.assertEqual(self.dest.read_bytes(), b"complete-jar")
        self.assertEqual(sleeps, [1.0])

    def test_raises_http_exception_on_persistent_malformed_content_length(self) -> None:
        sleeps: list[float] = []

        def fake_urlopen(request, timeout):
            return _make_http_response(b"data", content_length="invalid")

        with (
            mock.patch.object(codegen.urllib.request, "urlopen", side_effect=fake_urlopen),
            self.assertRaises(http.client.HTTPException),
        ):
            codegen.download_file_with_retry(
                "https://example.invalid/ktfmt.jar",
                self.dest,
                max_attempts=2,
                initial_delay=1.0,
                sleep_fn=sleeps.append,
            )

        self.assertEqual(sleeps, [1.0])
        self.assertFalse(self.dest.exists())

    def test_closes_http_error_before_retry_sleep_only(self) -> None:
        fp1 = io.BytesIO(b"first error")
        fp2 = io.BytesIO(b"second error")
        err1 = urllib.error.HTTPError("https://example.invalid/ktfmt.jar", 503, "Unavailable", hdrs=None, fp=fp1)
        err2 = urllib.error.HTTPError("https://example.invalid/ktfmt.jar", 503, "Unavailable", hdrs=None, fp=fp2)
        closed_before_sleep: list[bool] = []

        def record_sleep(_delay: float) -> None:
            closed_before_sleep.append(fp1.closed)

        try:
            with (
                mock.patch.object(codegen.urllib.request, "urlopen", side_effect=[err1, err2]),
                self.assertRaises(urllib.error.HTTPError),
            ):
                codegen.download_file_with_retry(
                    "https://example.invalid/ktfmt.jar",
                    self.dest,
                    max_attempts=2,
                    initial_delay=1.0,
                    sleep_fn=record_sleep,
                )

            self.assertEqual(closed_before_sleep, [True])
            self.assertTrue(fp1.closed)
            self.assertFalse(fp2.closed)
        finally:
            err2.close()

    def test_rejects_non_positive_max_attempts(self) -> None:
        with self.assertRaises(ValueError):
            codegen.download_file_with_retry("https://example.invalid/ktfmt.jar", self.dest, max_attempts=0)


class TestFormattingAndCli(unittest.TestCase):
    def test_format_kotlin_files_propagates_download_error(self) -> None:
        err = urllib.error.HTTPError(codegen.KTFMT_JAR_URL, 404, "Not Found", hdrs=None, fp=None)
        with (
            mock.patch.object(codegen, "download_file_with_retry", side_effect=err),
            self.assertRaises(urllib.error.HTTPError),
        ):
            codegen.format_kotlin_files(["Foo.kt"])

    def test_format_kotlin_files_propagates_java_failure(self) -> None:
        with (
            mock.patch.object(codegen, "download_file_with_retry", return_value=Path("/tmp/fake.jar")),
            mock.patch.object(
                codegen.subprocess,
                "check_call",
                side_effect=subprocess.CalledProcessError(1, ["java"]),
            ), self.assertRaises(subprocess.CalledProcessError)
        ):
            codegen.format_kotlin_files(["Foo.kt"])

    def _run_cli_with_generated_files(self, extra_args: list[str], generated_paths: set[str]):
        runner = CliRunner()
        with tempfile.TemporaryDirectory() as tmpdir:
            idl_path = Path(tmpdir) / "test.matter"
            idl_path.write_text("", encoding="utf-8")

            fake_generator = mock.MagicMock()

            def fake_create(storage, **kwargs):
                def fake_render(dry_run):
                    storage._generated_paths.update(generated_paths)

                fake_generator.render.side_effect = fake_render
                return fake_generator

            fake_generator_enum = mock.MagicMock()
            fake_generator_enum.Create.side_effect = fake_create

            with (
                mock.patch.object(codegen, "CreateParser") as mock_parser,
                mock.patch.object(codegen.CodeGenerator, "FromString", return_value=fake_generator_enum),
            ):
                mock_parser.return_value.parse.return_value = mock.MagicMock()
                return runner.invoke(
                    codegen.main,
                    ["--output-dir", tmpdir, "--generator", "kotlin-class"] + extra_args + [str(idl_path)],
                )

    def test_cli_fails_when_kotlin_formatting_raises(self) -> None:
        err = urllib.error.HTTPError(codegen.KTFMT_JAR_URL, 404, "Not Found", hdrs=None, fp=None)
        with mock.patch.object(codegen, "format_kotlin_files", side_effect=err):
            result = self._run_cli_with_generated_files([], {"Cluster.kt"})

        self.assertNotEqual(result.exit_code, 0)
        self.assertIsInstance(result.exception, urllib.error.HTTPError)

    def test_cli_skips_formatting_for_no_format_dry_run_and_name_only(self) -> None:
        for flag in (["--no-format"], ["--dry-run"], ["--name-only"]):
            with (
                mock.patch.object(codegen, "format_kotlin_files") as mock_kt,
                mock.patch.object(codegen, "format_cpp_files") as mock_cpp,
            ):
                result = self._run_cli_with_generated_files(flag, {"Cluster.kt", "Cluster.cpp"})

            self.assertEqual(result.exit_code, 0, msg=f"Unexpected failure for {flag}: {result.output}")
            mock_kt.assert_not_called()
            mock_cpp.assert_not_called()


if __name__ == "__main__":
    unittest.main()
