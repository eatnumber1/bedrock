<!-- SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 -->
# Setting up a new project

How to start a project that is built with bedrock, from an empty directory to a
pull request that the merge queue lands. Do the steps in this order: some of
them lock out the ones that come later.

Start from a copy of [examples/new_project](/examples/new_project/README.md), a
small project named `hello` that has everything here turned on. `NAME` below is
the new project, which is also its C++ namespace and the directory of its code,
and `OWNER` is its account on GitHub.

## The list

- [ ] License chosen, with a grant for bedrock if it is not PolyForm
- [ ] Module, toolchain and lock file; `bazel test //...` passes
- [ ] `AGENTS.md` made from the shared rules
- [ ] Warnings, source checks, lint, sanitizers and coverage on
- [ ] Each of those seen to fail on a planted mistake
- [ ] Command guard installed
- [ ] First commits pushed, **before** the ruleset
- [ ] BuildBuddy linked, and its key in the Actions secrets
- [ ] Mergify installed
- [ ] Ruleset, secret scanning and branch deletion on
- [ ] A first pull request landed by the queue

## 1. License

bedrock is under PolyForm Noncommercial 1.0.0. A project under the same license
needs nothing more than its `LICENSE`.

Under another license, such as MIT:

- Ask the author of bedrock for a written grant to use it, and quote the grant
  in a file `LICENSE.bedrock.md`. Nobody else can give it.
- Name the license in `tools/licenses_allowed.txt` (`ID | REASON`), and each file
  that is under it in `tools/third_party_files.txt`
  (`PATH | LICENSE | ROLE | PROVENANCE`). Both lists begin with the line
  `# shrink-only: no`. The checks take every other file for PolyForm.
- Name it for `@@//` in `tools/BUILD.bazel` too.
- A file copied from bedrock keeps the license of its first line.

The example has no `LICENSE`. Add the project's own.

Each source names its license on line 1 (`SPDX-License-Identifier`).

## 2. The files

Copy the whole example, hidden files too, and put the new name in place of
`hello`:

```bash
git init -b main ../NAME
cp -r examples/new_project/. ../NAME
grep -rn hello ../NAME
```

| File | What to change |
| --- | --- |
| `MODULE.bazel` | the `git_override` in its comment in place of the `local_path_override`, with the newest commit of bedrock's main |
| `.bazelrc` | `style_matchers:namespaces`, `--instrumentation_filter` |
| `BUILD.bazel` | the `prefixes` and `namespaces` of `shared_files()`, and the `findings` of `style_checks_test` |
| `hello/` | your own code |
| `lint/coverage_floor.txt` | the directory, and the floor |
| `docs/rules/_agents.md`, `README.md` | what the project is |
| `weakens.conf` | the directories and macros that hold tests, once there are any |

