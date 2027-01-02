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
change of either:

```sh
bazel build //:agents
install -m 644 bazel-bin/agents.md AGENTS.md
```

What no target has is checked too:

```sh
bazel run @bedrock//checks:tree_checks
```

## Submitting a change

Changes reach `main` through Mergify's merge queue (`.mergify.yml`), by a
rebase. It takes a pull request whose checks `//:presubmit` (`buildbuddy.yaml`)
and `//:redundant_tests` (`.github/workflows/redundant_tests.yml`) passed, once
somebody with write access comments `@mergifyio queue`.

A pull request from a fork gets no key for BuildBuddy and fails at once. Its
commits have to be pushed to a branch here, by somebody who has read them.
