---
id: rule-include-what-you-use
kind: local
mechanized: //checks:compile_flags.bzl
audience: [author, style-review]
strength: rule
section: 1.1
order: 50
layout: bullet
title: Include what you use, enforced
index: style
index_order: 70
index_text: Include what you use, and no copies of UAPI definitions.
---

A Bazel target must not include the header of an indirect dependency. Code
must not contain an unused include.

<!-- background -->

**Include what you use, enforced**: a target includes only headers of its
direct deps, and clang-tidy's `misc-include-cleaner` finds missing and unused
includes. The compiler refuses the header of an indirect dep when Bazel's
`layering_check` is on. Each project turns it on for its whole repository, in
`REPO.bazel`, and the checks refuse a target that is built without it (russ,
2026-12-28: "This check should be part of bedrock, if it isn't already, and
should be used in all our projects.").

The compiler reads the `.cc` files, and the headers that a `.cc` file of the
same target includes. It does not read the headers of a library that has no
`.cc` file.
