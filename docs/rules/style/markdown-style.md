---
id: rule-markdown-style
kind: local
mechanized: none
audience: [author, style-review, fact-check]
strength: rule
section: 7
order: 40
layout: bullet
title: Markdown style
index: style
index_order: 670
index_with: prose-style
---

A Markdown file must follow the Google Markdown style guide. A line of a
Markdown file must not exceed 80 columns. A code fence must name the
language.

<!-- background -->

**Markdown follows Google's docguide**: ATX headings (`#`), one H1 per file,
`-` bullets, 80-column wrap (tables, links and code excepted), no trailing
whitespace, and fenced code blocks with the language declared (`bash`, `text`,
`c++`, `python`, `starlark`; `text` for output). The tree already uses ATX
only (0 setext), `-` only (0 `*`), no trailing whitespace and no tabs in 24
docs outside `docs/plan/`; D1, D2 are the rest. The rule covers Markdown;
other files are wrapped by their own language's guide, and a file of rows
(`.tsv`) or another format with no such guide (`.cfg`, `.txt`, `.tla`) has no
column limit here (Church, the rules foreman, 2026-11-06, answering Backus's
question; `long_lines` of groundrules checks only Markdown, Python, shell and
Bazel files, each against its own rule).

`markdown_form` of groundrules checks `-` for every bullet and a language on
every opening code fence, in each Markdown file that is no generated page,
`split_code_spans` that no line break splits a code span, and `long_lines` the
80-column wrap. The project's list of exceptions counts the known cases of
each file, and only shrinks. ATX headings, one H1 and trailing whitespace stay
with the reviewer.
