---
id: rule-bazel-output-bases
kind: local
mechanized: none
audience: [author, orchestrator]
strength: rule
purpose: Keep warm builds and protect running commands.
who: [everyone]
applies_when: The disk is short of space or inodes, or you want to clean a Bazel output base.
section: bazel-output-bases
order: 10
layout: bullet
title: Output bases
index: process
index_order: 157
index_text: Shut down Bazel before removing a worktree and keep its output base until nothing uses it.
---

Before an agent removes a worktree, the agent must stop the Bazel server of
the worktree. An agent must not delete the output base of a live worktree.
When a run uses an output base, an agent must not delete the output base.

<!-- background -->

Run `bazel shutdown` in the worktree before removing it. Once the worktree
is gone and no build or run uses its output base, anyone may delete that
output base to recover disk space and inodes.
