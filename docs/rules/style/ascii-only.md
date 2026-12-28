---
id: rule-ascii-only
kind: local
mechanized: groundrules:ascii_only
audience: [author, style-review]
strength: rule
section: 1.2
order: 180
layout: bullet
title: ASCII only
index: style
index_order: 260
index_with: std-optional-string-view
---

A tracked file must not contain a non-ASCII character. A vendored file may
contain a non-ASCII character.

<!-- background -->

**ASCII only** in code and prose; a comment's dash is ` -- ` (219 uses). The
rule covers every tracked file but vendored code under `third_party/`,
displayed strings and `docs/plan/` included, and it has no exception
(Church, the rules foreman, 2026-11-06, answering Backus's question; the two
micro signs in the design sources became "microseconds"). The tracked files
that still hold non-ASCII text (em dashes, section signs, a set-union sign)
are in the project's list of exceptions, which only shrinks; `ascii_only` of
`checks/text_checks.h` in groundrules refuses what is new.
