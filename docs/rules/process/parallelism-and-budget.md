---
id: rule-parallelism-and-budget
kind: local
mechanized: none
audience: [orchestrator]
strength: rule
section: parallelism-and-budget
order: 10
layout: bullet
title: Parallelism and budget
index: process
index_order: 430
index_text: Limit the resources of each Bazel command in each worktree.
---

A rule must not limit the number of the live worktrees. The `user.bazelrc` of a
worktree must limit the jobs, the CPU and the memory of the worktree. After the work,
an agent must stop the Bazel server of the agent.

<!-- background -->

Each worktree can start a Bazel server. Keep few active at once and use
the remote executors. The limits below apply to each command.

- **The per-worktree `user.bazelrc` caps**: `--jobs=4`,
  `--local_test_jobs=2`, 20 GB of build memory and
  `--local_resources=cpu=4` for the build. They limit the width of one
  command (a capped worktree cannot start more than one 4-worker TLC beside
  a guest), which nothing else does (time analysis 2026-10-18,
  `docs/plan/notes/time-analysis-2026-10-18.md` section 7: a worktree
  without the cap ran uncapped and agents spent 40% of their active
  hours in Bazel on an oversubscribed host).
- Shut down agents, background loops and Bazel servers that are no longer
  needed.
