#
# Copyright (c) 2022 Project CHIP Authors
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
"""Utility wrapper for GitHub operations."""

import itertools
import logging
import os
import subprocess
import time
from collections.abc import Callable, Iterable, Mapping

import dateutil  # type: ignore
import dateutil.parser  # type: ignore
import ghapi.all  # type: ignore
from memdf import Config, ConfigDescription

log = logging.getLogger(__name__)

QUERY_ATTEMPTS = 3
QUERY_RETRY_SECONDS = 2
MAX_CONSECUTIVE_FAILED_PAGES = 3

# Workflows that upload size artifacts have paths starting with this.
SIZE_WORKFLOW_PREFIX = '.github/workflows/examples-'


def postprocess_config(config: Config, _key: str, _info: Mapping) -> None:
    """Postprocess --github-repository."""
    if config['github.repository']:
        owner, repo = config.get('github.repository').split('/', 1)
        config.put('github.owner', owner)
        config.put('github.repo', repo)
        if not config['github.token']:
            config['github.token'] = os.environ.get('GITHUB_TOKEN')
            if not config['github.token']:
                log.error("Missing --github-token")


CONFIG: ConfigDescription = {
    Config.group_def('github'): {
        'title': 'github options',
    },
    'github.token': {
        'help': 'Github API token, or "SKIP" to suppress connecting to github',
        'metavar': 'TOKEN',
        'default': '',
        'argparse': {
            'alias': ['--github-api-token', '--token'],
        },
    },
    'github.repository': {
        'help': 'Github repostiory',
        'metavar': 'OWNER/REPO',
        'default': '',
        'argparse': {
            'alias': ['--repo'],
        },
        'postprocess': postprocess_config,
    },
    'github.dryrun-comment': {
        'help': "Don't actually post comments",
        'default': False,
    },
    'github.keep': {
        'help': "Don't remove PR artifacts",
        'default': False,
        'argparse': {
            'alias': ['--keep'],
        },
    },
    'github.limit-artifact-pages': {
        'help': 'Examine no more than COUNT pages of artifacts',
        'metavar': 'COUNT',
        'default': 0,
        'argparse': {
            'type': int,
        },
    },
}


def _sync_paged(*args, **kwargs):
    """Synchronous pagination helper compatible with ghapi v1 and v2+."""
    paged_fn = getattr(ghapi.all, 'sync_paged', getattr(ghapi.all, 'paged'))
    return paged_fn(*args, **kwargs)


