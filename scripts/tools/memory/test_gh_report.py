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
"""Tests for finding size artifacts on GitHub."""

import io
import json
import logging
import unittest
import zipfile
from types import SimpleNamespace
from unittest import mock

import gh_report
import memdf.report
import memdf.util.config
import memdf.util.github
import memdf.util.sqlite
from memdf import Config

BASE = 'b' * 40
HEAD = 'a' * 40
PR = 123

BASE_ARTIFACT = 1
PR_ARTIFACT = 2
FILLER_ARTIFACT = 3

BASE_RUN = 10
UNRELATED_RUN = 11
OTHER_SIZE_RUN = 12

ALWAYS = 1000


class HttpError(Exception):
    def __init__(self, code: int):
        super().__init__(f'HTTP {code}')
        self.code = code


def artifact(artifact_id: int, name: str, created_at: str = '2026-12-25T00:00:00Z') -> SimpleNamespace:
    return SimpleNamespace(id=artifact_id, name=name, created_at=created_at)


def base_artifact() -> SimpleNamespace:
    return artifact(BASE_ARTIFACT, f'Size,Test-Examples,122,{BASE},{"c" * 40},push')


def pr_artifact() -> SimpleNamespace:
    return artifact(PR_ARTIFACT, f'Size,Test-Examples,{PR},{HEAD},{BASE},pull_request')


def size_zip(commit: str, parent: str, event: str, flash: int) -> bytes:
    report = {
        'platform': 'test', 'config': 'board', 'target': 'app',
        'hash': commit, 'parent': parent, 'time': 1, 'event': event,
        'pr': PR if event == 'pull_request' else 0,
        'frames': {'region': [{'region': 'FLASH', 'size': flash}]},
    }
    blob = io.BytesIO()
    with zipfile.ZipFile(blob, 'w') as z:
        z.writestr('test-sizes.json', json.dumps(report))
    return blob.getvalue()


class FakeGhApi:
    """Serves artifact pages and the workflow runs of the base commit.

    `page_failures` and `run_failures` map a page number or run id to the number
    of requests that fail with `status` before one succeeds.
    """

    def __init__(self, pages: list[list[SimpleNamespace]],
                 page_failures: dict[int, int] | None = None,
                 run_failures: dict[int, int] | None = None,
                 status: int = 500):
        self.pages = pages
        self.page_failures = dict(page_failures or {})
        self.run_failures = dict(run_failures or {})
        self.status = status
        self.page_requests: list[int] = []
        self.run_queries: list[str] = []
        self.actions = self

    def fail_if_requested(self, failures: dict[int, int], key: int):
        if failures.get(key, 0) > 0:
            failures[key] -= 1
            raise HttpError(self.status)

    def list_artifacts_for_repo(self, per_page: int = 100, page: int = 1):
        self.page_requests.append(page)
        self.fail_if_requested(self.page_failures, page)
        return SimpleNamespace(artifacts=self.pages[page - 1] if page <= len(self.pages) else [])

    def list_workflow_runs_for_repo(self, head_sha: str, event: str, per_page: int = 100, page: int = 1):
        self.run_queries.append(head_sha)
        runs = []
        if head_sha == BASE and event == 'push' and page == 1:
            runs = [SimpleNamespace(id=UNRELATED_RUN, path='.github/workflows/lint.yml'),
                    SimpleNamespace(id=OTHER_SIZE_RUN, path='.github/workflows/examples-other.yaml'),
                    SimpleNamespace(id=BASE_RUN, path='.github/workflows/examples-test.yaml')]
        return SimpleNamespace(workflow_runs=runs)

    def list_workflow_run_artifacts(self, run_id: int, per_page: int = 100, page: int = 1):
        assert run_id != UNRELATED_RUN, 'only size workflows should be examined'
        self.fail_if_requested(self.run_failures, run_id)
        return SimpleNamespace(artifacts=[base_artifact()] if run_id == BASE_RUN and page == 1 else [])


