---
name: github-pr-description-writer
description:
    Guidelines for writing clear, concise, human-readable GitHub Pull Request
    descriptions for ConnectedHomeIP.
---

# Writing GitHub Pull Request Descriptions

This skill defines how to write GitHub pull request descriptions for the
ConnectedHomeIP repository. Write for two readers: a reviewer who has the diff
open, and an engineer reading `git log` later with no background context.

## Core Rules

### Plain Technical Writing

Follow the writing rules in `AGENTS.md`:

-   Write short, active-voice sentences with concrete subjects and direct verbs.
-   Use plain technical words. Avoid metaphors, marketing hype, emojis, and
    self-praise ("robust", "seamless", "zero overhead", "highly efficient").
-   Drop filler openers ("This PR introduces...", "In this change..."), hollow
    verbs ("utilize", "facilitate", "streamline", "leverage"), and passive
    legalese ("keyed by").
-   Use inline backticks sparingly for the few key symbols, paths, or flags a
    reader scans for. Describe behavior in plain component roles rather than
    dumping code identifiers.

### Real "Why", Not Tautologies

State what drives the change:

-   A Matter specification or test-plan requirement (link the spec/test-plan PR
    or section).
-   A concrete caller, platform, or user need (name who or what consumes the
    result).
-   A failure mode or root cause (for bug fixes).
-   A dependency for follow-up work (for foundational or split PRs).

"We do not have X, so this PR adds X" is not a why. Skip the motivation only
when the change is genuinely self-evident (for example, fixing a typo).

### No Forced Problem/Solution Framing

-   Use Problem/Solution structure only for bug fixes, where the failure mode
    and root cause are the point.
-   For new features, spec updates, tooling, and refactors, state directly what
    is added or changed and why. A missing feature or attribute is not a
    "Problem".

### High-Level and Net Diff Only

-   **Do not recite the diff**: Describe intent, behavior changes, and
    architectural tradeoffs. Do not include "Summary of Changes" or "What
    Changed" sections that list edited files, classes, or mechanical edits, and
    do not translate code expressions or conditionals into prose. Reviewers read
    the diff for file-level details.