class Gh:
    """Utility wrapper for GitHub operations."""

    def __init__(self, config: Config):
        self.config = config
        self.ghapi: ghapi.all.GhApi | None = None
        self.deleted_artifacts: set[int] = set()

        owner = config['github.owner']
        repo = config['github.repo']
        token = config['github.token']
        if owner and repo and token and token != 'SKIP':
            self.ghapi = ghapi.all.GhApi(owner=owner, repo=repo, token=token, sync=True)

    def __bool__(self):
        return self.ghapi is not None

    def _query(self, operation: Callable, *args, **kwargs):
        """Return the response to a GitHub query, or None if it fails.

        GitHub intermittently answers artifact queries with HTTP 500 for
        repositories that have many artifacts, so server errors are retried.
        """
        for attempt in range(1, QUERY_ATTEMPTS + 1):
            try:
                return operation(*args, **kwargs)
            except Exception as e:
                log.warning("GitHub query %r %r failed (attempt %d of %d): %r",
                            args, kwargs, attempt, QUERY_ATTEMPTS, e)
                # ghapi v2+ sets status_code; v1 raises HTTPError, which has code.
                status = getattr(e, 'status_code', None) or getattr(e, 'code', None)
                if isinstance(status, int) and status < 500:
                    break
                if attempt < QUERY_ATTEMPTS:
                    time.sleep(QUERY_RETRY_SECONDS)
        return None

    def get_comments_for_pr(self, pr: int):
        """Iterate PR comments."""
        assert self.ghapi
        try:
            return itertools.chain.from_iterable(
                _sync_paged(self.ghapi.issues.list_comments, pr))
        except Exception as e:
            log.exception("Failed to get comments for PR #%d: %r", pr, e)
            return []

    def get_commits_for_pr(self, pr: int):
        """Iterate PR commits."""
        assert self.ghapi
        try:
            return itertools.chain.from_iterable(
                _sync_paged(self.ghapi.pulls.list_commits, pr))
        except Exception as e:
            log.exception("Failed to get commits for PR #%d: %r", pr, e)
            return []

    def get_artifacts(self, page_limit: int = -1, per_page: int = -1):
        """Iterate artifact descriptions."""
        if page_limit < 0:
            page_limit = self.config['github.limit-artifact-pages']
        if per_page < 0:
            per_page = self.config['github.artifacts-per-page'] or 100

        assert self.ghapi
        failed_pages = 0
        for page in itertools.count(1):
            response = self._query(self.ghapi.actions.list_artifacts_for_repo,
                                   per_page=per_page, page=page)
            if response:
                if not response.artifacts:
                    break
                failed_pages = 0
                yield from response.artifacts
                log.debug("ASP: artifact page %d of %d", page, page_limit)
            else:
                failed_pages += 1
                if failed_pages >= MAX_CONSECUTIVE_FAILED_PAGES:
                    log.error("Artifact listing stopped at page %d", page)
                    break
            if page_limit and page >= page_limit:
                break

    def get_size_artifacts(self,
                           page_limit: int = -1,
                           per_page: int = -1,
                           label: str = ''):
        """Iterate size artifact descriptions."""
        yield from self._select_size_artifacts(
            self.get_artifacts(page_limit, per_page), label)

    def get_size_artifacts_for_push(self, commit: str):
        """Iterate descriptions of size artifacts built from a pushed commit."""
        assert self.ghapi
        response = self._query(self.ghapi.actions.list_workflow_runs_for_repo,
                               head_sha=commit, event='push', per_page=100)
        for run in response.workflow_runs if response else []:
            if run.path.startswith(SIZE_WORKFLOW_PREFIX):
                listing = self._query(self.ghapi.actions.list_workflow_run_artifacts,
                                      run.id, per_page=100)
                if listing:
                    yield from self._select_size_artifacts(listing.artifacts)

    @staticmethod
    def _select_size_artifacts(artifacts: Iterable, label: str = ''):
        """Iterate the size artifacts among the given artifact descriptions."""
        for a in artifacts:
            # Size artifacts have names of the form:
            #   Size,{group},{pr},{commit_hash},{parent_hash}[,{event}]
            # This information is added to the attribute record from GitHub.
            if a.name.startswith('Size,') and a.name.count(',') >= 4:
                _, group, pr, commit, parent, *etc = a.name.split(',')
                if label and group != label:
                    continue
                a.group = group
                a.commit = commit
                a.parent = parent
                a.pr = pr
                a.created_at = dateutil.parser.isoparse(a.created_at)
                # Old artifact names don't include the event.
                if etc:
                    event = etc[0]
                else:
                    event = 'push' if pr == '0' else 'pull_request'
                a.event = event
                yield a

    def download_artifact(self, artifact_id: int):
        """Download a GitHub artifact, returning a binary zip object."""
        log.debug("Downloading artifact %d", artifact_id)
        try:
            assert self.ghapi

            # It seems like github artifact download is at least partially broken
            # (see https://github.com/project-chip/connectedhomeip/issues/32656)
            #
            # This makes `self.ghapi.actions.download_artifact` not work
            #
            # Oddly enough downloading via CURL seems ok
            owner = self.config['github.owner']
            repo = self.config['github.repo']
            token = self.config['github.token']

            download_url = f"https://api.github.com/repos/{owner}/{repo}/actions/artifacts/{artifact_id}/zip"

            # Follow https://docs.github.com/en/rest/actions/artifacts?apiVersion=2022-11-28#download-an-artifact
            return subprocess.check_output(
                [
                    'curl',
                    '-L',
                    '-H', 'Accept: application/vnd.github+json',
                    '-H', f'Authorization: Bearer {token}',
                    '-H', 'X-GitHub-Api-Version: 2022-11-28',
                    '--output', '-',
                    download_url
                ]
            )
        except Exception as e:
            log.exception("Failed to download artifact %d: %r", artifact_id, e)
        return None

    def delete_artifact(self, artifact_id: int) -> bool:
        """Delete a GitHub artifact."""
        if not artifact_id or artifact_id in self.deleted_artifacts:
            return True
        self.deleted_artifacts.add(artifact_id)

        if self.config['github.keep']:
            log.info("Suppressed deleting artifact %d", artifact_id)
            return False

        try:
            assert self.ghapi
            log.info("Deleting artifact %d", artifact_id)
            self.ghapi.actions.delete_artifact(artifact_id)
            return True
        except Exception as e:
            # During manual testing we sometimes lose the race against CI.
            log.exception("Failed to delete artifact %d: %r", artifact_id, e)
        return False

    def delete_artifacts(self, artifacts: Iterable[int]):
        for artifact_id in artifacts:
            self.delete_artifact(artifact_id)

    def create_comment(self, issue_id: int, text: str) -> bool:
        """Create a GitHub comment."""
        if self.config['github.dryrun-comment']:
            log.info("Suppressed creating comment on issue #%d", issue_id)
            log.debug(text)
            return False

        assert self.ghapi
        log.info("Creating comment on issue #%d", issue_id)
        try:
            self.ghapi.issues.create_comment(issue_id, text)
            return True
        except Exception as e:
            log.exception("Failed to created comment on issue #%d: %r", issue_id, e)
        return False

    def update_comment(self, comment_id: int, text: str) -> bool:
        """Update a GitHub comment."""
        if self.config['github.dryrun-comment']:
            log.info("Suppressed updating comment #%d", comment_id)
            log.debug(text)
            return False

        log.info("Updating comment #%d", comment_id)
        try:
            assert self.ghapi
            self.ghapi.issues.update_comment(comment_id, text)
            return True
        except Exception as e:
            log.exception("Failed to update comment %d: %r", comment_id, e)
        return False
