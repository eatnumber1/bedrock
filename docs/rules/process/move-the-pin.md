---
id: rule-move-the-pin
kind: local
mechanized: none
audience: [author, orchestrator]
strength: rule
purpose: A rule or a check protects a project only from the pin that has it (russ, 2026-12-28).
who: [everyone]
applies_when: You add a rule or a check to groundrules, or change one.
section: move-the-pin
order: 10
layout: block
title: Move the pin
index: process
index_order: 761
index_text: Whoever lands a rule or a check in groundrules moves the pin in every project that uses it (russ, 2026-12-28).
---

When an agent lands a rule or a new check in `groundrules`, the agent must move
the pin of each project.

<!-- background -->

russ, 2026-12-28, asked who moves the pin once new rules and checks arrive with
it: "The agent who submits a check can move the pin in all projects." That it
must is an agent's reading of this.

- **groundrules is part of bedrock** since 2026-12-28, so its pin is that of
  bedrock. A project gets what else changed in bedrock with it.

- **The projects** are those that have bedrock in their `MODULE.bazel`:
  dircachefs, fsgauntlet, fusewire, refold and ringwork. Each gets a pull request
  of its own, which its merge queue submits.
- **A change of a rule counts too**, since a project reads the rule at its pin.
  Changes that land together need one move.
- **Install the page again** in the same commit: `agents_current_test` fails
  until then, and says how. Read what the page gained.
- **A new check may find old code.** Fix it in the change that moves the pin.
- **A rule that every session needs** goes in a section of
  [the shared page](/docs/rules/_agents.md) too. Only then does it stand on the
  `AGENTS.md` of each project. Any other is in [the index](/docs/rules/index.md).
