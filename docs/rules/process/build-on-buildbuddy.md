---
id: rule-build-on-buildbuddy
kind: local
mechanized: [//checks:own_user.bzl, //checks:remote_cpus.bzl]
audience: [author, orchestrator]
strength: rule
purpose: Builds cost russ's machines little (russ, 2026-12-26).
who: [everyone]
applies_when: You build or test, or you start a project.
section: bazel-kvm
order: 20
layout: block
title: Build on BuildBuddy
index: process
index_order: 201
index_text: Every project builds and tests on BuildBuddy, and has the `remote` configuration in its own `.bazelrc` (russ, 2026-12-26).
---

An agent must run Bazel with BuildBuddy. When a machine lacks the credential of
BuildBuddy, an agent may run Bazel without BuildBuddy. The `.bazelrc` of a
project must have a `remote` configuration. A cloud thread must limit the jobs
of the cloud thread to `64` jobs.

<!-- background -->

russ, 2026-12-26: "I saw a lot of bedrock compilation happening on Zeniba. That
should be using buildbuddy (as should all of our projects)".

`--config=remote` does it. The [README](/README.md) says what a machine and a
project need, and [our .bazelrc](/.bazelrc) has the lines to copy. Bazel reads
no other module's `.bazelrc`, so each project has them itself. Without them
nothing fails: where the user's `~/.bazelrc` names `remote`, for the key,
`--config=remote` is accepted and everything is built on the machine. So look at
the last lines of a build, which count its `remote` processes.

64 jobs is one run with `--config=remote` as it is, or several with a smaller
`--jobs` each. On 2026-12-27 two cloud containers were shut out of BuildBuddy
for up to an hour: "UNAVAILABLE: This sandbox sent too many requests to this
site." One had runs of 100 and 60 jobs side by side for 7 minutes, the other
runs of 90, 90 and 60. The first had run its 100 jobs alone for 13 minutes
before, and the second two runs of 90 for 9, so the limit is not known exactly,
and 64 leaves room. Nobody tries to find it: that costs an hour. After a refusal
a container sends BuildBuddy nothing until the hour is over.

The key goes in no repository and in no message ([keys stay on this
machine](/docs/rules/process/keys-stay-on-this-machine.md)).

A remote build sends out sources, inputs, command lines, outputs and logs. What
must not leave the machine is never given to Bazel: `--config=local` is one
forgotten option away from sending it.

A target that needs many CPUs takes its `exec_properties` from `remote_cpus`
(tools/remote_cpus.bzl). BuildBuddy passes over `EstimatedCPU` where it is alone
and sizes the task by a guess, so the aspect of [the
checks](https://github.com/eatnumber1/bedrock/blob/main/groundrules/README.md)
refuses that.

An action on BuildBuddy gets hard links to files that later actions get too, so
each action runs as a user of its own, who can't write over them
(tools/own_user/own_user.bzl). The platform that bedrock registers does it for
every project that depends on bedrock. A test that has to be root takes its
`exec_properties` from `TEST_ROOT` there, and runs in a virtual machine with
copies. The aspect refuses one that stays root without it. Until 2027-01-01
every action was root, and a test failed on a file that another had written
over.
