---
id: rule-no-environment-variables
kind: local
mechanized: groundrules:environment_variables
audience: [author, style-review]
strength: rule
section: 1.8
order: 25
layout: bullet
title: No environment variables
index: style
index_order: 141
index_text: Only third-party code's environment variables, none of our own (russ, 2026-12-29).
---

An author must not create an environment variable. When third-party code needs an
environment variable, code may use the environment variable.

<!-- background -->

russ, 2026-12-29, on ringwork's use of `SQLITE_TMPDIR` and `TMPDIR`: "let's keep
it so that other users of ringwork's sqlite will work correctly. However please
ban use of environment variables in all other places and projects, including
refold, fsgauntlet, fusewire, etc. come to me with any other pre-existing cases.
Make a mechanical check to enforce the ban that's part of bedrock."

The same day: "So for the ones required to interact with third party code, they
all are permitted. You may add that to the rule (please add a rule to bedrock).
Why can't the ones of our own invention be removed?"

What follows is an agent's reading, not russ's words.

- **What to do instead.** A program takes the value as an argument or a flag, and
  its libraries take it as a parameter. A Bazel test gets the path of a file in
  `args`, not in `env`.
- **A child's environment.** A program may choose what environment it gives a
  child, as `ProgramSetting` of `bedrock/subprocess.h` does: that is the child's
  interface (russ, 2026-12-22: "pass-through is permitted").
- **Shell and CI.** The variables of a shell script are not read, since each of
  its own looks the same. CI hands out its secrets in no other way.

**Mechanically:** `groundrules:environment_variables` refuses `getenv`, `setenv`,
`environ` and their kin, bedrock's `ReadEnvironment`, `/proc/PID/environ` and a
third parameter of `main`, in C, C++, Python and Starlark, tests included. The
name of a variable counts too, as in `env.Get("A")` and `RequiredVariable("A")`.
The names that third-party programs set or read, such as `PATH` and
`TEST_TMPDIR`, pass; the check has the list. Any other use needs a row in the
project's `source_checks.txt`. Its reason is `third party: ` and the code that
needs the variable. `to be removed: ` marks a use from before the rule, and the
reviewer refuses a new one.

The check does not see a name that a line break or a constant keeps apart from
the call, or one that is looked up in what a file with a row has read. Nor does
it see that a BUILD file's `env` or a parent gives a child a variable of ours,
which a shell script may read. The review looks for these.
