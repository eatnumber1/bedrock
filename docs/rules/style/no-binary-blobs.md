---
id: rule-no-binary-blobs
kind: local
mechanized: groundrules:binary_files
audience: [author, style-review]
strength: rule
section: 3
order: 70
layout: bullet
title: No binary blobs
index: style
index_order: 570
index_text: No binary blobs in the repository without russ's permission (russ, 2026-10-21: "no binary blobs in the repository without my permission").
---

A commit must not add a binary file without the approval of russ.

<!-- background -->

**No binary blobs in the repository without russ's permission** (russ,
2026-10-21: "no binary blobs in the repository without my permission").
A binary cannot be reviewed as a diff, carries content and a licence
nobody has read, and stays in history forever. An external artifact comes
in as a pinned Bazel external (sha256-checked, as
`rule-third-party-by-bazel` says), not as a file.
"Binary" is git's own classification: `git ls-files --eol` shows
`i/-text` for the index side. The check `binary_files` refuses each such file.
One that russ approved has a row in the project's `source_checks.txt`, whose
reason has "russ, " and the date.
