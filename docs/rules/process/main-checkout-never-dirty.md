---
id: rule-main-checkout-never-dirty
kind: local
mechanized: //tools:githooks_test
audience: [orchestrator]
strength: rule
purpose: Twice in one night an agent left uncommitted edits in the main checkout (Main, 2026-11-18).
who: [everyone]
applies_when: You bring the main checkout up to date or work near it.
section: main-checkout-never-dirty
order: 30
layout: block
title: The main checkout
index: process
index_order: 94
index_text: The main checkout is never left dirty and nobody works in it (Main, message 704); any agent may move it, by a fast-forward only and only to GitHub's main (russ, 2026-12-29: "ok").
---

An agent must not edit a file in the main checkout. An agent may move the main
checkout only by fast-forward. An agent may move the main checkout only to the
main of GitHub.

<!-- background -->

The merge queue moves main on GitHub ([how a range
is submitted](https://github.com/eatnumber1/dircachefs/blob/9c6ae8693e46078c052f4b28578477c304ab69c9/docs/rules/process/landing.md)). Any agent may bring the
main checkout after GitHub's main, by fast-forward only, and writes nothing
else there (russ, 2026-12-29: "ok", and "ok to your suggestion"):

```bash
git fetch origin main && git merge --ff-only FETCH_HEAD
```

A change is edited, tested and committed in a worktree, on a branch, and reaches
the main checkout only this way. A conflicted merge would leave
`MERGE_HEAD` and unmerged paths there.

Why: twice on the night of 2026-11-18 an agent edited files in the main checkout
and left them uncommitted (Main, message 704). It worked under russ's
permission of that day, "they have my permission to skip all our normal tooling
and commit directly to main", which never made the main checkout a place to
edit files.

Mechanized: the guard on main (`tools/githooks/reference-transaction`)
refuses to move main unless the work tree and index equal the new tip
exactly, with no untracked file (`git merge --ff-only` has written the
tip's files by then); `//tools:githooks_test` shows a dirty checkout
refused and a clean one allowed.
