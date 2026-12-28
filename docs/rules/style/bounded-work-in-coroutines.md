---
id: rule-bounded-work-in-coroutines
kind: local
mechanized: //tools/bounded/testonly:example_test
audience: [author, style-review]
strength: rule
section: 1.5
order: 55
layout: block
title: Bounded work in a coroutine
---

A coroutine must limit the work of the coroutine.

<!-- background -->

**A coroutine does a bounded amount of work between two waits** (russ,
2026-12-28, on whether a program can check "against putting heavy CPU work inside
coroutines that run on the ring thread": "Is there any sound way to do this
check? You're proposing unsound options", and then "Build both": this proof and a
limit in ringwork). One thread runs the coroutines of many requests, so one that
computes for long stops them all, as one that
[blocks](/docs/rules/style/no-blocking-in-coroutines.md) does.

`bounded_work_test` (`tools/bounded/bounded_work.bzl`) proves it for a whole
program, and names each loop, copy or recursion without a maximum with the way
there. [Its README](/tools/bounded/README.md) says what the proof assumes.

Work whose size an input decides needs a check of that size before it, or goes to
a thread that may compute. A container that grows moves all that is in it, so one
that a coroutine uses needs its room from the start.
