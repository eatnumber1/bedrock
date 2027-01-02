# groundrules

Rules for agents and code that russ's projects share, and the programs that
check them and put them on a project's `AGENTS.md`. Every project that uses
bedrock follows them. They came from
[dcfs](https://github.com/eatnumber1/dircachefs), and were a repository of their
own before they were part of bedrock.

- `docs/rules/TOPIC/NAME.md` is a rule: sentences in a small part of English
  ([the language](rule_language.h)), then the reasons. A rule has one home. A
  project does not copy it.
- `docs/rules/words.txt` is the words that the rules may use.
- `groundrules/` holds the programs.
- `checks/` holds the checks of a project's files ("The checks of the files").
- `weakens/` holds the check of one rule, [test
  weakening](/docs/rules/process/test-weakening.md) ("The Weakens check").
- `commits/` and `grows/` hold the checks of commit messages and of the lists
  that only shrink ("The other checks of a range").
- `AGENTS.md` is made from `docs/rules/_agents.md`.

A rule is shared if it would hold in a project that is not a file system. A
rule about one project stays in that project. Those that `OWN_RULES` of the root
`BUILD.bazel` names are bedrock's.

## Use it in a project

For a project that does not exist yet, begin with [its
guide](/docs/new-project.md), which has these steps among the others.

1. In `MODULE.bazel`, depend on `bedrock` at a commit you pin, with the
   toolchain lines, as [bedrock's
   README](/README.md#using-it-from-another-module) says. [The
   example](/examples/rules/MODULE.bazel) is such a file.
2. Write `docs/rules/_agents.md`: the page, with the line
   `<!-- shared rules -->` where the rules of every project go, and a line
   `<!-- rule: TOPIC/NAME -->` for each rule of the project's own. What the
   project does differently is prose on that page. Say there that "dcfs" in a
   rule means the project: most rules were written for it.
3. Put the project's own rules in `docs/rules/TOPIC/NAME.md`, and words that
   only they need in a list whose name ends in `.txt`.
4. In the root `BUILD.bazel`:

   ```starlark
   load("@bedrock//groundrules:defs.bzl", "agents_page")

   agents_page(
       name = "agents",
       page = "AGENTS.md",
       rules = glob(["docs/rules/*/*.md"], allow_empty = True),
       template = "docs/rules/_agents.md",
       # words = ["docs/rules/words.txt"], if it has a list of its own.
       # without = {"TOPIC/NAME": "REASON"}, for a shared rule that does not
       # hold.
   )
   ```

5. `bazel build //:agents && install -m 644 bazel-bin/agents.md AGENTS.md`.
   From then on `//:agents_current_test` fails when the page is stale, and
   `//:agents_rules_test` when a rule is not in the language, contradicts
   another or repeats one.
6. Take the settings that every project shares (the next section): they turn the
   checks on, in every build and in CI.

A rule changes for a project when the project moves its pin of bedrock
and installs the page again. New rules come with it: nobody has to name them.
The page links each shared rule at the pinned commit.

The rules of every project are those in the sections of [our own
template](/docs/rules/_agents.md), so a rule that each session needs goes there.
The others are in [the index](/docs/rules/index.md), which each page links.
After a change of a rule, install both pages here
([README.md](/README.md#the-rules)).

To read a shared rule's reasons without the network, build `//:agents` once.
The pinned files are then in
`$(bazel info output_base)/external/bedrock+/docs/rules/`.

`examples/rules` is a small project that does all this. It is a module of its
own, so test it too: `cd examples/rules && bazel test //...`.

## The settings of every project

Bazel does not read the `.bazelrc` of a dependency, and BuildBuddy, Mergify and
GitHub read only what is checked in. So each project has copies of these files,
which [shared_files()](shared_files.bzl) makes:

| File | What it sets |
| --- | --- |
| `bedrock.bazelrc` | Warnings, the source checks, sanitizers, coverage ([source](shared/bedrock.bazelrc)) |
| `buildbuddy.bazelrc` | `--config=remote` and `--config=local` |
| `buildbuddy.yaml` | The check `//:presubmit` |
| `.mergify.yml` | The merge queue |
| `.github/workflows/` | The check `//:redundant_tests`, and `run.yml` |
| `.clang-format`, `.bazelversion`, `REPO.bazel` | As bedrock's own |

In the root `BUILD.bazel`:

```starlark
load("@bedrock//groundrules:shared_files.bzl", "coverage_floor", "shared_files")

shared_files(
    name = "shared",
    coverage = [coverage_floor(
        directory = "lint",
        namespaces = ["hello"],
        prefixes = ["hello/"],
    )],
    # steps = {"NAME": "COMMAND"}, for more steps of CI.
    # no_sanitizers = {"msan": "REASON"}, for one that the code can't bear.
    # without = {"FILE": "REASON"}, for a file that the project has its own of.
)
```

The `.bazelrc` begins with `import %workspace%/bedrock.bazelrc`. What only this
project needs comes after it: of two lines that disagree the last one wins.

`//:shared_test` fails when a copy is stale or missing. After a change of the
arguments, and after each move of the pin of bedrock, this writes them all, and
`AGENTS.md`:

```sh
bazel mod deps --lockfile_mode=update
bazel run //:shared_update -- "$PWD"
```

In a project that has no `bedrock.bazelrc` yet, add the import last: Bazel
starts with no file that is imported and missing.

Where Bazel runs on another machine, as with `bb remote`, build the files and
copy them:

```sh
bb remote build --config=remote --remote_download_outputs=toplevel //:shared
cp -r bb-out/bazel-out/k8-fastbuild/bin/shared.files/. .
```

To change a setting for every project, change it here. bedrock uses the same
files, but for its `buildbuddy.yaml`.

## The rules as logic

`//:agents_rules_test` compares two sentences at a time.
`//groundrules:rule_logic_rules_test` translates all of bedrock's rules to logic
and asks Z3 about them. It is a test of bedrock alone: a project that uses the
rules does not run it. It fails for:

- contradictions, also of three rules or more, where one duty sets off another,
  or where each of some duties has to be done before the other;
- conditions that hold only where another rule is broken;
- permissions that nobody can use, and duties and bans that follow from others;
- the lines of `docs/rules/examples.txt` of which the rules say something else
  than the line does;
- a question that Z3 does not decide, a scene with too many acts to ask about,
  and a sentence that no question reads, but for three that are older than the
  test.

Correct a rule, or state the exception in the file of the rule. If the rules
agree, correct the word list. `bazel build //:rules_logic` writes all of it as a
report, `bazel-bin/rules_logic.txt`.

It knows of the words only what the word lists say: `verb fix fixes : change`,
`verb lack lacks : not have`, `state impossible : not possible`. A relation that
is missing hides a contradiction or makes one up: two conditions that exclude
each other look as if both could hold until the word list says that one is `not`
the other. Of the order of acts it reads only that what is done before a thing
is not done after it, and that a duty before an act is done earlier than the
act. Duties that set each other off for ever, with `after` or `when`, are no
finding. It follows a chain of three duties, and no longer one, but for duties
that each wait for the next, `before` an act: of a ring of those it follows all.
It takes it that there is one of everybody and everything that the ring speaks
of, so it misses a ring that needs two of a kind, such as two agents who wait
for each other, and one that only a ban or a duty without `before` closes. All
that a ring has done to, say, an author is done to one author. That makes a
contradiction up where a duty has an exception in its own file and two duties of
the ring can be kept only with two authors, one in the exception and one not. A
contradiction that needs no condition hides others, so correct it and run the
test again. [rule_logic.h](rule_logic.h) says how a rule is read.

## The checks of the files

Each check refuses what breaks a rule. A project runs those of C and C++ with
one line, which `bedrock.bazelrc` has:

```text
build --aspects=@bedrock//checks:defs.bzl%source_checks
```

Every target that a command builds, and every one that it depends on, then has a
step that reads its own `srcs`, `hdrs` and `textual_hdrs`, and fails with what
is refused. Not read are:

- a file that is in no target;
- a target that the command neither names nor needs: one tagged `manual`, one
  that Bazel skips as incompatible, and with `--build_tests_only` one that no
  test needs.

`tree_checks` runs every check on every file that git tracks, and on new files
that it does not ignore. Make it a step of the project's CI, after the tests:

```sh
bazel run @bedrock//checks:tree_checks
```

A check that is new here arrives with the project's next pin, with no other
change in the project. None reads what is under a `testdata/` directory, and
most of those of form pass over `third_party/`.

To turn a check off, or to let a file keep what it had when a check came, a
project has a list, `source_checks.txt`. It exports the list from its
`BUILD.bazel` with `exports_files`, and names it in its `.bazelrc`
(`tree_checks` takes another name with `--exceptions=`):

```text
build --@bedrock//checks:exceptions=//:source_checks.txt
```

```text
# shrink-only: bar-count
* | why we do without it | NAME_OF_THE_CHECK | 1
parser/old.cc | why it stays for now | confession_comments | 2
```

A row without a reason or with the name of no check fails, and so does a count
that is higher than what the file has. So does any row for
`absl_prefixed_status_macros`, which has no exceptions (russ, 2026-12-28).
`grows_tool`, below, guards what is added.

The checks of C and C++ code are:

- `absl_prefixed_status_macros`: `ABSL_RETURN_IF_ERROR` in place of
  [the short name](/docs/rules/style/propagate-with-macros.md);
- `absl_std_aliases`: `absl::string_view` and the other aliases of
  [a std type](/docs/rules/style/std-optional-string-view.md);
- `debug_logging`: `DLOG`, `DCHECK` and the like, which
  [the shipped binary does not run](/docs/rules/style/abseil-logging.md);
- `duplicate_tests`: a test with [the body of
  another](/docs/rules/style/test-each-behaviour-one-way.md) in its file;
- `errno_outside_wrappers`: `errno` in C++ that [returns no
  status](/docs/rules/style/status-only-error-channel.md) for it. The files
  named `syscalls*` and `backing_syscalls*` are the wrappers, their tests not;
- `fixed_arrays`: a local `std::vector` or `std::string`
  [sized once](/docs/rules/style/fixed-arrays.md), outside tests;
- `neighbour_tests`: a test that [only expects other
  things](/docs/rules/style/share-expensive-setup.md) of what another in its
  file does;
- `node_hash_without_reason`: a `node_hash_map` or `node_hash_set` with no
  comment on [why its keys stay put](/docs/rules/style/hash-table-choice.md);
- `nodiscard_on_status`: `[[nodiscard]]` on a function that
  [returns a Status](/docs/rules/style/nodiscard.md);
- `shared_ownership_without_reason`: a `std::shared_ptr`, or what makes one, with
  no comment on [why one owner is not
  enough](/docs/rules/style/shared-ownership.md);
- `time_verdicts`: a test that compares how long something took, with no comment
  that says why [load cannot fail
  it](/docs/rules/style/load-agnostic-tests.md);
- `unsafe_buffer_pragma`: a pragma that silences `-Wunsafe-buffer-usage`
  [in place of SpanOf](/docs/rules/style/span-of-factory.md);
- `variant_tests`: a test that differs [only in its
  values](/docs/rules/style/test-each-behaviour-one-way.md) from another in its
  file, where one `TEST_P` would do.

Those of C, C++, shell and Python code are:

- `environment_variables`: a read or a change of [an environment
  variable](/docs/rules/style/no-environment-variables.md), in Starlark too but
  not in shell. A name that third-party programs set or read passes. The reason
  of a row is `third party: CODE`, or `to be removed: WHAT` for an old use;
- `unseeded_random`: a generator without a seed, or a read of `/dev/urandom` or
  the like, whose [failure nobody can
  repeat](/docs/rules/process/nonreproducible-failure-ratchet.md);
- `wait_timeouts`: a `poll`, an `epoll_wait` or another wait that a timeout can
  end, with no comment that says [what cannot
  signal](/docs/rules/style/no-timers.md). It reads C and C++;
- `waiting_loops`: a loop that sleeps or counts attempts, with no comment that
  says [who approved it](/docs/rules/style/no-retry-loops.md) or why nothing
  better can be known.

Those of comments are:

- `confession_comments`: "cannot happen", or the like. It asks for a design in
  which that case is [impossible](/docs/rules/style/reachable-cause.md);
- `long_comment_blocks`: [more than ten
  lines](/docs/rules/style/comments-length.md) directly above code;
- `no_test_only_comments`: [tests as the
  reason](/docs/rules/style/no-test-only-things.md) for code of the product;
- `comment_names`: a CamelCase name that [the project has
  nowhere](/docs/rules/style/no-step-numbers-in-comments.md), in C or C++. A name
  of another project goes in `tools/comment_names_outside.txt`, with a tab and
  where it comes from;
- `step_numbers_in_comments`:
  [a step of a plan](/docs/rules/style/no-step-numbers-in-comments.md).

Those of text are:

- `ascii_only`: a character [outside ASCII](/docs/rules/style/ascii-only.md);
- `code_after_main`: Python code behind the block that runs `main()`
  ([the rule](/docs/rules/style/python-style.md));
- `first_person_in_docs`: [I, we, our or
  us](/docs/rules/style/no-first-person-in-reference-docs.md) in a page directly
  in `docs/`;
- `long_lines`: a line over 80 columns of Markdown, Python, shell or Bazel;
- `markdown_form`: [a bullet that is not a
  dash](/docs/rules/style/markdown-style.md), and a code fence that names no
  language;
- `python_frozen`: [a Python file](/docs/rules/style/freeze-python.md), or a
  `py_binary` or `py_library`;
- `repository_rules_reproducible`: a repository rule in a `.bzl` file that does
  not end in `return rctx.repo_metadata(reproducible = True)`, and has no
  comment `# not reproducible: REASON` above it;
- `shell_in_the_tree`: [a shell script](/docs/rules/style/cpp-over-shell.md),
  or the shebang of one in another file;
- `shell_sleeps`: a script that waits by `sleep` and [not for the
  event](/docs/rules/style/no-timers.md);
- `shrink_only_markers`: a `.txt` list that does not say [whether it only
  shrinks](/docs/rules/process/test-weakening.md);
- `split_code_spans`: a code span that a line break splits.

Those of the whole tree are:

- `bazel_format`: a BUILD, `MODULE.bazel` or `.bzl` file that is [not as
  buildifier writes it](/docs/rules/style/bazel-style.md).
  `bazel run @bedrock//format` formats them all. Leave a blank
  line after the licence line, or it can move the licence off line 1;
- `module_pins`: a module below the root that overrides a module with [another
  version](/docs/rules/style/module-bazel-pins.md) than the root does;
- `explicit_test_tier`: a test in a BUILD or .bzl file that does not give [its
  size and its timeout](/docs/rules/style/test-tiers.md), or a guest test
  that gives a timeout;
- `cited_files`: prose or a comment that names a file of the project [that is
  not there](/docs/rules/style/cite-by-symbol.md);
- `fail_takes_refusals`: in a package with a `refusals.bzl`, a call of `fail()`
  with something but [a refusal of such a file](/docs/rules/style/bazel-style.md);
- `kernel_citation_form`: prose or a comment that cites [a line of the
  kernel](/docs/rules/style/kernel-citation-form.md), or a copy of the kernel
  on a developer's machine;
- `no_testonly_friends`: a class whose friend is [a template or a function of a
  file of tests](/docs/rules/style/no-test-only-things.md);
- `refusal_clause`: a function `X_refusal` of a `refusals.bzl` that returns
  something but `None` or `refusal(WHAT, FIX, RULE)`, or [cites a
  rule](/docs/rules/style/bazel-style.md) that no file has;
- `repo_env_lines`: a line of a `.bazelrc` that gives `--repo_env` to
  `build` and not to every command, so that a build after a `bazel query`
  [makes the repositories again](/docs/rules/style/everything-through-bazel.md);
- `repo_line_citations`: prose or a comment that cites a file of the project
  [by a line](/docs/rules/style/cite-by-symbol.md);
- `binary_files`: a file that git holds for
  [binary](/docs/rules/style/no-binary-blobs.md). A row for one says when russ
  approved it: "russ, " and the date;
- `rule_links`: a rule file or AGENTS.md links a file that does not exist;
- `shell_in_rules`: a genrule whose command is more than [one
  statement](/docs/rules/style/cpp-over-shell.md), a call of `run_shell`, or a
  target that is a shell script (`sh_test` and its kind);
- `source_checks_on`: neither the project's `.bazelrc` nor a file that it
  imports has the line given above;
- `spdx_licenses`: a source that does not
  [name its licence](/docs/rules/licenses/spdx-licenses.md) on its first line.
  A project with code under another licence than ours lists the licence in
  `tools/licenses_allowed.txt` and the file in `tools/third_party_files.txt`;
- `style_findings_last`: a build file with a C++ target that does not end with
  [`style_findings_here()`](/docs/rules/style/structural-style-checks.md), or
  whose findings no `style_checks_test` has;
- `third_party_readmes`: a directory of `third_party/` that [has no
  `README.md`](/docs/rules/style/third-party-by-bazel.md);
- `totw_citations`: code or a document that cites a [Tip of the
  Week](/docs/rules/style/precedence-abseil-tips.md) that is not published;
- `twin_tests`: a test of a BUILD file that differs from another there only in
  its name, tier, tags or shards, and so [runs the same
  thing](/docs/rules/style/test-each-behaviour-one-way.md);
- `uncached_tests`: a target whose tags take it out of Bazel's cache or sandbox
  or pin it to this machine (`external`, `local`, `no-remote-exec` and the
  like), or a test that is given `//:MODULE.bazel` and so can read [files that
  it does not declare](/docs/rules/style/everything-through-bazel.md);
- `unrun_tests`: a test with the tag `manual` that no build file, .bzl file or
  workflow names, so that [nothing runs
  it](/docs/rules/style/everything-through-bazel.md);
- `warning_suppressions`: a flag or a pragma that [silences a
  warning](/docs/rules/style/suppress-narrowly.md) and has no row in
  `tools/warning_suppressions.txt`. [Ours](/tools/warning_suppressions.txt) says
  what a row has.

The aspect also refuses a build step or a test that uses [a program of the
machine](/docs/rules/process/no-host-programs.md): a `genrule`, an action that
runs `/bin/sh` or a bare name such as `python3`, a script, a `sh_` or `py_`
rule, or a target of another repository that does so. It does not judge a target
tagged `manual`. What may stay is a package or a target in `.bazelrc`, one to a
line, each with its reason above it:

```text
build --@bedrock//checks:host_programs_allowed=//third_party/llvm
build --@bedrock//checks:host_programs_allowed=@@gawk+//:config_h
build --@bedrock//checks:host_programs_allowed=@@dircachefs++pinned+*
```

The last one names each repository whose name starts so. No check finds such a
line that is no longer needed.

It refuses a program that links [AGPL, GPL or LGPL
code](/docs/rules/licenses/gpl-no-linking.md), or that has glibc in it: a
`cc_binary` or `cc_shared_library` that is neither `testonly` nor tagged
`manual`. The licences of the repositories that our projects share are in
[linked_licenses.bzl](/checks/linked_licenses.bzl). A project that links others
declares them in a target of the rule `licenses` from there, and names the
target in its `.bazelrc`. What nobody ships may link anything:

```text
build --@bedrock//checks:licenses=//tools:licenses
build --@bedrock//checks:not_shipped=//examples/...
```

It refuses a source of a `cc_library` that defines `main` and [names a
flag](/docs/rules/style/flags-in-main-only.md).

It refuses a target whose `exec_properties` ask [BuildBuddy for
CPUs](/docs/rules/process/build-on-buildbuddy.md) by `EstimatedCPU` alone, which
is passed over. `remote_cpus` (`@bedrock//tools:remote_cpus.bzl`) asks for the
rest.

It refuses a program that is linked with `-Wl,--wrap=X` where [the wrapper takes
the place of nothing](/docs/rules/design/link-time-fault-injection.md): `X` or
`__wrap_X` is not in the program, or the wrapper does not count when it fires
(`bedrock/testonly/wrapper_calls.h`). A program whose wrappers need no counter
is a line of `.bazelrc`, with its reason above it:

```text
build --@bedrock//checks:uncounted_wraps=//third_party/pynfs:server
```

Last, it refuses a target whose command lines let [a
warning](/docs/rules/style/warnings-are-errors.md) or [an
exception](/docs/rules/style/no-exceptions.md) pass: each compile has
`-Weverything`, `-Werror` and `-fno-exceptions`, and each link has
`-Wl,--fatal-warnings`. A project sets them in its `.bazelrc`, as
[ours](/.bazelrc) does. Each compile also has Bazel's `layering_check`, with
which a source that includes the header of a library that its target does not
[name in `deps`](/docs/rules/style/include-what-you-use.md) does not compile. A
project turns that on in a file `REPO.bazel` in its root, for all its packages
and for no other project's:

```starlark
repo(features = ["layering_check"])
```

Some libraries of other projects have no headers of their own, because those are
of a private library below them. `exported_headers`
([exported_headers.bzl](/tools/exported_headers.bzl)) makes a library of ours
that has them:

```starlark
exported_headers(
    name = "blake3",
    dep = "@blake3",
    headers = ["blake3.h"],
)
```

A project whose own program reads its files can call `SourceChecks` of
`@bedrock//checks:source_checks_lib` or `TreeChecks` of
`@bedrock//checks:tree_checks_lib` instead. The second starts no program:
`UnformattedBazelFiles` of `@bedrock//format:bazel_files` finds what
`bazel_format` refuses, and its refusals are given to `TreeChecks`.

## The Weakens check

`weakens_tool` lists what a range of commits takes from the tests: a deleted
case, a lost assertion, a looser expected value, a test tagged out of a run. It
refuses the range (exit 3) unless a `Weakens: REASON` line of its messages
answers for each. A project that depends on bedrock has it already:

```sh
bazel run @bedrock//weakens:weakens_tool -- \
  --base=origin/main --last=HEAD --config=weakens.conf
```

Where a pull request lands as one squashed commit, check the message that it
will land with, before the merge:

```sh
bazel run @bedrock//weakens:weakens_tool -- \
  --base=origin/main --last=HEAD --config=weakens.conf --message_file=MESSAGE
```

Then only the message in the file is read, against what the whole range changes.
A relative path is from the root of the project. In CI, fetch the whole history
first: a shallow clone does not have the commit that the two sides share.

It also refuses a range that adds a C++ test case without a comment that says
why it is no proof, and what was tried ([proofs instead of
tests](/docs/rules/style/proofs-instead-of-tests.md)). No line of a message
answers for that. A case that the range renames or moves is not new.

`weakens.conf` says what the check cannot know of a project: where its other
tests are, which macros make a test, which functions assert as the macros of
gtest do, which lists may only grow, which files list the tests that may fail
or the numbers that a run is held to, who judges a reason. Its lines are
described in [weakens_config.h](/weakens/weakens_config.h), and [the
example](/examples/rules/weakens.conf) has some. The file is read as it was
before the range, so that a range cannot loosen its own check. Without
`--config`, the tests are `*_test.{cc,py,sh,bzl}`, the `BUILD.bazel` files and
what is below a `testdata/` or `testonly/` directory.

A project with a file of expected outcomes that no kind of `expected` line fits
writes a `FileJudge` ([weakens.h](/weakens/weakens.h)) and its own `main`.

What it does not read: the assertions of shell and Starlark, and the statements
of a proof in Lean. Of such a file it sees the changed strings, and in
`BUILD.bazel` the proof's target, if a `macro` line names its rule. Of a proof
by crux it reads the calls of a function that an `assertion` line names.

## The other checks of a range

`commit_subjects` refuses a message that breaks the rules of [the
subject](/docs/rules/style/commit-subject.md) and [the
body](/docs/rules/style/commit-body.md): a line over 72 columns, no
`Co-Authored-By` line, a trailer outside the last paragraph.

```sh
bazel run @bedrock//commits:commit_subjects -- origin/main..HEAD
```

`grows_tool` refuses a commit that adds to a list marked `# shrink-only:`,
unless a `Grows: PATH REASON` line of its message answers for it
([the formats of a list](/docs/rules/process/test-weakening.md)). Both ends are
part of the range, so start it at your first commit:

```sh
bazel run @bedrock//grows:grows_tool -- --first=FIRST --last=HEAD
```

## The commands of agents

A hook of Claude Code refuses the shell commands that the rules forbid, such as
`sed -i` and a `kill` of another agent's process, before they run.
[tools/agents](/tools/agents/README.md) says how a project turns it on.

## BuildBuddy

Builds and tests run on [BuildBuddy](https://app.buildbuddy.io), so that they
cost the machine little. The key is not in the repository. A machine that builds
has these lines in the `~/.bazelrc` of its user, with the key from BuildBuddy's
settings, and the file is readable by nobody else (`chmod 600 ~/.bazelrc`):

```text
common:remote --remote_header=x-buildbuddy-api-key=KEY
common:remote --bes_header=x-buildbuddy-api-key=KEY
common --config=remote
```

The last line makes it the default for every project on the machine. Without it,
give `--config=remote` to each command. `--config=local` builds on the machine
and sends nothing out.

The `remote` and `local` configurations are in [a file](/buildbuddy.bazelrc)
that each project has a copy of ("The settings of every project"). Without them,
the lines above are accepted and everything is built on the machine, with no
warning. The last lines of a remote build count its `remote` processes and link
to the build on BuildBuddy.

## Not here yet

A few rules name a file that a project must have, such as the
`tools/licenses.bzl` of [no GPL
linking](/docs/rules/licenses/gpl-no-linking.md). Those files, and what reads
them, are only in dcfs.

The `mechanized:` field of a rule names the checks that refuse every breach of
it. `groundrules:NAME` is a check of `checks/`, which runs in every project that
turns them on. The others are dcfs's, so in another project the field says how a
check could be made, not that one runs. dcfs also keeps its index of when each
rule applies, its notes on the Google style guides and its style checks.
