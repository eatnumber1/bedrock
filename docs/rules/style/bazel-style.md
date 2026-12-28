---
id: rule-bazel-style
kind: local
mechanized: [groundrules:bazel_format, groundrules:fail_takes_refusals, groundrules:long_lines, groundrules:refusal_clause, groundrules:repository_rules_reproducible]
audience: [author, style-review]
strength: rule
section: 3
order: 10
layout: bullet
title: Bazel style
index: style
index_order: 540
index_text: Bazel files follow buildifier's BUILD style; everything goes through Bazel; third-party code is fetched and pinned by Bazel (test-only code may be checked in, still pinned: [test-only code](https://github.com/eatnumber1/dircachefs/blob/6504d4e9cdd01929405743aef15e549bf70097d6/docs/rules/licenses/test-only-code.md)).
---

A BUILD file must follow the style of buildifier. A line of a BUILD file must
not exceed 80 columns.

<!-- background -->

Bazel's BUILD style guide, as buildifier enforces it (1.1). BUILD, .bzl and
.bazelrc lines are wrapped at 80 columns (`long_lines` of groundrules;
buildifier does not wrap them). `bazel run @bedrock//format` formats the BUILD,
MODULE.bazel and .bzl files. `repository_rules_reproducible` refuses a
repository rule that does not say that it is reproducible.

A macro says what is wrong with a call, how to fix it and which rule asks for it.
A package whose macros do has a `refusals.bzl`, with a function `X_refusal` for
each misuse, which returns `None` or `refusal(WHAT, FIX, RULE)`, and its macros
pass only those to `fail()`: `refusal_clause` and `fail_takes_refusals` refuse
anything else.
