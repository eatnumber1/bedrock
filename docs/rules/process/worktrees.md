---
id: rule-worktrees
kind: local
mechanized: //tools/agents:bash_guard_test
audience: [author, orchestrator]
strength: rule
purpose: Keep a change and its review fixes together without disturbing another checkout.
who: [everyone]
applies_when: You start work or return to a change after review.
section: worktrees
order: 10
layout: block
title: Git worktrees
index: process
index_order: 30
index_text: Use one linked git worktree per change and keep it for review fixes.
---

- An agent must work in a linked worktree of the agent.
- An agent must not work in the main checkout.
- An agent must run a command only in the worktree of the agent.
- An agent must not write a file outside the worktree of the agent.
- When an agent starts a worker, the agent must name the worktree of the worker.
- An agent must use a worktree for a single change.
- An agent must reuse the worktree of a change for each review fix.
- After a change lands, the agent must remove the worktree of the change.
- An agent must not move or delete a foreign branch.

<!-- background -->

russ, 2026-12-29: "Let's move away from lanes and use git worktrees instead."

Keep the same directory through review so Bazel can reuse the warm
[output base](bazel-output-bases.md). Keep few worktrees open at once
because each runs its own Bazel server. Git shares branch refs across all
worktrees, so moving a branch here can change another agent's checkout.

The [command guard](/tools/agents/README.md) refuses Bazel in the main
checkout for a linked worktree's agent and for every subagent.
