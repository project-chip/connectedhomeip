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

import json
import os
import sys
import tempfile
import unittest
from datetime import UTC, datetime, timedelta
from types import SimpleNamespace
from typing import Any
from unittest.mock import MagicMock, patch

# Ensure the parent directory is in the path so we can import pr_checker_bot
sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))

# isort: split

# pylint: disable=wrong-import-position
from pr_checker_bot import (ELIGIBILITY_COMMENT_MARKER, MAX_DISPLAYED_CI_FAILURES, MERGEABLE_BACKOFF_FACTOR,  # noqa: E402
                            MERGEABLE_RETRY_LIMIT, PrCheckerBot, PRContext, UnresolvedThread, ValidationCheck, check_ci)


class TestPrCheckerBot(unittest.TestCase):
    """Unit tests for the PR checker bot."""

    def setUp(self) -> None:
        """Sets up the test case by creating a temporary config file and mocking the Github API."""
        # Create a temporary config file for testing
        self.config_content = """
nxp:
  maintainers:
    - doru91
    - nxpdev
  paths:
    - "src/platform/nxp/**"
    - "examples/**/nxp/**"

esp32:
  maintainers:
    - esp32dev
  paths:
    - "src/platform/ESP32/**"
"""
        with tempfile.NamedTemporaryFile(delete=False, mode="w", suffix=".yaml") as f:
            f.write(self.config_content)
            self.temp_config_name = f.name
        self.addCleanup(os.unlink, self.temp_config_name)

        # Patch Github initialization so we don't hit the network
        self.github_patcher = patch("pr_checker_bot.Github")
        self.mock_github_class = self.github_patcher.start()
        self.addCleanup(self.github_patcher.stop)

        self.mock_github_instance = MagicMock()
        self.mock_github_class.return_value = self.mock_github_instance
        self.mock_repo = MagicMock()
        self.mock_repo.full_name = "dummy/repo"
        self.mock_github_instance.get_repo.return_value = self.mock_repo
        self.mock_github_instance.get_user.return_value.login = "pr-checker-bot"

        # Default mock commit with passing CI
        self.mock_commit = MagicMock()
        self.mock_commit.get_combined_status.return_value.state = "success"
        self.mock_commit.get_combined_status.return_value.total_count = 0
        self.mock_commit.get_combined_status.return_value.statuses = []
        # Default mock 10 successful check suites to pass the minimum checks count guard
        mock_suite = MagicMock()
        mock_suite.status = "completed"
        mock_suite.conclusion = "success"
        self.mock_commit.get_check_suites.return_value = [mock_suite] * 10
        self.mock_repo.get_commit.return_value = self.mock_commit

        # Patch PRContext methods to avoid network/GraphQL calls by default
        self.unresolved_threads_patcher = patch(
            "pr_checker_bot.PRContext._load_unresolved_threads", return_value=[]
        )
        self.mock_load_unresolved_threads = self.unresolved_threads_patcher.start()
        self.addCleanup(self.unresolved_threads_patcher.stop)

        self.pullapprove_patcher = patch(
            "pr_checker_bot.PRContext._check_pullapprove_green", return_value=False
        )
        self.mock_check_pullapprove_green = self.pullapprove_patcher.start()
        self.addCleanup(self.pullapprove_patcher.stop)

        # Initialize bot under test
        self.bot = PrCheckerBot(
            token="dummy_token",
            repo_name="dummy/repo",
            config_path=self.temp_config_name,
            dry_run=False,
        )

    def create_mock_file(self, filename: str) -> MagicMock:
        """Creates a mock file object with the given filename."""
        mock_file = MagicMock()
        mock_file.filename = filename
        mock_file.previous_filename = None
        return mock_file

    def create_mock_review(self, username: str, state: str) -> MagicMock:
        """Creates a mock review object with the given user and state."""
        mock_review = MagicMock()
        mock_review.user.login = username
        mock_review.state = state
        return mock_review

    def create_mock_pr(
        self,
        number: int,
        title: str,
        author: str,
        files: list[MagicMock],
        reviews: list[MagicMock],
        comments: list[MagicMock] | None = None,
        draft: bool = False,
    ) -> MagicMock:
        """Creates a mock PullRequest object with the given parameters."""
        mock_pr = MagicMock()
        mock_pr.number = number
        mock_pr.title = title
        mock_pr.user.login = author
        mock_pr.draft = draft
        mock_pr.state = "open"
        mock_pr.mergeable = True
        mock_pr.get_files.return_value = files
        mock_pr.get_reviews.return_value = reviews
        mock_pr.get_issue_comments.return_value = comments or []
        mock_pr.head.sha = "dummy_sha"
        return mock_pr

    def test_config_loading(self) -> None:
        """Tests that the YAML config is parsed correctly into PlatformGroup objects."""
        self.assertEqual(len(self.bot.groups), 2)
        self.assertIn("nxp", self.bot.groups)
        self.assertIn("esp32", self.bot.groups)

        nxp_group = self.bot.groups["nxp"]
        self.assertEqual(nxp_group.maintainers, ["doru91", "nxpdev"])
        self.assertEqual(nxp_group.paths, ["examples/**/nxp/**", "src/platform/nxp/**"])

    def test_file_matching(self) -> None:
        """Tests that file path matching against platform groups functions correctly."""
        nxp_group = self.bot.groups["nxp"]

        self.assertTrue(
            nxp_group.matches_file("src/platform/nxp/SystemTimeSupport.cpp")
        )
        self.assertTrue(
            nxp_group.matches_file("src/platform/nxp/rt/rt1060/SystemTimeSupport.cpp")
        )
        self.assertTrue(
            nxp_group.matches_file("examples/all-clusters-app/nxp/main.cpp")
        )

        self.assertFalse(
            nxp_group.matches_file("src/platform/ESP32/SystemTimeSupport.cpp")
        )
        self.assertFalse(nxp_group.matches_file("src/app/Command.cpp"))

    def test_get_pr_review_states(self) -> None:
        """Tests that the correct active reviewers are identified from the chronological reviews list."""
        reviews = [
            self.create_mock_review("doru91", "COMMENTED"),
            self.create_mock_review("nxpdev", "APPROVED"),
            self.create_mock_review("doru91", "CHANGES_REQUESTED"),
            self.create_mock_review("doru91", "APPROVED"),  # approved later
            self.create_mock_review(
                "nxpdev", "CHANGES_REQUESTED"
            ),  # requested changes later
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", [], reviews)
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        approvers, change_requesters = context.approvers, context.change_requesters

        # doru91 should be in approvers (latest was approved)
        # nxpdev should NOT be in approvers (latest was changes requested)
        self.assertIn("doru91", approvers)
        self.assertNotIn("nxpdev", approvers)
        self.assertIn("nxpdev", change_requesters)

        # test dismissed
        reviews2 = [
            self.create_mock_review("doru91", "APPROVED"),
            self.create_mock_review("doru91", "DISMISSED"),
        ]
        mock_pr2 = self.create_mock_pr(2, "Test PR 2", "author", [], reviews2)
        context2 = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr2,
            self.bot.groups,
            False,
            set(),
        )
        approvers2 = context2.approvers
        self.assertNotIn("doru91", approvers2)

    def test_analyze_pr_files_fully_covered(self) -> None:
        """Tests that all changed files are covered by platform groups."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
            self.create_mock_file("examples/all-clusters-app/nxp/main.cpp"),
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, [])
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        analysis = context.file_analysis
        matched_files = analysis.matched_files_per_group
        uncovered = analysis.uncovered_files

        self.assertEqual(uncovered, set())
        self.assertEqual(
            matched_files["nxp"],
            {
                "src/platform/nxp/SystemTimeSupport.cpp",
                "examples/all-clusters-app/nxp/main.cpp",
            },
        )
        self.assertNotIn("esp32", matched_files)

    def test_analyze_pr_files_not_fully_covered(self) -> None:
        """Tests that uncovered files are correctly identified."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
            self.create_mock_file("src/app/Command.cpp"),  # Uncovered
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, [])
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        analysis = context.file_analysis
        matched_files = analysis.matched_files_per_group
        uncovered = analysis.uncovered_files

        self.assertEqual(uncovered, {"src/app/Command.cpp"})
        self.assertEqual(
            matched_files["nxp"], {"src/platform/nxp/SystemTimeSupport.cpp"}
        )

    def test_analyze_pr_files_rename_bypass(self) -> None:
        """Tests that previous filenames of renamed files are also checked for coverage."""
        mock_file = self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")
        mock_file.previous_filename = "src/app/Command.cpp"
        files = [mock_file]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, [])
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        uncovered = context.file_analysis.uncovered_files

        self.assertIn("src/app/Command.cpp", uncovered)

    def test_check_and_process_pr_draft(self) -> None:
        """Tests that drafts are skipped entirely without checking files."""
        mock_pr = self.create_mock_pr(1, "Test PR", "author", [], [], draft=True)
        self.bot.check_and_process_pr(mock_pr)

        # Verify no files were fetched
        mock_pr.get_files.assert_not_called()

    def test_check_and_process_pr_not_eligible(self) -> None:
        """Tests that PR containing uncovered files is skipped and not merged."""
        files = [
            self.create_mock_file("src/app/Command.cpp"),
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, [])
        self.bot.check_and_process_pr(mock_pr)

        # Should not merge
        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_not_called()

    def test_check_and_process_pr_needs_approval(self) -> None:
        """Tests that PR lacking platform maintainer approvals does not merge and gets an eligibility comment."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
        ]
        # Approver is 'random_user', not a maintainer
        reviews = [
            self.create_mock_review("random_user", "APPROVED"),
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)
        self.bot.check_and_process_pr(mock_pr)

        # Should not merge, but should post eligibility comment
        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_called_once()
        self.assertIn(
            ELIGIBILITY_COMMENT_MARKER,
            mock_pr.create_issue_comment.call_args[0][0],
        )
        self.assertIn("Needs approval", mock_pr.create_issue_comment.call_args[0][0])

    def test_check_and_process_pr_already_commented_updates_if_different(self) -> None:
        """Tests that an existing eligibility comment is edited if the status has changed."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
        ]
        reviews: list[Any] = []
        # Existing eligibility comment with different body
        mock_comment = MagicMock()
        mock_comment.user.login = "pr-checker-bot"
        mock_comment.body = f"{ELIGIBILITY_COMMENT_MARKER}\nOutdated Info..."
        mock_pr = self.create_mock_pr(
            1, "Test PR", "author", files, reviews, comments=[mock_comment]
        )

        self.bot.check_and_process_pr(mock_pr)

        # Should not merge, should not create a new comment, but should edit the existing one
        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_not_called()
        mock_comment.edit.assert_called_once()

    def test_check_and_process_pr_already_commented_no_op_if_identical(self) -> None:
        """Tests that an existing eligibility comment is untouched if the status is identical."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
        ]
        reviews: list[Any] = []
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # First run: posts the eligibility comment
        self.bot.check_and_process_pr(mock_pr)
        mock_pr.create_issue_comment.assert_called_once()
        posted_comment_body = mock_pr.create_issue_comment.call_args[0][0]

        # Set up the PR to return the posted comment in subsequent get_issue_comments() calls
        mock_comment = MagicMock()
        mock_comment.user.login = "pr-checker-bot"
        mock_comment.body = posted_comment_body
        mock_pr.get_issue_comments.return_value = [mock_comment]

        # Reset mocks
        mock_pr.merge.reset_mock()
        mock_pr.create_issue_comment.reset_mock()
        mock_comment.edit.reset_mock()

        # Second run: should be a no-op since status is identical
        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_not_called()
        mock_comment.edit.assert_not_called()

    def test_check_and_process_pr_fully_approved_merge(self) -> None:
        """Tests that PR is merged and commented when fully approved."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
        ]
        reviews = [
            self.create_mock_review("doru91", "APPROVED"),
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        self.bot.check_and_process_pr(mock_pr)

        # Should merge and comment
        self.assertEqual(mock_pr.create_issue_comment.call_count, 1)
        self.assertIn(
            "Platform Maintainers Auto-Merge Executed",
            mock_pr.create_issue_comment.call_args[0][0],
        )
        self.assertIn(
            "approved by @doru91", mock_pr.create_issue_comment.call_args[0][0]
        )

        mock_pr.merge.assert_called_once_with(
            merge_method="squash",
            commit_title=f"Test PR (Auto-merged by platform-bot) (#{mock_pr.number})",
            sha="dummy_sha",
        )

    def test_check_and_process_pr_multi_group_approved(self) -> None:
        """Tests that PR is merged when all affected platform groups have approved."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
            self.create_mock_file("src/platform/ESP32/SystemTimeSupport.cpp"),
        ]
        reviews = [
            self.create_mock_review("doru91", "APPROVED"),
            self.create_mock_review("esp32dev", "APPROVED"),
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        self.bot.check_and_process_pr(mock_pr)

        # Should merge because both groups are approved
        mock_pr.merge.assert_called_once()
        self.assertIn(
            "approved by @doru91", mock_pr.create_issue_comment.call_args[0][0]
        )
        self.assertIn(
            "approved by @esp32dev", mock_pr.create_issue_comment.call_args[0][0]
        )

    def test_check_and_process_pr_multi_group_missing_one_approval(self) -> None:
        """Tests that PR is not merged and lists pending groups when only some groups approved."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
            self.create_mock_file("src/platform/ESP32/SystemTimeSupport.cpp"),
        ]
        # Only doru91 approved, esp32dev has not
        reviews = [
            self.create_mock_review("doru91", "APPROVED"),
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        self.bot.check_and_process_pr(mock_pr)

        # Should NOT merge, should post eligibility indicating esp32 lacks approval
        mock_pr.merge.assert_not_called()
        self.assertIn(
            "- **esp32**: @esp32dev (❌ Needs approval)",
            mock_pr.create_issue_comment.call_args[0][0],
        )
        self.assertIn(
            "- **nxp**: @doru91, @nxpdev (✅ Approved)",
            mock_pr.create_issue_comment.call_args[0][0],
        )

    def test_check_and_process_pr_blocked_by_changes_requested(self) -> None:
        """Tests that any active changes requested review blocks auto-merge."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
        ]
        # doru91 approved, but someone else requested changes
        reviews = [
            self.create_mock_review("doru91", "APPROVED"),
            self.create_mock_review("other_user", "CHANGES_REQUESTED"),
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        self.bot.check_and_process_pr(mock_pr)

        # Should NOT merge because of the active changes requested
        mock_pr.merge.assert_not_called()

    def test_get_pr_review_states_comment_does_not_overwrite_approval(self) -> None:
        """Tests that a standard comment review does not overwrite an existing approval review."""
        reviews = [
            self.create_mock_review("doru91", "APPROVED"),
            self.create_mock_review("doru91", "COMMENTED"),
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", [], reviews)
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        self.assertIn("doru91", context.approvers)

    def test_get_pr_review_states_comment_does_not_overwrite_changes_requested(
        self,
    ) -> None:
        """Tests that a standard comment review does not overwrite an existing changes requested review."""
        reviews = [
            self.create_mock_review("doru91", "CHANGES_REQUESTED"),
            self.create_mock_review("doru91", "COMMENTED"),
        ]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", [], reviews)
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        self.assertIn("doru91", context.change_requesters)

    def test_check_and_process_pr_removes_comment_when_ineligible(self) -> None:
        """Tests that a stale eligibility comment is deleted if the PR is no longer eligible."""
        files = [
            self.create_mock_file(
                "src/app/Command.cpp"
            ),  # Uncovered file makes it ineligible
        ]
        mock_comment = MagicMock()
        mock_comment.user.login = "pr-checker-bot"
        mock_comment.body = f"{ELIGIBILITY_COMMENT_MARKER}\nSome status info..."
        mock_pr = self.create_mock_pr(
            1, "Test PR", "author", files, [], comments=[mock_comment]
        )

        self.bot.check_and_process_pr(mock_pr)

        mock_comment.delete.assert_called_once()
        mock_pr.merge.assert_not_called()

    def test_check_and_process_pr_removes_comment_when_no_changed_files(self) -> None:
        """Tests that a stale eligibility comment is deleted if the PR has no changed files."""
        files: list[Any] = []  # No changed files
        mock_comment = MagicMock()
        mock_comment.user.login = "pr-checker-bot"
        mock_comment.body = f"{ELIGIBILITY_COMMENT_MARKER}\nSome status info..."
        mock_pr = self.create_mock_pr(
            1, "Test PR", "author", files, [], comments=[mock_comment]
        )

        self.bot.check_and_process_pr(mock_pr)

        mock_comment.delete.assert_called_once()
        mock_pr.merge.assert_not_called()

    def test_check_and_process_pr_already_commented_deletes_duplicates(self) -> None:
        """Tests that duplicate eligibility comments are deleted and only one is kept/updated."""
        files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp"),
        ]
        reviews: list[Any] = []

        # We have two eligibility comments
        mock_comment1 = MagicMock()
        mock_comment1.user.login = "pr-checker-bot"
        mock_comment1.body = f"{ELIGIBILITY_COMMENT_MARKER}\nOutdated Info..."

        mock_comment2 = MagicMock()
        mock_comment2.user.login = "pr-checker-bot"
        mock_comment2.body = f"{ELIGIBILITY_COMMENT_MARKER}\nDuplicate Info..."

        mock_pr = self.create_mock_pr(
            1,
            "Test PR",
            "author",
            files,
            reviews,
            comments=[mock_comment1, mock_comment2],
        )

        self.bot.check_and_process_pr(mock_pr)

        # The first comment should be edited (updated)
        mock_comment1.edit.assert_called_once()
        # The second comment should be deleted
        mock_comment2.delete.assert_called_once()
        mock_pr.merge.assert_not_called()

    def test_config_loading_invalid_format(self) -> None:
        """Tests that ValueError is raised for various invalid config formats."""
        invalid_contents = [
            # Not a dict
            "[]",
            # Group name not string (YAML allows int keys)
            "123:\n  maintainers:\n    - dev\n  paths:\n    - 'path/**'",
            # Group data not dict
            "group: 'not a dict'",
            # Unrecognized keys
            "group:\n  maintainers:\n    - dev\n  paths:\n    - 'path/**'\n  extra: 1",
            # Maintainers not list
            "group:\n  maintainers: dev\n  paths:\n    - 'path/**'",
            # Paths not list
            "group:\n  maintainers:\n    - dev\n  paths: 'path/**'",
            # Empty maintainers
            "group:\n  maintainers: []\n  paths:\n    - 'path/**'",
            # Empty paths
            "group:\n  maintainers:\n    - dev\n  paths: []",
            # Empty maintainer string
            "group:\n  maintainers:\n    - ''\n  paths:\n    - 'path/**'",
            # Empty path string
            "group:\n  maintainers:\n    - dev\n  paths:\n    - ' '",
        ]

        for content in invalid_contents:
            with tempfile.NamedTemporaryFile(
                delete=False, mode="w", suffix=".yaml"
            ) as f:
                f.write(content)
                temp_name = f.name
            try:
                with self.assertRaises(ValueError):
                    PrCheckerBot(
                        token="dummy_token",
                        repo_name="dummy/repo",
                        config_path=temp_name,
                        dry_run=False,
                    )
            finally:
                os.unlink(temp_name)

    def test_check_and_process_pr_ci_pending_status_does_not_merge(self) -> None:
        """Tests that a PR is not merged when combined status is pending."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # Mock a pending CI status check
        mock_status = MagicMock()
        mock_status.context = "license/cla"
        mock_status.state = "pending"
        mock_status.description = "Checking CLA..."
        self.mock_commit.get_combined_status.return_value.statuses = [mock_status]

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        # Should still post/update eligibility comment
        mock_pr.create_issue_comment.assert_called_once()

    def test_check_and_process_pr_ci_pullapprove_pending_still_merges(self) -> None:
        """Tests that pullapprove pending status does not block merge."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # Mock pending pullapprove status but passing CLA status
        status_cla = MagicMock()
        status_cla.context = "license/cla"
        status_cla.state = "success"
        status_cla.description = "CLA signed"

        status_pa = MagicMock()
        status_pa.context = "pullapprove"
        status_pa.state = "pending"
        status_pa.description = "Pending approvals"

        self.mock_commit.get_combined_status.return_value.statuses = [
            status_cla,
            status_pa,
        ]

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_called_once()

    def test_check_and_process_pr_ci_failing_check_suite_does_not_merge(self) -> None:
        """Tests that a PR is not merged when check suite fails."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # Mock completed but failed check suite
        mock_suite = MagicMock()
        mock_suite.status = "completed"
        mock_suite.conclusion = "failure"
        mock_success_suite = MagicMock()
        mock_success_suite.status = "completed"
        mock_success_suite.conclusion = "success"
        self.mock_commit.get_check_suites.return_value = [mock_suite] + [
            mock_success_suite
        ] * 9

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_called_once()

    def test_check_and_process_pr_ci_incomplete_check_suite_does_not_merge(
        self,
    ) -> None:
        """Tests that a PR is not merged when check suite is still running."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # Mock in_progress check suite
        mock_suite = MagicMock()
        mock_suite.status = "in_progress"
        mock_suite.conclusion = None
        mock_success_suite = MagicMock()
        mock_success_suite.status = "completed"
        mock_success_suite.conclusion = "success"
        self.mock_commit.get_check_suites.return_value = [mock_suite] + [
            mock_success_suite
        ] * 9

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_called_once()

    def test_check_and_process_pr_ci_passing_non_blocking_check_suite_merges(
        self,
    ) -> None:
        """Tests that neutral/skipped/success check suites allow merge."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # Mock successful, neutral, and skipped check suites
        mock_suite1 = MagicMock()
        mock_suite1.status = "completed"
        mock_suite1.conclusion = "success"

        mock_suite2 = MagicMock()
        mock_suite2.status = "completed"
        mock_suite2.conclusion = "neutral"

        mock_suite3 = MagicMock()
        mock_suite3.status = "completed"
        mock_suite3.conclusion = "skipped"

        self.mock_commit.get_check_suites.return_value = [
            mock_suite1,
            mock_suite2,
            mock_suite3,
        ] + [mock_suite1] * 7

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_called_once()

    def test_check_and_process_pr_pullapprove_green_skips(self) -> None:
        """Tests that a PR is skipped (and comments removed) if pullapprove is green."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_comment = MagicMock()
        mock_comment.user.login = "pr-checker-bot"
        mock_comment.body = ELIGIBILITY_COMMENT_MARKER
        mock_pr = self.create_mock_pr(
            1, "Test PR", "author", files, reviews, comments=[mock_comment]
        )

        # Mock pullapprove green
        self.mock_check_pullapprove_green.return_value = True

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        # Should delete the eligibility comment
        mock_comment.delete.assert_called_once()
        mock_pr.create_issue_comment.assert_not_called()

    def test_check_and_process_pr_unresolved_comments_does_not_merge(self) -> None:
        """Tests that unresolved review threads block merge and print comment status."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # Mock an unresolved thread
        self.mock_load_unresolved_threads.return_value = [
            UnresolvedThread(
                author="jmartinez-silabs",
                body_preview="Maybe we could check...",
                url="https://github.com/project-chip/connectedhomeip/pull/1#discussion_r1",
            )
        ]

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_called_once()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("Has unresolved review conversations", comment_body)
        self.assertIn("jmartinez-silabs", comment_body)
        self.assertIn("Maybe we could check...", comment_body)

    def test_check_and_process_pr_closed_skips(self) -> None:
        """Tests that a closed PR is skipped."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)
        mock_pr.state = "closed"

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_not_called()

    def test_check_and_process_pr_single_pr_dry_run_bypasses_closed(self) -> None:
        """Tests that a closed PR is processed when single_pr_mode and dry_run are active."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)
        mock_pr.state = "closed"

        # Enable single_pr_mode and dry_run
        self.bot.single_pr_mode = True
        self.bot.dry_run = True

        self.bot.check_and_process_pr(mock_pr)

        # Should log and say "Would merge" in dry-run (which means checking passed and didn't return early)
        # Note: merge is not called in dry-run, but mock_pr.merge should not be called either.
        # We can assert that analyze_pr_files was called, proving it bypassed the state check.
        mock_pr.get_files.assert_called_once()

    def test_check_and_process_pr_skip_checks_comments(self) -> None:
        """Tests that COMMENTS skip check skips unresolved comment checking."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # Configure skip check
        self.bot.skip_checks = {ValidationCheck.COMMENTS}

        # Mock unresolved threads (should be ignored)
        self.mock_load_unresolved_threads.return_value = [
            UnresolvedThread(
                author="jmartinez-silabs",
                body_preview="unresolved",
                url="https://github.com/project-chip/connectedhomeip/pull/1#discussion_r1",
            )
        ]

        self.bot.check_and_process_pr(mock_pr)

        # Should merge because comments check was skipped
        mock_pr.merge.assert_called_once()

    def test_check_and_process_pr_skip_checks_ci(self) -> None:
        """Tests that CI skip check bypasses failing combined status."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # Configure skip check
        from pr_checker_bot import ValidationCheck

        self.bot.skip_checks = {ValidationCheck.CI}

        # Mock pending status (should be ignored)
        mock_status = MagicMock()
        mock_status.context = "license/cla"
        mock_status.state = "pending"
        self.mock_commit.get_combined_status.return_value.statuses = [mock_status]

        self.bot.check_and_process_pr(mock_pr)

        # Should merge because CI check was skipped
        mock_pr.merge.assert_called_once()

    def test_get_pr_review_states_disallows_self_approval(self) -> None:
        """Tests that a PR author cannot approve their own PR."""
        reviews = [
            self.create_mock_review("doru91", "APPROVED"),
        ]
        # PR is authored by "doru91"
        mock_pr = self.create_mock_pr(1, "Test PR", "doru91", [], reviews)
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        self.assertNotIn("doru91", context.approvers)

    def test_check_and_process_pr_deleted_author_skips(self) -> None:
        """Tests that a PR from a deleted/ghost author is skipped."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "ghost", files, reviews)
        # Simulate deleted user account where pr.user is None
        mock_pr.user = None

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_not_called()

    @patch("urllib.request.urlopen")
    def test_get_unresolved_threads_pagination_gating(
        self, mock_urlopen: MagicMock
    ) -> None:
        """Tests that _get_unresolved_threads appends a system blocker when hasNextPage is True."""
        # Stop the global patch to test the real method
        self.unresolved_threads_patcher.stop()
        self.addCleanup(self.unresolved_threads_patcher.start)

        mock_response = MagicMock()
        mock_response.read.return_value = json.dumps(
            {
                "data": {
                    "repository": {
                        "pullRequest": {
                            "reviewThreads": {
                                "pageInfo": {"hasNextPage": True},
                                "nodes": [],
                            }
                        }
                    }
                }
            }
        ).encode("utf-8")
        mock_urlopen.return_value.__enter__.return_value = mock_response

        mock_pr = self.create_mock_pr(1, "Test PR", "author", [], [])
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        unresolved = context.unresolved_threads

        self.assertEqual(len(unresolved), 1)
        self.assertEqual(unresolved[0].author, "system")
        self.assertIn("Too many review threads", unresolved[0].body_preview)

    @patch("urllib.request.urlopen")
    def test_get_unresolved_threads_malformed_graphql_response(
        self, mock_urlopen: MagicMock
    ) -> None:
        """Tests that _get_unresolved_threads raises RuntimeError if the JSON payload is missing key data structures."""
        # Stop the global patch to test the real method
        self.unresolved_threads_patcher.stop()
        self.addCleanup(self.unresolved_threads_patcher.start)

        mock_response = MagicMock()
        mock_response.read.return_value = json.dumps(
            {"data": {"repository": {}}}
        ).encode("utf-8")
        mock_urlopen.return_value.__enter__.return_value = mock_response

        mock_pr = self.create_mock_pr(1, "Test PR", "author", [], [])
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        with self.assertRaises(RuntimeError) as ctx:
            _ = context.unresolved_threads

        self.assertIn("missing PR repository/pullRequest data", str(ctx.exception))

    def test_check_and_process_pr_ci_insufficient_checks_does_not_merge(self) -> None:
        """Tests that a commit with fewer than 10 CI checks is treated as pending and does not merge."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        # Mock only 2 check suites (fewer than the required 10)
        mock_suite = MagicMock()
        mock_suite.status = "completed"
        mock_suite.conclusion = "success"
        self.mock_commit.get_check_suites.return_value = [mock_suite] * 2
        self.mock_commit.get_combined_status.return_value.statuses = []

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_called_once()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("CI checks are pending or failed", comment_body)

    def test_check_and_process_pr_merge_conflicts_does_not_merge(self) -> None:
        """Tests that a PR with merge conflicts is blocked from auto-merging."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)
        mock_pr.mergeable = False

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_called_once()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("PR has merge conflicts", comment_body)

    @patch("time.sleep", return_value=None)
    def test_check_and_process_pr_merge_conflicts_computing(self, mock_sleep: MagicMock) -> None:
        """Tests that a PR whose mergeability state is still computing is blocked."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)
        mock_pr.mergeable = None
        self.mock_repo.get_pull.return_value = mock_pr

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_called_once()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("Mergeability state is computing", comment_body)
        mock_sleep.assert_called()

    def test_check_and_process_pr_dependabot_merge(self) -> None:
        """Tests that a Dependabot PR is merged when all checks pass."""
        files = [self.create_mock_file("some/random/file.txt")]
        reviews: list[MagicMock] = []  # Dependabot doesn't need reviews
        mock_pr = self.create_mock_pr(
            1, "Bump dependency", "dependabot[bot]", files, reviews
        )

        self.bot.check_and_process_pr(mock_pr)

        # Should merge and comment
        self.assertEqual(mock_pr.create_issue_comment.call_count, 1)
        self.assertIn(
            "Dependabot Auto-Merge Executed",
            mock_pr.create_issue_comment.call_args[0][0],
        )
        mock_pr.merge.assert_called_once_with(
            merge_method="squash",
            commit_title="Bump dependency (Auto-merged by bot)",
            sha="dummy_sha",
        )

    def test_check_and_process_pr_dependabot_workflow_non_dependabot_skipped(
        self,
    ) -> None:
        """Tests that dependabot_merge workflow skips PRs not authored by dependabot[bot]."""
        self.bot.workflow_name = "dependabot_merge"
        files = [self.create_mock_file("some/random/file.txt")]
        mock_pr = self.create_mock_pr(1, "Regular PR", "regular_user", files, [])

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_not_called()

    def test_check_and_process_pr_dependabot_ci_failing(self) -> None:
        """Tests that a Dependabot PR is not merged if CI fails."""
        files = [self.create_mock_file("some/random/file.txt")]
        mock_pr = self.create_mock_pr(
            1, "Bump dependency", "dependabot[bot]", files, []
        )

        # Mock CI failure (one failing check suite)
        mock_suite = MagicMock()
        mock_suite.status = "completed"
        mock_suite.conclusion = "failure"
        mock_success_suite = MagicMock()
        mock_success_suite.status = "completed"
        mock_success_suite.conclusion = "success"
        self.mock_commit.get_check_suites.return_value = [mock_suite] + [
            mock_success_suite
        ] * 9

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        # Should NOT comment on failure for dependabot (action_noop)
        mock_pr.create_issue_comment.assert_not_called()

    def test_check_and_process_pr_dependabot_blocked_by_changes_requested(self) -> None:
        """Tests that a Dependabot PR is not merged if there are change requests."""
        files = [self.create_mock_file("some/random/file.txt")]
        reviews = [self.create_mock_review("maintainer", "CHANGES_REQUESTED")]
        mock_pr = self.create_mock_pr(
            1, "Bump dependency", "dependabot[bot]", files, reviews
        )

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_not_called()

    def test_check_and_process_pr_dependabot_blocked_by_unresolved_comments(
        self,
    ) -> None:
        """Tests that a Dependabot PR is not merged if there are unresolved comments."""
        files = [self.create_mock_file("some/random/file.txt")]
        mock_pr = self.create_mock_pr(
            1, "Bump dependency", "dependabot[bot]", files, []
        )

        # Mock unresolved threads
        self.mock_load_unresolved_threads.return_value = [
            {
                "author": "someone",
                "body_preview": "unresolved comment",
                "url": "some_url",
            }
        ]

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_not_called()

    def test_check_and_process_pr_dependabot_not_mergeable(self) -> None:
        """Tests that a Dependabot PR is not merged if it has conflicts."""
        files = [self.create_mock_file("some/random/file.txt")]
        mock_pr = self.create_mock_pr(
            1, "Bump dependency", "dependabot[bot]", files, []
        )
        mock_pr.mergeable = False

        self.bot.check_and_process_pr(mock_pr)

        mock_pr.merge.assert_not_called()
        mock_pr.create_issue_comment.assert_not_called()

    def test_check_ci_ignores_old_non_critical_pending_suites(self) -> None:
        """Tests that _check_ci_passed ignores pending non-critical suites older than 6 hours for any PR."""
        files = [self.create_mock_file("some/random/file.txt")]
        mock_pr = self.create_mock_pr(
            1, "Bump dependency", "dependabot[bot]", files, []
        )

        now = datetime.now(UTC)

        # 1. Critical suite (GitHub Actions) - pending (queued) - even if old (7h), it should block
        mock_critical_pending = MagicMock()
        mock_critical_pending.app.name = "GitHub Actions"
        mock_critical_pending.status = "queued"
        mock_critical_pending.conclusion = None
        mock_critical_pending.created_at = now - timedelta(hours=7)

        # 2. Allowed non-critical suite (GitHub Pages) - pending - old (7h > 6h) - should be ignored
        mock_non_critical_old_pending = MagicMock()
        mock_non_critical_old_pending.app.name = "GitHub Pages"
        mock_non_critical_old_pending.status = "queued"
        mock_non_critical_old_pending.conclusion = None
        mock_non_critical_old_pending.created_at = now - timedelta(hours=7)

        # 3. Allowed non-critical suite (Codecov) - pending - young (5h < 6h) - should NOT be ignored (blocks)
        mock_non_critical_young_pending = MagicMock()
        mock_non_critical_young_pending.app.name = "Codecov"
        mock_non_critical_young_pending.status = "queued"
        mock_non_critical_young_pending.conclusion = None
        mock_non_critical_young_pending.created_at = now - timedelta(hours=5)

        # 4. Unallowed app - pending - old (7h > 6h) - should NOT be ignored (blocks)
        mock_unallowed_old_pending = MagicMock()
        mock_unallowed_old_pending.app.name = "Unknown App"
        mock_unallowed_old_pending.status = "queued"
        mock_unallowed_old_pending.conclusion = None
        mock_unallowed_old_pending.created_at = now - timedelta(hours=7)

        # 5. Allowed non-critical suite (Testspace.com) - pending - old (7h > 6h) - should be ignored
        mock_testspace_old_pending = MagicMock()
        mock_testspace_old_pending.app.name = "Testspace.com"
        mock_testspace_old_pending.status = "queued"
        mock_testspace_old_pending.conclusion = None
        mock_testspace_old_pending.created_at = now - timedelta(hours=7)

        # 6. Allowed non-critical suite (SonarQubeCloud) - pending - old (7h > 6h) - should be ignored
        mock_sonarqube_old_pending = MagicMock()
        mock_sonarqube_old_pending.app.name = "SonarQubeCloud"
        mock_sonarqube_old_pending.status = "queued"
        mock_sonarqube_old_pending.conclusion = None
        mock_sonarqube_old_pending.created_at = now - timedelta(hours=7)

        # 7. Allowed non-critical suite (BuildJet) - pending - old (7h > 6h) - should be ignored
        mock_buildjet_old_pending = MagicMock()
        mock_buildjet_old_pending.app.name = "BuildJet"
        mock_buildjet_old_pending.status = "queued"
        mock_buildjet_old_pending.conclusion = None
        mock_buildjet_old_pending.created_at = now - timedelta(hours=7)

        # 8. Allowed non-critical suite (Mergify) - pending - old (7h > 6h) - should be ignored
        mock_mergify_old_pending = MagicMock()
        mock_mergify_old_pending.app.name = "Mergify"
        mock_mergify_old_pending.status = "queued"
        mock_mergify_old_pending.conclusion = None
        mock_mergify_old_pending.created_at = now - timedelta(hours=7)

        # 9. Allowed non-critical suite (coderabbitai) - pending - old (7h > 6h) - should be ignored
        mock_coderabbitai_old_pending = MagicMock()
        mock_coderabbitai_old_pending.app.name = "coderabbitai"
        mock_coderabbitai_old_pending.status = "queued"
        mock_coderabbitai_old_pending.conclusion = None
        mock_coderabbitai_old_pending.created_at = now - timedelta(hours=7)

        # Test Case A: Only old non-critical pending suites present (and some passing suites to meet min 10 checks)
        # Should MERGE (ignore the old pending non-critical suites)
        mock_success_suite = MagicMock()
        mock_success_suite.status = "completed"
        mock_success_suite.conclusion = "success"

        self.mock_commit.get_check_suites.return_value = [
            mock_non_critical_old_pending,
            mock_testspace_old_pending,
            mock_sonarqube_old_pending,
            mock_buildjet_old_pending,
            mock_mergify_old_pending,
            mock_coderabbitai_old_pending,
        ] + [mock_success_suite] * 4

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_called_once()
        mock_pr.reset_mock()

        # Test Case B: Young non-critical pending suite present
        # Should NOT merge (blocks)
        self.mock_commit.get_check_suites.return_value = [
            mock_non_critical_young_pending
        ] + [mock_success_suite] * 9
        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_not_called()
        mock_pr.reset_mock()

        # Test Case C: Old critical pending suite present
        # Should NOT merge (blocks)
        self.mock_commit.get_check_suites.return_value = [mock_critical_pending] + [
            mock_success_suite
        ] * 9
        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_not_called()
        mock_pr.reset_mock()

        # Test Case D: Same old pending suite but PR is non-Dependabot platform specific approved PR
        # Should MERGE (stale-suite ignore applies to all PRs)
        platform_files = [
            self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")
        ]
        mock_human_pr = self.create_mock_pr(
            2,
            "Platform changes",
            "doru91",
            platform_files,
            [self.create_mock_review("nxpdev", "APPROVED")],
        )
        self.mock_commit.get_check_suites.return_value = [
            mock_mergify_old_pending,
            mock_non_critical_old_pending,
        ] + [mock_success_suite] * 8
        self.bot.check_and_process_pr(mock_human_pr)
        mock_human_pr.merge.assert_called_once()
        mock_human_pr.reset_mock()

        # Test Case E: Old pending suite from unallowed app
        # Should NOT merge (blocks)
        self.mock_commit.get_check_suites.return_value = [
            mock_unallowed_old_pending
        ] + [mock_success_suite] * 9
        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_not_called()

    @patch("time.sleep", return_value=None)
    def test_mergeable_retry_success(self, mock_sleep: MagicMock) -> None:
        """Tests that mergeable property retries and succeeds if state becomes available."""
        mock_pr = MagicMock()
        mock_pr.number = 1
        mock_pr.mergeable = None
        mock_pr.state = "open"

        updated_pr = MagicMock()
        updated_pr.number = 1
        updated_pr.mergeable = True
        updated_pr.state = "open"
        self.mock_repo.get_pull.return_value = updated_pr

        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )

        self.assertTrue(context.mergeable)
        self.mock_repo.get_pull.assert_called_once_with(1)
        mock_sleep.assert_called_once_with(MERGEABLE_BACKOFF_FACTOR)

    @patch("time.sleep", return_value=None)
    def test_mergeable_retry_failure(self, mock_sleep: MagicMock) -> None:
        """Tests that mergeable property retries and returns None if state stays computing."""
        mock_pr = MagicMock()
        mock_pr.number = 1
        mock_pr.mergeable = None
        mock_pr.state = "open"
        self.mock_repo.get_pull.return_value = mock_pr

        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )

        from unittest.mock import call

        self.assertIsNone(context.mergeable)
        self.assertEqual(mock_sleep.call_count, MERGEABLE_RETRY_LIMIT)
        expected_calls = [call(MERGEABLE_BACKOFF_FACTOR * i) for i in range(1, MERGEABLE_RETRY_LIMIT + 1)]
        mock_sleep.assert_has_calls(expected_calls)
        self.assertEqual(self.mock_repo.get_pull.call_count, MERGEABLE_RETRY_LIMIT)

    @patch("time.sleep", return_value=None)
    def test_mergeable_no_retry_if_closed(self, mock_sleep: MagicMock) -> None:
        """Tests that mergeable property does not retry if the PR is closed."""
        mock_pr = MagicMock()
        mock_pr.number = 1
        mock_pr.mergeable = None
        mock_pr.state = "closed"

        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )

        self.assertIsNone(context.mergeable)
        mock_sleep.assert_not_called()
        self.mock_repo.get_pull.assert_not_called()

    def _make_actions_suite_and_run(
        self,
        *,
        suite_id: int,
        run_id: int,
        workflow_id: int,
        name: str,
        path: str,
        event: str = "pull_request",
        actor: str = "octocat",
        status: str = "completed",
        conclusion: str | None = "success",
        created_at: datetime | None = None,
        run_started_at: datetime | None = None,
        updated_at: datetime | None = None,
        latest_check_runs_count: int = 1,
        html_url: str | None = None,
    ) -> tuple[Any, Any]:
        """Creates a matched GitHub Actions CheckSuite and PyGithub 2.3-shaped WorkflowRun."""
        ts = created_at or datetime(2026, 12, 9, 10, 0, tzinfo=UTC)
        suite = SimpleNamespace(
            id=suite_id,
            app=SimpleNamespace(name="GitHub Actions"),
            status=status,
            conclusion=conclusion,
            created_at=ts,
            latest_check_runs_count=latest_check_runs_count,
        )
        run = SimpleNamespace(
            id=run_id,
            workflow_id=workflow_id,
            name=name,
            path=path,
            event=event,
            status=status,
            conclusion=conclusion,
            created_at=ts,
            run_started_at=run_started_at or ts,
            updated_at=updated_at or run_started_at or ts,
            html_url=html_url or f"https://github.com/dummy/repo/actions/runs/{run_id}",
            check_suite_url=f"https://api.github.com/repos/dummy/repo/check-suites/{suite_id}",
            raw_data={
                "actor": {"login": actor},
                "check_suite_id": suite_id,
            },
        )
        return suite, run

    def _make_passing_actions_pairs(
        self, count: int, start_id: int = 100
    ) -> tuple[list[Any], list[Any]]:
        suites = []
        runs = []
        for i in range(count):
            suite, run = self._make_actions_suite_and_run(
                suite_id=start_id + i,
                run_id=start_id + 1000 + i,
                workflow_id=start_id + 2000 + i,
                name=f"Build {i}",
                path=f".github/workflows/build_{i}.yaml",
            )
            suites.append(suite)
            runs.append(run)
        return suites, runs

    def test_check_ci_deduplicates_superseded_cancelled_and_failed_workflow_runs(
        self,
    ) -> None:
        """Superseded cancelled/failed runs for the same workflow do not block after a newer pass."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        base_suites, base_runs = self._make_passing_actions_pairs(8)
        t0 = datetime(2026, 12, 9, 10, 0, tzinfo=UTC)
        cancelled_suite, cancelled_run = self._make_actions_suite_and_run(
            suite_id=501,
            run_id=1501,
            workflow_id=9001,
            name="Check SME Label Reviewers",
            path=".github/workflows/check_label_reviewers.yaml",
            event="pull_request_review",
            actor="coderabbitai[bot]",
            conclusion="cancelled",
            created_at=t0,
        )
        passed_sme_suite, passed_sme_run = self._make_actions_suite_and_run(
            suite_id=502,
            run_id=1502,
            workflow_id=9001,
            name="Check SME Label Reviewers",
            path=".github/workflows/check_label_reviewers.yaml",
            event="pull_request_review",
            actor="coderabbitai[bot]",
            conclusion="success",
            created_at=t0 + timedelta(seconds=10),
        )
        failed_val_suite, failed_val_run = self._make_actions_suite_and_run(
            suite_id=503,
            run_id=1503,
            workflow_id=9002,
            name="PR validity",
            path=".github/workflows/pr-validation.yaml",
            event="pull_request",
            conclusion="failure",
            created_at=t0,
        )
        passed_val_suite, passed_val_run = self._make_actions_suite_and_run(
            suite_id=504,
            run_id=1504,
            workflow_id=9002,
            name="PR validity",
            path=".github/workflows/pr-validation.yaml",
            event="pull_request",
            conclusion="success",
            created_at=t0 + timedelta(minutes=2),
        )

        self.mock_commit.get_check_suites.return_value = base_suites + [
            cancelled_suite,
            passed_sme_suite,
            failed_val_suite,
            passed_val_suite,
        ]
        self.mock_repo.get_workflow_runs.return_value = base_runs + [
            cancelled_run,
            passed_sme_run,
            failed_val_run,
            passed_val_run,
        ]

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_called_once()

    def test_check_ci_prefers_later_run_started_at_over_created_at(self) -> None:
        """An older run approved and executed later supersedes a newer cancelled run."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        base_suites, base_runs = self._make_passing_actions_pairs(8)
        approved_old_suite, approved_old_run = self._make_actions_suite_and_run(
            suite_id=601,
            run_id=1601,
            workflow_id=9001,
            name="Check SME Label Reviewers",
            path=".github/workflows/check_label_reviewers.yaml",
            event="pull_request_review",
            actor="Copilot",
            conclusion="success",
            created_at=datetime(2026, 12, 8, 3, 1, tzinfo=UTC),
            run_started_at=datetime(2026, 12, 9, 9, 36, 36, tzinfo=UTC),
            updated_at=datetime(2026, 12, 9, 9, 37, 4, tzinfo=UTC),
        )
        cancelled_new_suite, cancelled_new_run = self._make_actions_suite_and_run(
            suite_id=602,
            run_id=1602,
            workflow_id=9001,
            name="Check SME Label Reviewers",
            path=".github/workflows/check_label_reviewers.yaml",
            event="pull_request_review",
            actor="doru91",
            conclusion="cancelled",
            created_at=datetime(2026, 12, 9, 9, 36, 27, tzinfo=UTC),
            run_started_at=datetime(2026, 12, 9, 9, 36, 27, tzinfo=UTC),
            updated_at=datetime(2026, 12, 9, 9, 36, 40, tzinfo=UTC),
        )

        self.mock_commit.get_check_suites.return_value = base_suites + [
            approved_old_suite,
            cancelled_new_suite,
        ]
        self.mock_repo.get_workflow_runs.return_value = base_runs + [
            approved_old_run,
            cancelled_new_run,
        ]

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_called_once()

    def test_check_ci_does_not_mask_different_events_for_same_workflow(self) -> None:
        """A passing push run must not mask a failing pull_request run of the same workflow."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        base_suites, base_runs = self._make_passing_actions_pairs(8)
        t0 = datetime(2026, 12, 9, 10, 0, tzinfo=UTC)
        pr_fail_suite, pr_fail_run = self._make_actions_suite_and_run(
            suite_id=701,
            run_id=1701,
            workflow_id=9100,
            name="Tests",
            path=".github/workflows/tests.yaml",
            event="pull_request",
            conclusion="failure",
            created_at=t0,
        )
        push_pass_suite, push_pass_run = self._make_actions_suite_and_run(
            suite_id=702,
            run_id=1702,
            workflow_id=9100,
            name="Tests",
            path=".github/workflows/tests.yaml",
            event="push",
            conclusion="success",
            created_at=t0 + timedelta(minutes=1),
        )

        self.mock_commit.get_check_suites.return_value = base_suites + [
            pr_fail_suite,
            push_pass_suite,
        ]
        self.mock_repo.get_workflow_runs.return_value = base_runs + [
            pr_fail_run,
            push_pass_run,
        ]

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_not_called()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("`Tests`: `failure`", comment_body)

    def test_check_ci_ignores_copilot_unexecuted_sme_runs(self) -> None:
        """Copilot action_required and 0-job expired failure runs on check_label_reviewers are ignored."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]

        for conclusion in ("action_required", "failure"):
            with self.subTest(conclusion=conclusion):
                mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)
                base_suites, base_runs = self._make_passing_actions_pairs(9)
                copilot_suite, copilot_run = self._make_actions_suite_and_run(
                    suite_id=801,
                    run_id=1801,
                    workflow_id=9001,
                    name="Check SME Label Reviewers",
                    path=".github/workflows/check_label_reviewers.yaml",
                    event="pull_request_review",
                    actor="Copilot",
                    conclusion=conclusion,
                    latest_check_runs_count=0,
                )
                self.mock_commit.get_check_suites.return_value = base_suites + [
                    copilot_suite
                ]
                self.mock_repo.get_workflow_runs.return_value = base_runs + [
                    copilot_run
                ]

                self.bot.check_and_process_pr(mock_pr)
                mock_pr.merge.assert_called_once()

    def test_check_ci_blocks_copilot_sme_failure_when_jobs_executed(self) -> None:
        """A Copilot SME workflow run that actually ran jobs and failed still blocks merge."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        base_suites, base_runs = self._make_passing_actions_pairs(9)
        copilot_suite, copilot_run = self._make_actions_suite_and_run(
            suite_id=811,
            run_id=1811,
            workflow_id=9001,
            name="Check SME Label Reviewers",
            path=".github/workflows/check_label_reviewers.yaml",
            event="pull_request_review",
            actor="Copilot",
            conclusion="failure",
            latest_check_runs_count=1,
        )
        self.mock_commit.get_check_suites.return_value = base_suites + [copilot_suite]
        self.mock_repo.get_workflow_runs.return_value = base_runs + [copilot_run]

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_not_called()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("`Check SME Label Reviewers`: `failure`", comment_body)

    def test_check_ci_copilot_action_required_does_not_mask_prior_sme_failure(
        self,
    ) -> None:
        """A newer ignored Copilot action_required run cannot hide an earlier real SME failure."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        base_suites, base_runs = self._make_passing_actions_pairs(8)
        t0 = datetime(2026, 12, 9, 10, 0, tzinfo=UTC)
        human_fail_suite, human_fail_run = self._make_actions_suite_and_run(
            suite_id=821,
            run_id=1821,
            workflow_id=9001,
            name="Check SME Label Reviewers",
            path=".github/workflows/check_label_reviewers.yaml",
            event="pull_request_review",
            actor="doru91",
            conclusion="failure",
            created_at=t0,
            latest_check_runs_count=1,
        )
        copilot_suite, copilot_run = self._make_actions_suite_and_run(
            suite_id=822,
            run_id=1822,
            workflow_id=9001,
            name="Check SME Label Reviewers",
            path=".github/workflows/check_label_reviewers.yaml",
            event="pull_request_review",
            actor="Copilot",
            conclusion="action_required",
            created_at=t0 + timedelta(minutes=5),
            latest_check_runs_count=0,
        )
        self.mock_commit.get_check_suites.return_value = base_suites + [
            human_fail_suite,
            copilot_suite,
        ]
        self.mock_repo.get_workflow_runs.return_value = base_runs + [
            human_fail_run,
            copilot_run,
        ]

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_not_called()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("`Check SME Label Reviewers`: `failure`", comment_body)

    def test_check_ci_blocks_action_required_on_other_workflows(self) -> None:
        """action_required on regular CI workflows (e.g. unapproved first-time PR) blocks merge."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        base_suites, base_runs = self._make_passing_actions_pairs(9)
        tests_suite, tests_run = self._make_actions_suite_and_run(
            suite_id=831,
            run_id=1831,
            workflow_id=9200,
            name="Tests",
            path=".github/workflows/tests.yaml",
            event="pull_request",
            actor="first-time-contributor",
            conclusion="action_required",
            latest_check_runs_count=0,
        )
        self.mock_commit.get_check_suites.return_value = base_suites + [tests_suite]
        self.mock_repo.get_workflow_runs.return_value = base_runs + [tests_run]

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_not_called()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("`Tests`: `action_required`", comment_body)

    def test_check_ci_blocks_when_latest_workflow_run_is_cancelled(self) -> None:
        """A workflow whose latest run is cancelled (with no newer replacement) blocks merge."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        base_suites, base_runs = self._make_passing_actions_pairs(8)
        t0 = datetime(2026, 12, 9, 10, 0, tzinfo=UTC)
        pass_suite, pass_run = self._make_actions_suite_and_run(
            suite_id=841,
            run_id=1841,
            workflow_id=9300,
            name="Builds",
            path=".github/workflows/build.yaml",
            conclusion="success",
            created_at=t0,
        )
        cancel_suite, cancel_run = self._make_actions_suite_and_run(
            suite_id=842,
            run_id=1842,
            workflow_id=9300,
            name="Builds",
            path=".github/workflows/build.yaml",
            conclusion="cancelled",
            created_at=t0 + timedelta(minutes=5),
        )
        self.mock_commit.get_check_suites.return_value = base_suites + [
            pass_suite,
            cancel_suite,
        ]
        self.mock_repo.get_workflow_runs.return_value = base_runs + [
            pass_run,
            cancel_run,
        ]

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_not_called()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("`Builds`: `cancelled`", comment_body)

    def test_check_ci_surfaces_failure_names_links_and_truncation(self) -> None:
        """Eligibility comment lists failing statuses, workflows, suites, links, and truncates overflow."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        status_cla = SimpleNamespace(
            context="license/cla",
            state="pending",
            description="Waiting for CLA",
            target_url="https://cla.example/pr/1",
        )
        self.mock_commit.get_combined_status.return_value.statuses = [status_cla]

        suites = []
        runs = []
        for i in range(MAX_DISPLAYED_CI_FAILURES + 2):
            suite, run = self._make_actions_suite_and_run(
                suite_id=900 + i,
                run_id=1900 + i,
                workflow_id=9900 + i,
                name=f"Workflow {i:02d}",
                path=f".github/workflows/wf_{i:02d}.yaml",
                status="completed",
                conclusion="failure",
                html_url=f"https://github.com/dummy/repo/actions/runs/{1900 + i}",
            )
            suites.append(suite)
            runs.append(run)

        other_suite = SimpleNamespace(
            id=999,
            app=SimpleNamespace(name="Custom CI"),
            status="queued",
            conclusion=None,
            created_at=datetime.now(UTC) - timedelta(hours=1),
            latest_check_runs_count=0,
        )
        suites.append(other_suite)

        self.mock_commit.get_check_suites.return_value = suites
        self.mock_repo.get_workflow_runs.return_value = runs

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_not_called()
        comment_body = mock_pr.create_issue_comment.call_args[0][0]
        self.assertIn("- ❌ CI checks are pending or failed:", comment_body)
        self.assertIn(
            "`Custom CI (suite 999)`: `queued`",
            comment_body,
        )
        self.assertIn(
            "`license/cla`: `pending` ([Link](https://cla.example/pr/1))",
            comment_body,
        )
        self.assertIn(
            "`Workflow 00`: `failure` ([Link](https://github.com/dummy/repo/actions/runs/1900))",
            comment_body,
        )
        # 1 status + 1 custom suite + (MAX_DISPLAYED_CI_FAILURES + 2) workflows = MAX_DISPLAYED_CI_FAILURES + 4 total
        self.assertIn("... and 4 more.", comment_body)

    def test_check_ci_does_not_access_raw_data_property_on_workflow_runs(self) -> None:
        """Avoids PyGithub's WorkflowRun.raw_data property, which triggers one GET per run."""
        files = [self.create_mock_file("src/platform/nxp/SystemTimeSupport.cpp")]
        reviews = [self.create_mock_review("doru91", "APPROVED")]
        mock_pr = self.create_mock_pr(1, "Test PR", "author", files, reviews)

        class NoLazyFetchRun:
            def __init__(self, template: Any) -> None:
                for attr in (
                    "id",
                    "workflow_id",
                    "name",
                    "path",
                    "event",
                    "status",
                    "conclusion",
                    "created_at",
                    "run_started_at",
                    "updated_at",
                    "html_url",
                    "check_suite_url",
                ):
                    setattr(self, attr, getattr(template, attr))
                self._rawData = template.raw_data

            @property
            def raw_data(self) -> dict[str, Any]:
                raise AssertionError("WorkflowRun.raw_data triggers a lazy REST fetch")

        base_suites, base_runs = self._make_passing_actions_pairs(9)
        copilot_suite, copilot_run = self._make_actions_suite_and_run(
            suite_id=851,
            run_id=1851,
            workflow_id=9001,
            name="Check SME Label Reviewers",
            path=".github/workflows/check_label_reviewers.yaml",
            event="pull_request_review",
            actor="Copilot",
            conclusion="action_required",
            latest_check_runs_count=0,
        )
        self.mock_commit.get_check_suites.return_value = base_suites + [copilot_suite]
        self.mock_repo.get_workflow_runs.return_value = [
            NoLazyFetchRun(r) for r in base_runs + [copilot_run]
        ]

        self.bot.check_and_process_pr(mock_pr)
        mock_pr.merge.assert_called_once()

    def test_check_ci_fetches_workflow_runs_before_check_suites_and_logs_urls(
        self,
    ) -> None:
        """Fetches workflow runs before check suites and includes failure URLs in check_ci message."""
        call_order: list[str] = []
        base_suites, base_runs = self._make_passing_actions_pairs(9)
        fail_suite, fail_run = self._make_actions_suite_and_run(
            suite_id=861,
            run_id=1861,
            workflow_id=9400,
            name="Tests",
            path=".github/workflows/tests.yaml",
            conclusion="failure",
            html_url="https://github.com/dummy/repo/actions/runs/1861",
        )
        other_suite = SimpleNamespace(
            id=862,
            app=SimpleNamespace(name="Custom CI"),
            status="completed",
            conclusion="failure",
            created_at=datetime(2026, 12, 9, 10, 0, tzinfo=UTC),
            latest_check_runs_count=1,
        )

        def get_runs(**kwargs: Any) -> list[Any]:
            call_order.append("workflow_runs")
            return base_runs + [fail_run]

        def get_suites() -> list[Any]:
            call_order.append("check_suites")
            return base_suites + [fail_suite, other_suite]

        self.mock_repo.get_workflow_runs.side_effect = get_runs
        self.mock_commit.get_check_suites.side_effect = get_suites

        mock_pr = self.create_mock_pr(1, "Test PR", "author", [], [])
        context = PRContext(
            self.mock_github_instance,
            "dummy_token",
            self.mock_repo,
            mock_pr,
            self.bot.groups,
            False,
            set(),
        )
        result = check_ci(context)

        self.assertEqual(call_order, ["workflow_runs", "check_suites"])
        self.assertFalse(result.passed)
        self.assertIn("Custom CI (suite 862) (failure)", result.message)
        self.assertIn(
            "Tests (failure: https://github.com/dummy/repo/actions/runs/1861)",
            result.message,
        )


if __name__ == "__main__":
    unittest.main()
