---
id: rule-choose-the-model
kind: local
mechanized: none
audience: [orchestrator]
strength: rule
purpose: The allowances of russ's subscriptions run out, and most reading and sorting needs no large model (russ, 2026-12-29).
who: [everyone]
applies_when: You are about to start another agent, or choose its model.
section: choose-the-model
order: 10
layout: bullet
title: The cheapest capable model
index: process
index_order: 325
index_text: Give a task to the cheapest model that can do it, by the prices that the provider publishes today (russ, 2026-12-29).
---

When an agent starts a worker, the agent must choose the cheapest capable model.
Before an agent chooses a model, the agent must read the published price of the
model. An agent must check each claim of a small model. A small model must not
accept a code change. A rule file must not contain a published price.

<!-- background -->

russ, 2026-12-29, of the models that cost nothing: "if you can find work for
them, please keep them busy." And: "Codex, Antigravity and Claude all also offer
small models that spend relatively few tokens." He asked for this rule and to
"make it evergreen by linking to sources", so it names no price and no model:
both change within weeks.

Look here for today's:

| Provider | Prices | Models, and what each is for |
| --- | --- | --- |
| Codex | [Rates in credits](https://learn.chatgpt.com/docs/pricing) | [Models](https://learn.chatgpt.com/docs/models) |
| Antigravity | [Gemini's API prices](https://ai.google.dev/gemini-api/docs/pricing), [plans and quota](https://antigravity.google/docs/plans) | [Models](https://antigravity.google/docs/models) |
| Claude | [API prices](https://platform.claude.com/docs/en/about-claude/pricing) | [Models](https://platform.claude.com/docs/en/about-claude/models/overview) |
| Grok Build | [Prices, and what the plan includes](https://docs.grok.com/build/agents-window/models-and-pricing) | [Models](https://docs.grok.com/build/agents-window/help/models-and-usage/available-models) |
| OpenCode | [Prices, with a list of the free models](https://opencode.ai/docs/zen) | The same page |

A subscription is not billed by these prices, but they show how the models of
one provider compare. Credits and dollars don't compare. Where a provider does
not publish what a model takes of the quota, as Antigravity did not on
2026-12-29, read the meter before and after a small task.

Some providers also sell the models of others. Grok Build does (its page,
2026-12-30): the plan's weekly pool pays only for its own models, and any other
model takes prepaid credit from the first request. So take only a provider's own
models from it. Its own models start in a fast mode and with the largest
context, which cost more for the same answers: turn both down when you start the
worker. T3 Code calls this provider `cursor`.

To compare models of different providers, look at
[CursorBench](https://cursor.com/cursorbench), which gives a score and the cost
of a task for each model and effort. It is Grok Build's own test, so compare it
with [Artificial Analysis](https://artificialanalysis.ai/agents/coding-agents).

What is capable depends on the task. Go down the list only as far as needed:

1. **Reading, sorting, inventories, checks of facts and quotes**: a model that
   costs nothing, else the smallest of a subscription.
2. **Mechanical edits with a pattern to copy**: a provider's small or middle
   model. Providers say which one they mean for searches and simple edits.
3. **Hard code, how the kernel behaves, and the review before a change lands**:
   a large model.

Between two that can do it, take the one whose allowance ends unused the
soonest. A free model often stops at a limit that nobody publishes, so give it
short tasks, and ask for the whole report in one message. If a small model fails
at a task, give the task to a larger one and don't try a third time ([two
failures stop](/docs/rules/process/two-failures-stop.md)).

A small model is right often enough to be trusted by mistake. So its task asks
for a path, a line and an exact quote with each claim. Whether the quotes are
there is quick to check with a script; whether they mean what the report says is
for whoever uses it.
