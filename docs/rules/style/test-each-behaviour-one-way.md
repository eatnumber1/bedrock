---
id: rule-test-each-behaviour-one-way
kind: local
mechanized: [groundrules:duplicate_tests, groundrules:twin_tests, groundrules:variant_tests, //tools/redundant_tests:redundant_tests]
audience: [author, style-review, correctness]
strength: rule
purpose: A duplicate costs time and upkeep but adds no protection (russ, 2026-12-22: "Yes to your guess.").
who: [everyone]
applies_when: You add a test, or find two that cover the same behaviour.
section: 2
order: 220
layout: bullet
title: Test each behaviour one way
index: tests
index_order: 310
index_text: A behaviour is tested one way: two tests that cover the same behaviour are deduplicated, and a suite that fully subsumes another is not run beside it (russ, 2026-12-11).
---

A test that lacks an own claim is a duplicate test. An author must not write a
duplicate test. When a new test lacks an own planted mistake, the commit must
carry a `Catches` line. When `redundant_tests` lacks the kind of a named
mistake, the author must add the kind to `redundant_tests`. When an author finds
a false positive of `redundant_tests`, the author must fix `redundant_tests`. An
author must not write a workaround for a false positive of `redundant_tests`. A
`Catches` line of a named mistake must name the kind or the reason. A `Catches`
line of a kernel fact must name the function of the kernel fact. A reviewer must
judge each `Catches` line of a kernel fact. Only the cheapest check may make a
claim. A single parameterized test must cover the variants of a test. When an
upstream test duplicates a dcfs test, the author must delete the dcfs test. When
a dcfs test subsumes an upstream test, an author must not run the upstream test.

<!-- background -->

russ, 2026-12-11: "You should set a goal (rule?) that we only want to test
behaviors one way. Two tests which cover the same behavior should be
deduplicated." On 2026-12-28 russ asked for "a clear definition of what
"duplicate test" even means", and of the definitions below: "I like your
definitions now. Let's make them rules, and mechanically enforce as much as
possible."

**A claim** is a situation, what happens in it, and what dcfs must then do.
The order of the operations is part of the situation. The name of a test, the
harness it runs in and the lines of code it runs are not part of a claim.

**A duplicate** is a test whose every claim one other check makes too, a test
or a proof that we run. In other words, no mistake in dcfs could fail this test
and leave the other check green. One such mistake shows that a test is no
duplicate. To find none does not show that it is one, so read both. A test that
compares an assumption of a proof with the real kernel is no duplicate.

**An overlap** is two tests that share claims while each has its own. If the
situation is the same, move the claims that one lacks to it, and delete the
other. If a proof has some of the claims, extend the proof; until then the test
keeps only what the proof leaves out.

**A variant** has the steps and the claims of another test, and another input:
an errno, a file system, a kernel. It is no duplicate. Write the test once, as
a `TEST_P`, or as one Bazel target per setup of the machine.

**The cheapest check that can make a claim makes it**, and no other does: a
proof, else a unit test, else a guest test. So a guest test keeps only the
claims that need a guest. Until 2026-12-28 a unit test could stay beside a guest
test that made the same claims. russ: "If the tests truly are duplicate, why
not just keep the fast one?"

**Upstream suites.** russ, 2026-12-11: "We keep our tests. If our tests fully
subsume the xfstests, then don't run the xfstests." Earlier the same day, on
xfstests' fault tests: "if it overlaps our fault tests completely, then delete
our tests. Prefer to use theirs." So when both make the same claims, keep the
upstream suite's test. When ours claims more, keep ours.

Tests that do the same and claim different things are
[neighbours](/docs/rules/style/share-expensive-setup.md).

**Mechanically:** `duplicate_tests` refuses a test with the body of another in
its file. `variant_tests` refuses one that differs from another in its file
only in values, unless a value that differs is what a check expects.
`twin_tests` refuses a target of a BUILD file that runs what another there runs.
They read the text, so they miss a duplicate that is written in another way or
is in another file.

`//tools/redundant_tests` judges the unit tests that a change adds, by what they
catch. It plants mistakes in the code that they test, and refuses a test if
another one misses none of the mistakes that it catches. Merge the two, or show
that they differ, with a line in the last paragraph of the commit's message:

```text
Catches: SUITE.CASE in FILE: `OLD` becomes `NEW`; kind: KIND
```

The program then plants that mistake, and the test must fail while each of the
others passes. It is the mistake above that shows that a test is no duplicate.
russ, on 2026-12-28, chose "The presubmit refuses them" for new tests that may
be duplicates, and asked that the program learn from these lines: "every time an
author names a mistake, we implement support for that mistake in the tool". So
if the mistake is of a kind that the program could make by itself, add the kind
to `tools/redundant_tests/switched_mistakes.h` of bedrock, with that mistake as
its test, and name it as KIND. Any other project names bedrock's pull request
too.
If the mistake is too special to be a kind, KIND is `none: ` and the reason. The
program refuses a line without it. If the test can only hang with the mistake,
as it waits for what then never comes, write `; hangs` before `; kind: `: a hang
that no line names is no catch.

**A false positive** of the program is a test that it refuses although the test
is no duplicate. russ, 2027-01-02, after two of them in mpt3log had been worked
around: "document that false positives in redundant_tests should get fixed and
not just bypassed". Ask first why the program did not see the difference. If it
has no such kind of mistake, has the kind but does not plant it there, or reads
a run wrongly, mend that in bedrock, with what was refused as the test. A
workaround makes the one refusal go away and leaves the next author the same
one. It is one to

- write a `Catches` line with `none` for a mistake that the program could plant;
- write the code in another way only so that the program plants a mistake in it;
- move a test, or change the order of the cases, until the program passes.

A `Catches` line may let the test in while the mend is on its way, if the line
names bedrock's pull request.

A test of a kernel fact has no mistake of ours to name. Its line names the
function of the kernel that the case pins, [cited](kernel-citation-form.md) with
the version:

```text
Catches: SUITE.CASE pins the kernel's `FILE:FUNCTION` (Linux vVERSION)
```

The program lets such a case pass only if it caught none of the planted
mistakes; in a test that `kernel_facts_test` made, mistakes in its helpers do
not count, as it reaches the kernel through them. The program prints each such
line, and which other cases pin the same function. It cannot check what the line
says, so the reviewer reads the case and the function, and judges whether the
one pins what the other does. russ asks for a test of each kernel fact that we rest on, so the
program needs this way for them.

It compares a new test with the proofs of the same code too. If one finds all
that the test catches, delete the test.
