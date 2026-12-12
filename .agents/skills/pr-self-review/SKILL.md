---
name: pr-self-review
description:
    Pre-PR self-review checklist for ConnectedHomeIP changes to curb
    over-engineering, oversized diffs, comment bloat, change-detector tests, and
    weak PR descriptions before requesting human review.
---

# Pre-PR Self-Review

Run this pass on your own net diff before opening a GitHub pull request or
presenting completed work for review. Inspect full modified files, not isolated
diff hunks.

## 1. Scope and Split Gate

Check the whole diff before line-level edits:

-   **Single cohesive change**: Confirm the diff addresses one bug, feature, or
    refactor. Remove unrelated cleanups, formatting churn, and drive-by edits.
-   **Split large work**: If the change spans independent layers (for example,
    core plumbing, cluster changes, and example app wiring), split it into
    independently buildable PRs following
    `docs/contributing/pull_request_guidelines.md` (and domain workflows such as
    `code-driven-cluster-migration` or `device-type-development`).

## 2. Minimalism and Over-Engineering Check

Trim complexity added by this diff:

-   **Cut speculative additions**: Remove unused flags, configuration knobs,
    environment variables, wrapper layers, and dead code added "for future use".
-   **Collapse split state**: Replace redundant fields or sibling booleans that
    allow contradictory combinations with a single state enum or source of
    truth.
-   **Validate at boundaries only**: Keep input checks at external boundaries
    (wire/TLV, CLI arguments, files, subprocess output). Remove defensive checks
    and fallback chains between internal callers for invariants guaranteed by
    construction or API contracts.
-   **Reuse SDK code**: Replace custom re-implementations with existing SDK
    types and functions (`Span`, `StringBuilder`, `ScopedBuffer`, `ObjectPool`,
    and `matter.testing` utilities).
-   **Matter embedded rules**: In common core SDK and cluster C++ that may run
    on constrained embedded devices, avoid adding auto-resizing STL containers
    (such as `std::vector`, `std::string`, or `std::map`); they remain fine in
    controllers, non-constrained device classes like TVs, and platform-specific
    code when justified. Confirm there are no `emberAf*` symbols outside
    `CodegenIntegration` (or legacy `codegen/` files) in code-driven clusters,
    no `TEMPORARY_RETURN_IGNORED` in new code, and no newly added files missing
    from `BUILD.gn` or CMake lists.

## 3. Comments and Readability Audit

Audit every added or edited comment against `AGENTS.md` ("Comments and Technical
Writing"):

-   Delete comments that restate the next line, label obvious guards, narrate
    diff history ("moved X before Y", "previously..."), or argue against
    rejected alternatives not in the code.
-   Replace metaphors, hollow verbs, hype, and passive legalese with plain
    literal English.
-   Remove comments that rely on another function's internal implementation;
    make the guarantee part of the API contract or simplify the code instead.
-   If an inline implementation comment exceeds 1-3 lines, simplify the code
    first.

## 4. Test Value and Falsifiability Audit

Verify that added tests catch real defects rather than inflating the diff:

-   **Drop change-detector tests**: Cut or replace mock-mirroring tests that
    assert exact internal call arguments, CLI flag order, or private wiring on
    thin scripts or wrappers. Test observable behavior, invariants, and
    malformed or boundary inputs instead.
-   **Falsify bug-fix tests**: When fixing a bug, confirm each new regression
    test fails if the production fix is reverted.
-   **No sleep synchronization**: Replace `sleep` or arbitrary timeouts added to
    make async tests pass with an explicit wait or subscription signal.

## 5. Cold Title and PR Description Check

Read the PR title and description without looking at the diff, checking against
`.agents/skills/github-pr-description-writer/SKILL.md`:

-   The title names the concrete change and scope (not "Fix bug" or a bare issue
    number).
-   `### Summary` states a real _why_ (spec/test-plan link, caller/consumer
    need, failure mode, or follow-up dependency), not "we lacked X so added X".
-   Problem/Solution framing is used for bug fixes only; features, spec updates,
    and refactors are stated directly.
-   There is no file-by-file "Summary of Changes" list, expression-to-English
    recitation, or review-iteration history.
-   `### Testing` matches `.github/PULL_REQUEST_TEMPLATE.md` (`###` heading) and
    accurately describes what ran.
-   Every claim in the description matches the final net diff.
