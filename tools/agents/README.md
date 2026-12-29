<!-- SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 -->
# The command guard

A hook of Claude Code that refuses the shell commands that the rules forbid,
before they run. **A project has it once its settings name it and somebody has
installed it**; nothing in a build or a test depends on it.

Start each session at the root of the main checkout or a linked worktree.
Separate Git directories and worktrees of bare repositories are unsupported.

## What it refuses

| Refused | Rule |
|---|---|
| `pkill -f` or `pgrep -f` whose pattern matches the command's own text | [no pkill of yourself](/docs/rules/agents/no-pkill-self.md) |
| Bazel in the main checkout, for a session of a worktree and for any subagent | [run in your worktree](/docs/rules/process/worktrees.md) |
| `bazel run` with `--config=fast` before `--` | [no bazel run fast](/docs/rules/process/no-bazel-run-fast.md) |
| `git reset --hard` where tracked files have changes, unless a commit or a stash came first in the command | [no reset of a dirty tree](/docs/rules/process/no-reset-hard-dirty.md) |
| `bazel ... \| tail`, `\| head` or `\| grep` before an `&&`, without `set -o pipefail` | [no pipe from Bazel](/docs/rules/process/no-pipe-bazel.md) |
| a test that is run outside Bazel: a `*_test` program or script, `pytest`, `python3 -m unittest` | [no direct test run](/docs/rules/process/no-direct-test-run.md) |
| `kill`, `pkill` or `killall` of a process that is not yours, or that it cannot tell | [kill only your own](/docs/rules/process/kill-only-your-own.md) |
| `sed -i`, however it is spelled | [no sed in place](/docs/rules/agents/no-sed-in-place.md) |
| `git commit --no-verify` and `git merge --no-verify` | [no commit without the hook](/docs/rules/process/no-commit-no-verify.md) |
| `git stash drop` or `pop` that names no entry, or in one command with the `git stash` before it | [name the stash](/docs/rules/process/name-the-stash.md) |

A refusal says what is wrong, how to fix it and which rule it is. A `kill` that
is allowed gets a reminder to name the exact PID.

It reads a command as a shell would and expands nothing, and it allows what it
cannot read. It looks behind `timeout`, `env` and `sudo`, into the script of
`sh -c` and `eval`, and into what `xargs` and `find -exec` run. It does not look
into `python -c`. An input that Claude Code's documentation does not describe is
refused, because an allowed one would turn every rule off without a word.

## Use it in a project

1. Put what [hook.json](hook.json) has into `.claude/settings.json`, and
   `/.guard/` into `.gitignore`.
2. Install the guard:

   ```bash
   bazel run @bedrock//tools/agents:install
   ```

Until it is installed, the hook refuses every command but that one. So a new
clone, and each new cloud machine, needs it once.

The copy goes to `.guard/bash_guard` of the main checkout, and the sessions of
all its worktrees run that one. The hook follows the `gitdir:` path in `.git`,
checks the `gitdir` backlink and follows `commondir` to the main `.git`
directory. It uses shell built-ins and blocks on a broken link. The installer
checks the same files. Beside the guard is
the text of `MODULE.bazel` that pins bedrock. After the pin has moved, the old
copy goes on judging by the rules it has, and says with each command that it is
old, until somebody installs the new one. Installation requires the worktree
and main checkout to pin the same version.

bedrock pins no bedrock, so the guard cannot be installed in bedrock itself.
