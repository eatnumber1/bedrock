---
id: rule-module-bazel-pins
kind: local
mechanized: groundrules:module_pins
audience: [author, style-review]
strength: rule
section: 3
order: 90
layout: bullet
title: MODULE.bazel pins
index: style
index_order: 1020
index_with: adl-hooks-hidden-friends
---

A pin must carry a comment on the purpose of the pin. A build must not rewrite
`MODULE.bazel.lock`. A nested module must have each pin of the project.

<!-- background -->

`MODULE.bazel`: a comment above a pin says what it is for and where its
README is (7 of 13 `http_archive`s, 4 of 14 `bazel_dep`s; the others are
self-evident). `MODULE.bazel.lock` is never rewritten silently
(`--lockfile_mode=error`). `.bazelrc` flags carry the reason.

Bazel reads only the overrides of the root module. A module below the root that
tests how another project uses this one needs a copy of them, and tests a
mixture that nobody uses when the copy is old. The check `module_pins` compares
the two; it does not check the comment on a pin.
