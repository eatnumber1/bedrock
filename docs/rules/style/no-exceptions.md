---
id: rule-no-exceptions
kind: local
mechanized: //checks:compile_flags.bzl
audience: [author, style-review]
strength: rule
section: 1.2
order: 190
layout: bullet
title: No exceptions
index: style
index_order: 270
index_with: std-optional-string-view
index_label: no exceptions
---

Code must not throw or catch an exception. Bazel must build C++ with
`-fno-exceptions`.

<!-- background -->

**No exceptions** (0 `throw`/`catch`); a status dropped on purpose is
`.IgnoreError()` (15). russ approved `-fno-exceptions` throughout the
build on 2026-11-03: "Yes" to Main's recommendation (F471).
`.bazelrc` applies it to C++ in target and exec configurations,
including external source builds. Any dependency requiring exceptions
must be listed with its reason and the step that removes the exception;
no dependency is silently exempt.

The aspect `source_checks` of groundrules refuses a target of ours, for the
project or for a tool of the build, whose last flag about exceptions is not
`-fno-exceptions`. The flags of a dependency are the same line of `.bazelrc`.

[Clang's flag reference](
https://clang.llvm.org/docs/ClangCommandLineReference.html)
documents `-fexceptions` and `-fno-exceptions`.
[Bazel's command-line reference](
https://bazel.build/reference/command-line-reference)
documents `--cxxopt` for C++ sources and `--host_cxxopt` for exec tools.
Those global options avoid the warning filter's first-party-only scope.
The same reference documents `--per_file_copt` as a source regex filter
and `--features` as target-configuration feature selection; neither is
needed for this policy.
