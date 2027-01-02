---
id: rule-everything-through-bazel
kind: local
mechanized: [groundrules:uncached_tests, groundrules:unrun_tests]
audience: [author, style-review]
strength: rule
purpose: Declared inputs are what make Bazel's caching of builds and test results sound.
who: [everyone]
applies_when: You build, test, generate or run anything in the repository.
section: 3
order: 20
layout: bullet
title: Everything goes through Bazel
index: style
index_order: 550
index_with: bazel-style
---

Each build step, tool, image and test must be a Bazel target. A check must
not contain a fallback outside Bazel.

<!-- background -->

**Everything goes through Bazel.** Every build step, tool, image and
test is a Bazel target with declared inputs; nothing is built or run by
a script outside the graph, and a check keeps no fallback for running
outside Bazel (russ, 2026-10-25, on a fallback kept for running the
repository shape check directly: "Why do we need a fallback? Shouldn't
these tests always run through bazel?"). That is what makes Bazel's
caching of builds and test results sound, locally and in CI (the
restored disk cache lets unchanged tests count as passed, and there is
no periodic forced rerun: flake hunting is a targeted `--runs_per_test` on the
changed tests). In dircachefs, `bazel run //tools/repo_shape` checks a checkout
with its untracked files; its direct route, the last, is gone. Agents run Bazel with `--config=agent` from their
user.bazelrc, so agents see only warnings, errors and failing tests, plus the
exit status.
Shut down Bazel servers you started in temporary worktrees when you are
done with them.

**Mechanically:** `uncached_tests` refuses what makes a cached result unsound,
and `unrun_tests` a test with the tag `manual` that nothing names, which would
go stale unnoticed. `repo_env_lines` refuses a `--repo_env` that Bazel's
commands do not share, as a query then makes the next build start over.