class SizeArtifactTest(unittest.TestCase):

    def setUp(self):
        logging.disable(logging.CRITICAL)
        self.addCleanup(logging.disable, logging.NOTSET)
        sleep = mock.patch('time.sleep')
        sleep.start()
        self.addCleanup(sleep.stop)

    def context(self, api: FakeGhApi) -> gh_report.SizeContext:
        config = Config().init({
            **memdf.util.config.CONFIG,
            **memdf.util.github.CONFIG,
            **memdf.util.sqlite.CONFIG,
            **memdf.report.OUTPUT_CONFIG,
            **gh_report.GITHUB_CONFIG,
            **gh_report.DB_CONFIG,
            **gh_report.REPORT_CONFIG,
        })
        config.argparse.add_argument('inputs', nargs='*')
        config.parse(['test', '--report-pr', '--github-token', 'SKIP'])
        context = gh_report.SizeContext(config)
        self.addCleanup(context.db.close)
        context.gh.ghapi = api
        blobs = {
            BASE_ARTIFACT: size_zip(BASE, 'c' * 40, 'push', 1000),
            PR_ARTIFACT: size_zip(HEAD, BASE, 'pull_request', 1024),
        }
        context.gh.download_artifact = blobs.get
        return context

    def assert_reported(self, context: gh_report.SizeContext):
        context.read_inputs()
        reports = context.report_matching_commits()
        self.assertEqual(list(reports), [f'{PR},{BASE},{HEAD}'])
        self.assertEqual(reports[f'{PR},{BASE},{HEAD}']['change'].tolist(), [24])

    def test_report_when_base_is_listed(self):
        api = FakeGhApi([[pr_artifact(), base_artifact()]])
        self.assert_reported(self.context(api))
        self.assertEqual(api.run_queries, [])

    def test_listing_continues_after_failed_request(self):
        filler = artifact(FILLER_ARTIFACT, 'unrelated')
        api = FakeGhApi([[pr_artifact()], [filler], [base_artifact()]], page_failures={2: 2})
        self.assert_reported(self.context(api))
        self.assertEqual(api.run_queries, [])

    def test_base_is_found_when_not_listed(self):
        api = FakeGhApi([[pr_artifact()]])
        self.assert_reported(self.context(api))

    def test_base_is_found_when_listing_keeps_failing(self):
        api = FakeGhApi([[pr_artifact()], [base_artifact()]], page_failures={2: ALWAYS})
        self.assert_reported(self.context(api))

    def test_listing_skips_page_that_keeps_failing(self):
        filler = artifact(FILLER_ARTIFACT, 'unrelated')
        api = FakeGhApi([[filler], [filler], [pr_artifact(), base_artifact()]], page_failures={2: ALWAYS})
        self.assert_reported(self.context(api))

    def test_listing_ends_when_every_page_fails(self):
        api = FakeGhApi([[pr_artifact()]], page_failures=dict.fromkeys(range(1, 100), ALWAYS))
        self.context(api).read_inputs()
        self.assertLess(max(api.page_requests), 10)

    def test_client_error_is_not_retried(self):
        api = FakeGhApi([[pr_artifact()]], page_failures=dict.fromkeys(range(1, 100), ALWAYS), status=403)
        self.context(api).read_inputs()
        self.assertEqual(api.page_requests, sorted(set(api.page_requests)))

    def test_base_is_found_when_another_run_keeps_failing(self):
        api = FakeGhApi([[pr_artifact()]], run_failures={OTHER_SIZE_RUN: ALWAYS})
        self.assert_reported(self.context(api))

    def test_base_is_found_after_failed_run_request(self):
        api = FakeGhApi([[pr_artifact()]], run_failures={BASE_RUN: 2})
        self.assert_reported(self.context(api))

    def test_base_lookups_are_limited_to_newest_reports(self):
        def pr_with_missing_base(i: int) -> SimpleNamespace:
            return artifact(100 + i, f'Size,Test-Examples,{i},{i:040x},{1000 + i:040x},pull_request',
                            f'2026-12-25T00:{i:02}:00Z')
        api = FakeGhApi([[pr_with_missing_base(i) for i in range(60)]])
        self.context(api).read_inputs()
        limit = gh_report.MAX_BASE_LOOKUPS
        self.assertEqual(api.run_queries, [f'{1000 + i:040x}' for i in range(59, 59 - limit, -1)])

    def test_each_missing_base_is_queried_once(self):
        other = artifact(4, f'Size,Other-Examples,{PR},{HEAD},{BASE},pull_request')
        api = FakeGhApi([[pr_artifact(), other]])
        self.assert_reported(self.context(api))
        self.assertEqual(api.run_queries, [BASE])

    def test_no_report_when_base_was_never_built(self):
        orphan = artifact(PR_ARTIFACT, f'Size,Test-Examples,{PR},{HEAD},{"d" * 40},pull_request')
        context = self.context(FakeGhApi([[orphan]]))
        context.read_inputs()
        self.assertEqual(context.report_matching_commits(), {})


if __name__ == '__main__':
    unittest.main()
