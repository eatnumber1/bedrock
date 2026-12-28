---
id: rule-merge-without-approval
kind: local
mechanized: none
audience: [author, orchestrator]
strength: rule
purpose: A change that is ready does not wait for russ (russ, 2026-12-26).
who: [everyone]
applies_when: A pull request is ready to merge.
section: one-review
order: 20
layout: block
title: Merge without approval
index: process
index_order: 106
index_text: An agent merges a pull request without russ's approval (russ, 2026-12-26); the review of a code change and the tests still come first.
---

An agent may merge a pull request without the approval of russ.

<!-- background -->

russ, 2026-12-26, of refold: "You can merge without my review." And
the same day, asked whether that covers every pull request there and the first of
this project: "Yes, done, yes. The groundrules should say that you can merge
without my approval."

What comes before a merge stays: the tests pass, and a code change has its [one
review](/docs/rules/process/one-review.md) by another reader. The `Weakens`
lines that russ judges still need russ's words ([test
weakening](/docs/rules/process/test-weakening.md)). How a change merges is the
project's own: in one with a merge queue, by that queue.
