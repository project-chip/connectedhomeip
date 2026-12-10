# Guidelines for writing pull requests

## Short-form checklist

Within the matter SDK, we are prioritizing long term code maintainability and
ease of reviews of PRs. To create an easy to review pull request, ensure the
following items are met (and see below for details)

-   [ ] Descriptive/clear title
-   [ ] Pull request size
    -   Change focuses on a single aspect/bug/feature
    -   Strongly prefer small PRs (even if several of them are needed to achieve
        final goal)
    -   Avoid speculative abstractions, extra flags, and unrelated cleanups
-   [ ] Change is well tested
    -   testing is described in `### Testing` section in the pull request
        summary (please include instructions and commands to test your PR)
    -   Strongly prefer automated tests to manual tests
-   [ ] Good Pull request summary/description
    -   Explains why (spec/test-plan link, caller need, or root cause) rather
        than listing per-file changes
    -   Uses Problem/Solution framing for bug fixes only; describes features and
        refactors directly
    -   Summary contains flash/ram overhead if changing core/common parts
-   [ ] CI should pass (i.e. green or yellow/waiting for review)
-   [ ] Avoid force-pushes and squashing commits. By keeping your PR commit
        history you make it easier for reviewers to see the diff between
        versions and confirm the requested changes have been addressed. -
        `merge with master` is fine, however it is _NOT_ a requirement for PR
        merging. Only do this when needed (e.g. to fix a conflict) and not too
        frequently as it triggers a 2+ hour CI run every time.