The toolchain lines of `MODULE.bazel` are not optional. Without them Bazel takes
the machine's compiler, without a word
([README.md](/README.md#the-toolchain)).

Then make the lock file and commit it. The example has none. `bedrock.bazelrc`
has Bazel refuse to change it from then on, so after each change of a version
this command comes first:

```bash
bazel mod deps --lockfile_mode=update
```

Last, make `AGENTS.md` from `docs/rules/_agents.md` and the shared rules, and
the files of settings from the arguments in `BUILD.bazel`:

```bash
bazel run //:shared_update -- "$PWD"
```

The files of settings are the same in every project, so that a new check or a
fix of CI reaches all of them. Do not edit them ([what they are, and how to
differ](/groundrules/README.md#the-settings-of-every-project)). Run the two
commands again after each move of the pin of bedrock.

Begin `_agents.md` with what can do harm in this project, such as hardware or
data that no test may touch.

## 3. Warnings and analyzers

A dependency's `.bazelrc` is not read, so nothing here is on by itself. The
example has all of it on. Keep it so from the start: a check that is turned on
later begins with a list of old findings.

These are on in every build, by lines of `bedrock.bazelrc`, `.bazelrc` and
`REPO.bazel`:

| What | Turned on by |
| --- | --- |
| Every warning is an error, less a list with reasons | `-Weverything,-Werror` |
| Linker warnings are errors | `--linkopt -Wl,--fatal-warnings` |
| No exceptions | `-fno-exceptions` |
| A source names what it includes in `deps` | `layering_check` in `REPO.bazel` |
| [The shared rules](/groundrules/README.md#the-checks-of-the-files), on each target | `--aspects=@bedrock//checks:defs.bzl%source_checks` |
| No linked GPL code | `--@bedrock//checks:licenses=//tools:licenses` |

These are tests or commands of their own:

| What | How |
| --- | --- |
| [clang-tidy and bedrock's matchers](/README.md#the-lint) | `style_findings_here()` at the end of each BUILD file, and one `style_checks_test` |
| The shared rules, on the whole tree | `bazel run @bedrock//checks:tree_checks` |
| Address and undefined behaviour sanitizers, with `vptr`, `nullability` and the bounds checks of libc++ | `bazel test --config=sanitize //...` |
| Thread sanitizer | `bazel test --config=tsan //...` |
| Memory sanitizer | `bazel test --config=msan //...` |
| Coverage: a floor, and every changed line | `bazel coverage`, then `coverage_floor` and `diff_coverage` |
| Each new test catches a mistake of its own | `bazel run @bedrock//tools/redundant_tests -- --base=origin/main` |
| Messages of commits, weakened tests, grown lists | `commit_subjects`, `weakens_tool`, `grows_tool` |

Name each new package in the `findings` of `style_checks_test`. `tree_checks`
refuses one that is not there.

Add what fits the program, when it has the code for it:

| The program has | Add |
| --- | --- |
| A function that is right or wrong for every input | [`proof`](/README.md#proofs), before a test |
| A protocol, or an order of events | [a TLA+ model](/README.md#models) |
| Threads or requests that share state | [`shared_state_test`](/README.md#state-that-requests-share), [`shared_memory_test`](/README.md#memory-that-two-requests-share) |
| Coroutines | [`blocking_calls_test`](/README.md#coroutines-that-must-not-block), [`bounded_work_test`](/README.md#coroutines-that-must-not-compute-for-long) |
| A binary that ships | [`banned_symbols_test`](/README.md#symbols-that-a-program-must-not-reference) with `NO_TIMERS`, [`shared_names_test`](/README.md#two-c-types-of-one-name) |
| Speed that matters | [`instruction_counts_test`](/README.md#instructions-of-each-operation) |
| File descriptors | `fd_census` of `//bedrock/testonly` |
| A need for root or a kernel | [a test in a virtual machine](/README.md#tests-in-a-virtual-machine) |

### What the example leaves out

Add these when the project needs them:

- A limit to the memory of each Bazel server, where many worktrees have one
  each: `startup --host_jvm_args=-Xmx3g`.
- `.bazelignore`, once a directory in the tree is a Bazel module of its own.
- `.git-blame-ignore-revs`, after the first commit that only reformats.
- An SBOM and osv-scanner, once it ships a program with dependencies.
- Nightly mutation tests, once the tests are many.
- A history gate, which runs the tests on every commit and not only on the last.

### See each one fail

A check that is not wired up passes too. Before the first push, plant a mistake
for each and take it out again:

| Plant | What must fail |
| --- | --- |
| `int unused = 3;` in a function | `bazel build //...` |
| `if (pointer == 0)` | `//:style_checks_test` |
| An `int` that overflows in a tested function | `--config=sanitize` |
| A source without its SPDX line | `tree_checks` |
| A function that no test calls, in a commit on a branch | `diff_coverage` |

`diff_coverage` compares commits. Before there is an `origin`, compare with the
local `main`, and see that it names the line: it also fails when it cannot
compare.

```bash
bazel coverage --build_tests_only //...
bazel run @bedrock//tools/coverage:diff_coverage -- --base=main \
  --lcov="$(bazel info output_path)/_coverage/_coverage_report.dat" \
  --prefix=NAME/ --namespace=NAME --floor=lint/coverage_floor.txt \
  --exemptions=lint/coverage_exempt_lines.md
```

### Code that is older than the project

The checks refuse Python, shell and programs of the machine. List what came with
the project in `source_checks.txt`, one row for each file and check
(`PATH | REASON | CHECK | COUNT`), with `# shrink-only: bar-count` at the top.
The count can only fall. Write nothing new of that kind.

## 4. The command guard

Do this after step 2. The hook works as soon as the file is there, and refuses
every command but its own installation. That command needs a lock file that is
up to date.

1. Put [hook.json](/tools/agents/hook.json) in `.claude/settings.json`.
2. Run `bazel run @bedrock//tools/agents:install`, by itself.

In a project that people work on already, do it in a quiet moment: once the file
is on `main`, every clone that pulls it refuses each command until the second
step is done there. Each new clone needs that step once
([how it works](/tools/agents/README.md)).

## 5. The first push

Create the repository on GitHub and push the first commits to `main` now. The
ruleset of step 8 lets nobody but Mergify push there.

Look at what goes public first: `git ls-files`, and the history. Files that
belong to somebody else, such as a vendor's firmware, stay out of both.

## 6. BuildBuddy

On each machine, `~/.bazelrc` has the key and makes BuildBuddy the default:

```text
common:remote --remote_header=x-buildbuddy-api-key=KEY
common:remote --bes_header=x-buildbuddy-api-key=KEY
common --config=remote
```

Never put the key in the project. `--config=local` builds without BuildBuddy.

For CI:

1. In [BuildBuddy](https://app.buildbuddy.io), open Workflows, choose "Link a
   repository" and pick the new one. It asks to install BuildBuddy's GitHub app
   if the account does not have it
   ([its guide](https://www.buildbuddy.io/docs/workflows-setup)).
2. `buildbuddy.yaml` defines the check `//:presubmit`, which runs on each pull
   request. BuildBuddy's free plan ends a run after an hour. Without C++ in the
   tree yet, name the three sanitizers in `no_sanitizers` and give `coverage` no
   floor, leave out `style_checks_test`, `hello/` and `lint/`, and add all of it
   with the first C++.
3. `//:redundant_tests` runs on GitHub Actions and needs the key as a secret.
   This asks for it, so that it is in no argument and no shell history:

   ```bash
   gh secret set BUILDBUDDY_API_KEY --repo OWNER/NAME
   ```

A pull request from a fork must fail for want of the key. Never use
`pull_request_target`, which would give the key to the code of a fork.

## 7. Mergify

1. Install the [Mergify app](https://github.com/apps/mergify) for the
   repository, and turn on its merge queue
   ([its guide](https://docs.mergify.com/merge-queue/setup/)).
2. `.mergify.yml` has to be on `main` already, from step 5.
3. Its `queue_conditions` and `merge_conditions` name both checks,
   `//:presubmit` and `//:redundant_tests`. Keep the two lists equal: different
   ones need a paid plan.

To land a pull request, comment `@mergifyio queue` on it. The queue rebases, so
each commit lands as its own, and each needs a message that passes alone.

## 8. GitHub's settings

Do this after step 7: GitHub refuses the ruleset while Mergify is not installed
for the repository.

Save this as `ruleset.json` outside the tree. 10562 is Mergify's app and 317600
is BuildBuddy's, so that no other app can report the check as passed:

```json
{
  "name": "main",
  "target": "branch",
  "enforcement": "active",
  "conditions": {
    "ref_name": {"include": ["~DEFAULT_BRANCH"], "exclude": []}
  },
  "bypass_actors": [
    {
      "actor_id": 10562,
      "actor_type": "Integration",
      "bypass_mode": "exempt"
    }
  ],
  "rules": [
    {"type": "deletion"},
    {"type": "non_fast_forward"},
    {"type": "update"},
    {
      "type": "required_status_checks",
      "parameters": {
        "strict_required_status_checks_policy": false,
        "do_not_enforce_on_create": false,
        "required_status_checks": [
          {"context": "//:presubmit", "integration_id": 317600}
        ]
      }
    }
  ]
}
```

```bash
gh api --method POST repos/OWNER/NAME/rulesets --input ruleset.json
gh api --method PATCH repos/OWNER/NAME -F delete_branch_on_merge=true
gh api --method PUT repos/OWNER/NAME/actions/permissions/workflow \
  -f default_workflow_permissions=read
```

- The bypass has to be `exempt`. With `always`, Mergify cannot land anything
  ([why](https://docs.mergify.com/merge-queue/github-rulesets)).
- Leave "Require branches to be up to date" off. It conflicts with a queue that
  tests several pull requests at once.
- Turn on secret scanning and push protection:

  ```bash
  gh api --method PATCH repos/OWNER/NAME --input - <<'END'
  {"security_and_analysis": {
    "secret_scanning": {"status": "enabled"},
    "secret_scanning_push_protection": {"status": "enabled"}}}
  END
  ```

- A project with releases also has a ruleset for the tags `v*`, so that nobody
  moves one.

## 9. The first pull request

Make a small change on a branch, open a pull request and queue it. The setup is
done when all of these hold:

- `//:presubmit` and `//:redundant_tests` both report on it.
- Mergify lands it, and GitHub deletes the branch.
- A direct push to `main` is refused.

A check that never reports leaves the pull request waiting and gives no error.
Look then at whether BuildBuddy is linked, and whether the name of the check is
the same in `buildbuddy.yaml`, `.mergify.yml` and the ruleset.
