---
id: rule-abseil-logging
kind: local
mechanized: [groundrules:debug_logging, style_matcher:log_sink_outside_main, style_matcher:main_without_init]
audience: [author, style-review]
strength: rule
section: 1.7
order: 10
layout: block
title: Abseil logging, nothing on top
index: style
index_order: 970
index_with: adl-hooks-hidden-friends
---

Code must log with Abseil logging. Code must not contain a logging wrapper,
`DLOG` or `DCHECK`. Only the main file of a program may install a log sink.
The `main` function of a shipped binary must call `bedrock::Init`.

<!-- background -->

Abseil logging, `absl/log/log.h` and `absl/log/check.h`, with Abseil's own
semantics and flags and nothing on top: no wrapper macros, no `DLOG` (the
shipped binary is the tested one), no `--log_dir`. `main.cc` sets the
default stderr threshold to WARNING before flag parsing (russ: errors and
warnings are visible by default); `--stderrthreshold=0` adds INFO,
`--minloglevel` drops levels everywhere, `--v` and `--vmodule` turn on the
verbose levels below. Rate-limit a site with `LOG_EVERY_N`,
`LOG_EVERY_N_SEC` or `LOG_FIRST_N` where it can fire per request; there is
no blanket rule. A daemonised dcfs's stderr is `/dev/null`: it logs to
syslog, at or above the same `stderrthreshold` (docs/design.md,
"Daemonization").

A log sink and `absl::InitializeLog` belong to the program: a library that
installed one would decide for every program that it is in (russ, 2026-12-28).

`bedrock::Init` sets up the log, and has a crash say where it was. A program
that we ship has its `main` in a file named `main.cc`, and our other programs,
which are tools and tests, have other names.
