<!-- SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 -->
# hello

Says hello. It is what a new project starts from:
[bedrock's guide](https://github.com/eatnumber1/bedrock/blob/main/docs/new-project.md)
says how. Replace this paragraph with what the project does.

## Building

With [Bazelisk](https://github.com/bazelbuild/bazelisk), on Linux on x86-64:

```sh
bazel test //...
```

`--config=sanitize`, `--config=tsan` and `--config=msan` run the tests with a
sanitizer. With a key for BuildBuddy in `~/.bazelrc`, all of it is built there
(`buildbuddy.bazelrc`).

After a change of a version in `MODULE.bazel`:

```sh
bazel mod deps --lockfile_mode=update
```

## The rules

`AGENTS.md` has the rules. It is generated: what is this project's own is in
`docs/rules/_agents.md`, and the others come with the pin of bedrock. After a
change of either, update it as the files below.

What no target has is checked too:

```sh
bazel run @bedrock//checks:tree_checks
```

## The files that bedrock makes

Warnings, sanitizers, CI and the merge queue are set up as in every project that
uses bedrock. These files are copies of what it makes: `bedrock.bazelrc`,
`buildbuddy.bazelrc`, `buildbuddy.yaml`, `.mergify.yml`, `.github/workflows/`,
`.clang-format`, `.bazelversion` and `REPO.bazel`. Do not edit them: what
differs here is in `.bazelrc` and in `shared_files()` of `BUILD.bazel`. After a
change of that, or of the pin of bedrock:

```sh
bazel run //:shared_update -- "$PWD"
```

`//:shared_test` fails while a copy is stale.

## Submitting a change

Changes reach `main` through Mergify's merge queue (`.mergify.yml`), by a
rebase. It takes a pull request whose checks `//:presubmit` (`buildbuddy.yaml`)
and `//:redundant_tests` (`.github/workflows/redundant_tests.yml`) passed, once
somebody with write access comments `@mergifyio queue`.

A pull request from a fork gets no key for BuildBuddy and fails at once. Its
commits have to be pushed to a branch here, by somebody who has read them.
