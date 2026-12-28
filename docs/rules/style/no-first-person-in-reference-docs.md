---
id: rule-no-first-person-in-reference-docs
kind: local
mechanized: groundrules:first_person_in_docs
audience: [author, style-review, fact-check]
strength: rule
section: 7
order: 30
layout: bullet
title: No first person in reference docs
index: style
index_order: 520
index_text: No first person in the style guide and the reference docs (plan step 25.45 item 4, 2026-10-18; the entry's words, not russ's).
---

A reference document must not use the first person.

<!-- background -->

**No first person in this guide and the reference docs.** A rule or a
description says what the code, the tool or the repository does ("dcfs
runs as root", "a function returns a Status"), not what "we" or "I" do or
"our" tree has. The reference docs are the Markdown files directly under
`docs/`; the plan, log and notes under `docs/plan/` and the indexes under
`docs/rules/` are not. Words inside double quotes (russ's, quoted) and
inside code are exempt. `first_person_in_docs` of `checks/text_checks.h` in
groundrules refuses a new line in the first person, except those that the
project's list of exceptions counts, which only shrinks. Source: plan step 25.45 item 4, 2026-10-18 (the entry's
words, not russ's).