-   **Net diff only**: Describe the final state relative to the base branch,
    never how you got there. Omit review-iteration history ("addressed review
    comments", "renamed X after feedback", "initially tried Y").
-   **Say nothing if nothing to say**: Omit optional sections (such as
    `### Related issues` or caveats) instead of writing "None" or "N/A".
    _Exception_: `### Testing` is required by CI (`pr-validation.yaml`); for
    trivial doc-only changes, state what was checked or write `N/A` with a
    one-line justification.
-   **Keep in sync**: Update the PR description when the net diff materially
    changes (scope, approach, flags, or tests). Do not update it for merges with
    master, rebases, formatting-only edits, or commit wording tweaks.

## Structure

Match `.github/PULL_REQUEST_TEMPLATE.md` (`###` headings, not `####`):

```markdown
### Summary

<What changed and why, in 1-2 short paragraphs or focused bullets.>

### Related issues

<Optional: omit this section if no issues apply.>

### Testing

<Required by CI: how the change was verified.>
```

### `### Summary`

-   Open with 1-2 direct sentences stating what the PR does and why.
-   **Bug fixes**: Explain the root cause, the observed failure, and why this
    approach fixes it. For complex bugs, `#### Problem` and `#### Solution`
    subheadings are fine; for simple bugs, one or two plain paragraphs are
    clearer.
-   **Features, spec updates, and refactors**: State the added or changed
    behavior, link the driving spec PR, test plan, issue, or design doc, and
    name the consumer or follow-up work that uses it.
-   **Extra context (only when applicable)**:
    -   Series position for stacked or split PRs (for example, "PR 1 of 3: adds
        the base device type; simulated implementation follows").
    -   RAM or Flash impact when changing core or common code (see
        `scripts/tools/ELF_SIZE_TOOLING.md` and the `binary-size-comparison`
        skill).
    -   Real limitations, tradeoffs, or platform caveats. Never add a caveat
        that merely repeats a sentence from the summary.
    -   A compact ASCII diagram or small table when a state machine, sequence,
        or timing interaction is hard to follow in prose.

### `### Related issues`

-   Omit this section when there is no related issue.
-   Use `Fixes #12345` to auto-close on merge, or `#12345` to reference without
    closing.
-   Still give the context in `### Summary` so reviewers do not have to click
    through to another issue.

### `### Testing`

-   **Automated unit tests**: State briefly which unit tests were added or
    updated and what behavior or failure paths they cover.
-   **Automated integration tests (Python/YAML)**: Name the test scripts (for
    example, `TC_S_2_3.py`) and note why unit tests were not sufficient if
    applicable.
-   **Manual testing**: Provide exact commands, setup, observed results, and why
    automated testing was not possible.
-   **Trivial changes**: State briefly what was checked (for example, "Verified
    updated links resolve and `pre-commit` passes") or `N/A` with a one-line
    reason.

## Anti-Patterns

| Anti-pattern          | Bad                                                                              | Better                                                                                     |
| --------------------- | -------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------ |
| Forced framing        | `Problem: Cluster X lacks attribute Y. Solution: Add attribute Y.`               | `Add attribute Y to Cluster X to match Matter spec PR #1234.`                              |
| Circular why          | `We had no FooParser, so this PR adds FooParser.`                                | `Extract Foo TLV decoding so the server cluster and Python test harness share one parser.` |
| Diff recitation       | `Changes: Edited A.h, added helper in A.cpp, updated BUILD.gn, added 5 tests.`   | `Validate SRV target host name length before copying into the fixed host buffer.`          |
| Expression recitation | `Check if len > kMaxLen and return CHIP_ERROR_BUFFER_TOO_SMALL before CopySpan.` | `Reject SRV records whose target host name exceeds the DNS label limit.`                   |
| Review history        | `Renamed callback and split loop per review comments.`                           | _(omit; describe the final state)_                                                         |
| Hype and filler       | `This PR introduces a robust, seamless, zero-overhead polling mechanism.`        | `Add polling to the YAML attribute waiter so tests stop relying on fixed sleeps.`          |
| Redundant caveats     | Summary: `Drops over-long records and logs a warning.` Caveat: `Drops records.`  | _(omit the caveat)_                                                                        |

## Examples

### Example 1: Bug Fix

```markdown
### Summary

Cancel the transition timer when `WindowCoveringDevice` unregisters so a pending
timer callback cannot fire against a destroyed device instance.

During dynamic endpoint teardown, `Unregister()` removes the clusters without
stopping the active simulation timer. When the timer later expires on the Matter
event loop, the callback dereferences the unregistered device state.

Stop the timer at the start of `Unregister()` before removing clusters.

### Related issues

Fixes #72327

### Testing

-   Added a unit test in `TestWindowCovering.cpp` that starts a movement
    transition, calls `Unregister()`, advances the mock clock past the timer
    interval, and confirms no callback runs.
```

### Example 2: Feature or Spec Addition (No Problem/Solution Framing)

```markdown
### Summary

Add `WaitForAttributeValue` to the YAML test runner so certification and
integration tests can poll an attribute until it reaches an expected value
within a timeout instead of sleeping for a fixed delay.

Fixed sleeps make CI runs flaky on slow runners and slow down fast local runs.
The command is wired across the Python-based runners (`chip-tool`,
`darwin-framework-tool`, and REPL), supports a configurable CI timeout margin,
and reports the recent polling history when a wait times out.

Caveat: the command polls on a 100 ms interval rather than subscribing.

### Testing

-   Added `src/app/tests/suites/Test_WaitForAttributeValue.yaml` covering match
    and timeout paths and registered it in `ciTests.json`.
-   Migrated Step 5b of `Test_TC_S_2_3.yaml` to `WaitForAttributeValue` and ran
    it against `all-clusters-app`.
```

### Example 3: Small Focused Change

```markdown
### Summary

Add support for the optional `PowerSource` `EndpointList` attribute in
`PowerSourceCluster` to match Matter 1.5 spec PR #10421, required by
multi-endpoint battery devices in `all-devices-app`.

### Testing

-   Added unit tests in `TestPowerSourceCluster.cpp` covering reads with and
    without the attribute enabled.
```
