---
id: rule-no-host-programs
kind: local
mechanized: //checks:host_programs.bzl
audience: [author, orchestrator, style-review]
strength: rule
purpose: A program of the machine can give another result on another machine, or none (russ, 2026-12-27: "I want the project to be entirely hermetic from the host").
who: [everyone]
applies_when: You write a build step or a test, or add a tool that one of them runs.
section: no-host-programs
order: 10
layout: block
title: No host programs
index: process
index_order: 757
index_text: A build step and a test use nothing of the machine they run on: no shell, no coreutils, no python, no compiler, no shared library (russ, 2026-12-27: "I want the project to be entirely hermetic from the host. No host tools may be used").
---

A build step must not use a host tool. A test must not use a host tool.

<!-- background -->

russ, 2026-12-27: "Per the project rules inherited from dircachefs, reminder
that I want the project to be entirely hermetic from the host. No host tools
may be used."

A host tool is anything that the machine has and the build did not fetch or
make: a shell, coreutils, python, a compiler, and also the C library and the
dynamic loader that a program needs to start. A program that uses one can give
another result on another machine, or none.

- A `genrule` runs its command in the host's shell, and so do `sh_test`,
  `ctx.actions.run_shell` and some rules of bazel_skylib (`diff_test`,
  `build_test`, and `copy_file` without `allow_symlink`). Run a program of ours
  or a pinned one with `ctx.actions.run`; `run_binary` and `write_file` of
  bazel_skylib do.
- A program that we build for the build is linked statically
  (`--features=fully_static_link`). A pinned program that is linked dynamically
  is started by a pinned dynamic loader, with a pinned C library.
- The image that a remote build runs in is named by its digest.

What Bazel itself takes from the machine stays: Bazel, the shell script in
which it starts each test, and the kernel. russ, 2026-10-24: "the repository
needs to be hermetic (sans bazel dependencies)".

bedrock's compiler, linters and proof tools use nothing of the machine from
bedrock 05aa8199 on. A project that pins an older bedrock has that gap in every
compile step. bedrock's rules for kernels, Debian images and guests still use a
shell.

The aspect `source_checks` of groundrules refuses a step or a test that uses a program of
the host, by what Bazel knows of it. It cannot see what a program starts, nor
which libraries it loads. A project names in its `.bazelrc` what still does.