-   [ ] Consistent style
    -   The overall rule is "make the code feel consistent" (i.e. when changing
        files keep existing rules consistent)
    -   can use the [style guilde](../style/CODING_STYLE_GUIDE.md) for reference
        (note that
        [keep style constistent rule](https://en.wikipedia.org/wiki/When_in_Rome,_do_as_the_Romans_do)
        is the first rule in this guide)

## Details and background on requirements

### Title formatting

Describe the change as a one-line in some descriptive manner. Add sufficient
context for a reader to understand what is improved. If platform-specific
consider adding the platform as a prefix, like `[Android]` or any other tags
that may be useful for quick filtering like `[TC-ABC-1.2]` to tag test changes.

Examples of descriptive titles:

-   `[Silabs] Fix compile of SiWx917 if LED and BUTTON are disabled`
-   `[Telink] Update build Dockerfile with new Zephyr SHA: c05c4.....`
-   `General Commissioning Cluster: use AttributeAccessInterface/CommandHandlerInterface for processing`
-   `Scenes Management/CopyScene: set access as manage instead of default to match the spec`
-   `Fix build errors due to ChipDeviceEvent default constructor not being available`
-   `Fix crash during DNSSD processing due to malformed packet`
-   `[NRF] Fix crash due to stack overflow during logging for PW-RPC builds`
-   `[TC-ABC-2.3] added new python test case based on test plan`
-   `[TC-ABC] migrate tests from yaml to python`

Examples of titles that are vague (not clear what the change is, one would need
to open the pull request for details or open additional issue in GitHub)

-   `Work on issue 1234`
-   `Fix android JniTypeWrappers`
-   `Fix segfault in BLE`
-   `Fix TC-ABC-1.2`
-   `Update Readme`

### Pull request size

Smaller patches are easier to review and force maintainability by enforcing
decoupling (i.e. they require code to be sufficiently separate for small changes
to be possible to begin with). The downside is that a full CI run is required
before merging (typically 2+ hours for a full run). At this time we prioritize
reviewer time and prefer small patches.

Patch size generally considers "updated" code, however we do not consider test
file changes (it is common for test files to be larger than the implementation)
nor generated files (generally files in `zzz_generated`, `*.matter` files or
files under a `/generated/` folder like for darwin/kotlin/java/python). Even so,
keep test diffs focused on real behavior and edge cases rather than padding PRs
with large mock-mirroring suites that test internal wiring.

Change things that are related (e.g. code and documentation and tests), however
do not combine unrelated changes (like unrelated documentation typo fixes,
fixing multiple issues in one PR, implementing a full app without first having
the skeleton app). Keep the implementation minimal: avoid speculative flags,
unused abstraction layers, and defensive checks between internal callers for
invariants already enforced at module boundaries. Split large multi-part
features into independently buildable PRs.

### Testing

We strongly prefer automated unit testing. Historically there are areas of the
SDK that lack sufficient testing and adding more test coverage is being worked
on. However this also means that a justification of "other code that is similar
has no tests, so this code needs no tests" does not apply. We require unit
testing for new code unless it is impossible to add unit tests (e.g. platform
drivers/integration and even then consider if test abstractions are possible in
some way). Focus tests on observable behavior, invariants, and error or boundary
cases rather than asserting exact internal mock calls or private wiring.

Add testing details in a `### Testing` heading in the pull request summary -
there is a CI bot that checks for this. Within this section add the following
details:

-   If automated unit tests, a brief mention like `added/updated unit tests` is
    sufficient. Thank you for adding automated unit tests and we accept this
    area to be brief.

-   If automated integration tests, this can be brief as well saying
    `TC_*.yaml/py` tests this, also add a brief text on why unit testing was not
    possible as well as unit tests are faster to iterate on and execute.

-   If manual testing was done, include **detailed** information about the tests
    run (e.g. what chip-tool or `repl` commands were run) and the observed
    results. Also include an explanation why automated testing was NOT possible.
    This requirement is intentionally tedious to strongly encourage writing of
    automated tests. It is insufficient to reference an existing
    PR/document/plan/link and say "tested as described in XYZ".

-   Trivial/obvious change

    In rare cases the change is trivial (e.g. fixing a typo in a `Readme.md`).
    Scripts still require a `### Testing` section however you can be brief like
    `N/A` or `checked new URL opens`. Note that these cases are rare - e.g.
    fixing a typo in an ID still requires some description on how you checked
    that the new ID takes effect.

#### Coverage

We are working on automated coverage, however in the meantime we would
appreciate some automated test coverage information in the PR summary: are only
happy paths covered? Any corner cases that are not/could not be covered?

We aim for around 85-90% coverage for automated testing.

### PR Summary/Description

Ensure that there is sufficient detail in issue summaries to make the content of
the PR clear:

Reviewers are likely to have less context than someone actively working on a PR.
Provide sufficient information for a reviewer to understand the change. Include:

-   A concise summary of what changed and **why**. If the change is trivial, one
    sentence is enough ("fixed typos"). For larger changes, describe intent,
    behavior, and architectural tradeoffs rather than reciting the diff.
-   **Real "why", not tautologies**: State what drives the change, such as a
    spec or test-plan requirement, a caller or consumer need, a bug root cause,
    or a dependency for follow-up work. Saying "we lacked X so we added X" does
    not explain why X is needed. Avoid just saying "Fix compile error" (include
    an example error and command) and avoid bare `Fixes #1234` without
    summarizing the context inline.
-   **No forced Problem/Solution framing**: Use Problem/Solution structure for
    bug fixes, explaining the root cause, failure mode, and why the chosen fix
    works. For new features, spec additions, and refactors, state directly what
    is added or changed and why.
-   **Do not recite the diff**: Avoid "Summary of Changes" lists that enumerate
    edited files, classes, or mechanical edits, and do not translate code lines
    into prose. Describe the final net diff, not intermediate review iterations.
-   Notable reviewer context: specific platform issues, tradeoffs, requests for
    feedback, gotchas on tricky code, follow-up work, or PR series position.
-   Review context:
    -   If updating based on a test plan or spec issue, include the test plan or
        issue PR that this depends on.
    -   Clearly explain if the PR is based on in progress work (often for Spec
        issues).
    -   Larger changes/features should include some design document link.
        Reviewers may not be familiar with discussions from the many tiger teams
        that work on the matter SDK.
-   If changing common code, check where any RAM/FLASH overhead comes from. You
    can use [size tooling](../../scripts/tools/ELF_SIZE_TOOLING.md) to gather
    this information.
-   TIP: use the syntax of `Fixes #....` to mark issues completed on PR merge or
    use `#...` to reference issues that are addressed.

### PR updates post review

Try to make changes based on reviewer comments in one or few commits without any
"squash" or "merge with master". This makes it easier for reviewers to validate
that their comments were addressed.

Force-updates when squashing changes make review comments harder to track. Avoid
them as in the SDK we merge with "squash" for every PR so the history will stay
clean.
