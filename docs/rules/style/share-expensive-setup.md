---
id: rule-share-expensive-setup
kind: local
mechanized: groundrules:neighbour_tests
audience: [author, style-review, correctness]
strength: rule
purpose: The setup is most of what a test costs, and a second check of its result costs nothing.
who: [everyone]
applies_when: You add a test whose setup another test has, or tests that boot a guest or fill a cache.
section: 2
order: 72
layout: bullet
title: Share an expensive setup
index: tests
index_order: 195
index_with: googletest
---

An author must merge neighbour tests. When the setup of neighbour tests is
cheap, an author may keep the neighbour tests. A test suite should run an
expensive setup once. A test must not observe an earlier test.

<!-- background -->

**Neighbours** are tests with the same setup and the same action that claim
different things of the result. russ, 2026-12-28: "if two different tests do:
`auto a = expensive_thing(); EXPECT(a.foo);` [and] `auto a = expensive_thing();
EXPECT(a.bar);` Those tests should become `auto a = expensive_thing();
EXPECT(a.foo); EXPECT(a.bar);`".

Merge them if checking one claim does not change what the next one sees. Use
`EXPECT_*`, so that a failure does not hide the next one, and
[say in each check what it claims](/docs/rules/style/extend-or-new-test.md).
A program cannot see what a setup costs, so the check refuses all neighbours.
Where the setup is cheap and two names read better, a row in
`source_checks.txt` says so.

**Shared setup.** russ, the same day: "If two tests (for example in a TEST_P)
each do some expensive setup, could that setup become shared instead without
impacting test quality?" It can, if no test can tell whether another ran before
it:

- Tests that only read the result share one: the suite makes it once, in
  `SetUpTestSuite` or as
  [suite-wide state](/docs/rules/style/suite-wide-test-state.md). In a `TEST_P`
  that is only for what does not depend on the parameter.
- Tests that change it each get a copy: make the expensive part once, such as
  a filled disk image, and copy it for each test.
- What cannot be copied or reset, such as a running kernel, is only for tests
  that leave nothing behind.

Each shard is a process of its own, so it does the setup once more.

**Mechanically:** `neighbour_tests` refuses a test that does what another in
its file does and then only expects other things, if none of those checks calls
a function that could change the result. A setup that could be shared, and is
not, is found by review.
