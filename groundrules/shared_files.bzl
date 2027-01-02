# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The files of settings that bedrock makes for each project that uses it.

Bazel does not read the .bazelrc of a dependency, and BuildBuddy, Mergify and
GitHub read only files that are checked in. So a project has copies, and a test
that fails when one is not what the bedrock that it pins makes.
"""

load("@bazel_skylib//rules:native_binary.bzl", "native_binary", "native_test")

# The same in every project. bedrock's own are at its root, but for the first,
# which has names that only other projects use.
_EXACT = {
    ".bazelversion": "//:.bazelversion",
    ".clang-format": "//:.clang-format",
    "REPO.bazel": "//:REPO.bazel",
    "bedrock.bazelrc": "//groundrules:shared/bedrock.bazelrc",
    "buildbuddy.bazelrc": "//:buildbuddy.bazelrc",
}

_SHARED = "//groundrules:shared/"

_TEMPLATES = {
    ".github/workflows/redundant_tests.yml": _SHARED + "redundant_tests.yml",
    ".github/workflows/run.yml": _SHARED + "run.yml",
    ".mergify.yml": _SHARED + "mergify.yml",
    "buildbuddy.yaml": _SHARED + "buildbuddy.yaml",
}

def _made_impl(ctx):
    out = ctx.actions.declare_file(ctx.attr.out)
    made = ctx.file.template
    if ctx.attr.substitutions:
        made = ctx.actions.declare_file(ctx.label.name + ".made")
        ctx.actions.expand_template(
            template = ctx.file.template,
            output = made,
            substitutions = ctx.attr.substitutions,
        )

    # Every file, as the output of a program is the one that a remote cache
    # always has (buildbuddy.bazelrc).
    ctx.actions.run(
        executable = ctx.executable._copy_file,
        inputs = [made],
        outputs = [out],
        arguments = [made.path, out.path],
        mnemonic = "CopySharedFile",
    )
    return [DefaultInfo(files = depset([out]))]

_made = rule(
    implementation = _made_impl,
    attrs = {
        "out": attr.string(mandatory = True),
        "substitutions": attr.string_dict(),
        "template": attr.label(allow_single_file = True, mandatory = True),
        "_copy_file": attr.label(
            default = "//tools/copy_file",
            executable = True,
            cfg = "exec",
        ),
    },
)

_KEY = (
    """      - run: printf '%s\\n' """ +
    """"common:remote --remote_header=x-buildbuddy-api-key=""" +
    """${BUILDBUDDY_API_KEY:?this is a fork; to submit it, push its """ +
    """commits to a branch of this repository}" """ +
    """"common:remote --bes_header=x-buildbuddy-api-key=""" +
    """$BUILDBUDDY_API_KEY" """ +
    """"common --config=remote --jobs=200 --noshow_progress --color=no """ +
    """--curses=no" >"$HOME/.bazelrc\""""
)

_NIGHTLY = """
  # The tests with the tag `manual`, which `//:presubmit` leaves out. The query
  # finds them, so that none has to be added here.
  - name: nightly
    triggers:
      schedule:
        crons: ["%{nightly_cron}"]
    container_image: ubuntu-24.04
    user: buildbuddy
    resource_requests:
      cpu: 4
      memory: 15GB
      disk: 60GB
    platform_properties:
      allow-universal-snapshot: "false"
      remote-snapshot-save-policy: none-available
      snapshot-read-policy: newest
    # Only to end a hang.
    timeout: 3h
    steps:
%{key}
      - run: echo "startup --experimental_remote_repo_contents_cache" >>"$HOME/.bazelrc"
      - run: bazel query 'attr(tags, "\\bmanual\\b", tests(//...))' >/tmp/manual
      - run: if [[ -s /tmp/manual ]]; then bazel test --keep_going --target_pattern_file=/tmp/manual; fi
"""

_SANITIZERS = {
    "msan": "the sanitizer that finds reads of what nobody set",
    "sanitize": "the address and undefined-behaviour sanitizers",
    "tsan": "the thread sanitizer",
}

def _step(name, command):
    """A step that notes its failure and lets the next ones run."""
    return "      - run: " + _or_note(name, command)

def _or_note(name, command):
    return "%s || echo \"FAILED %s\" | tee -a /tmp/failed" % (command, name)

def _project_step(name, command):
    """A step of the project's own, in the quotes of YAML.

    Without them a command that begins with `!` or `[` would be another one.
    """
    for character in name.elems():
        if not character.isalnum() and character not in " _./:-":
            fail("the step `%s` of shared_files() has `%s` in its name" % (
                name,
                character,
            ))
    for text in ["\n", ";", " #"]:
        # After `;` the failure of what came before is forgotten, and a comment
        # would take in the note of the failure.
        if text in command:
            fail("the step `%s` of shared_files() has `%s`; join with `&&`" % (
                name,
                text,
            ))
    line = _or_note(name, command)
    return "      - run: '%s'" % line.replace("'", "''")

def coverage_floor(directory, prefixes, namespaces = []):
    """The code whose coverage one floor guards, for shared_files().

    Args:
      directory: has the floor, coverage_floor.txt, and the lines without a
        test, coverage_exempt_lines.md.
      prefixes: the directories of the code, such as "hello/".
      namespaces: the C++ namespaces of the code.

    Returns:
      a value for the argument `coverage`.
    """
    return struct(
        directory = directory,
        namespaces = namespaces,
        prefixes = prefixes,
    )

_REPORT = "\"$(bazel info output_path)/_coverage/_coverage_report.dat\""

_TAKE_FLOOR = (
    "      - run: if [[ -s /tmp/old_floor ]]; then " +
    "git show origin/%s:%s >/tmp/old_floor || " +
    "echo \"FAILED old floor%s\" | tee -a /tmp/failed; fi"
)

def _floor_steps(branch, floor, suffix):
    path = floor.directory + "/coverage_floor.txt"
    diff = [
        "bazel run @bedrock//tools/coverage:diff_coverage --",
        "--base=origin/" + branch,
        "--lcov=" + _REPORT,
    ]
    diff += ["--prefix=" + prefix for prefix in floor.prefixes]
    diff += ["--namespace=" + name for name in floor.namespaces]
    diff += [
        "--floor=" + path,
        "--exemptions=%s/coverage_exempt_lines.md" % floor.directory,
    ]
    return [
        _step("old floor" + suffix, " ".join([
            "git ls-tree --name-only",
            "origin/" + branch,
            path,
            ">/tmp/old_floor",
        ])),
        _TAKE_FLOOR % (branch, path, suffix),
        _step("coverage_floor" + suffix, " ".join([
            "bazel run @bedrock//tools/coverage:coverage_floor --",
            _REPORT,
            "\"$PWD/%s\"" % path,
            "/tmp/old_floor",
            "/tmp/sources",
        ])),
        _step("diff_coverage" + suffix, " ".join(diff)),
    ]

_COVERAGE = """\
      # How much of the code the tests run, which never falls, and that they run
      # each line that the pull request changes. %s may have no floor yet."""

def _coverage_steps(branch, tests, floors):
    if not floors:
        return []
    command = "bazel coverage --keep_going --build_tests_only -- "
    lines = [
        _COVERAGE % branch,
        _step("coverage", command + " ".join(tests)),
        "      - run: git ls-files >/tmp/sources",
    ]
    for floor in floors:
        suffix = " " + floor.directory if len(floors) > 1 else ""
        lines += _floor_steps(branch, floor, suffix)
    return lines

def _test_steps(tests, no_sanitizers):
    lines = [_step("tests", "bazel test --keep_going -- " + " ".join(tests))]
    for config in ["sanitize", "tsan", "msan"]:
        if config in no_sanitizers:
            reason = no_sanitizers[config].replace("\n", " ")
            lines.append("      # No --config=%s: %s." % (config, reason))
            continue
        lines += [
            "      # With %s." % _SANITIZERS[config],
            _step(
                "tests " + config,
                "bazel test --keep_going --config=%s -- //..." % config,
            ),
        ]
    return lines

def _refuse_unknown(argument, given, known):
    for name, reason in given.items():
        if name not in known:
            fail("`%s` of shared_files() names %s, which is none of %s" % (
                argument,
                name,
                sorted(known),
            ))
        if not reason:
            fail("`%s` of shared_files() gives no reason for %s" % (
                argument,
                name,
            ))

def shared_files(
        name,
        coverage,
        agents = ":agents",
        branch = "main",
        cron = "0 13 * * *",
        nightly = None,
        tests = ["//..."],
        coverage_tests = ["//..."],
        no_sanitizers = {},
        steps = {},
        without = {}):
    """Makes the project's files of settings, and keeps its copies of them.

    `:NAME_test` fails unless each copy is what the pinned bedrock makes.
    `bazel run //:NAME_update -- "$PWD"`, at the root of the project, makes them
    so, and AGENTS.md too. Run it after each move of the pin. Where Bazel runs
    on another machine, build `:NAME` and copy all of NAME.files/ to the root.

    bedrock.bazelrc has the flags. The project's .bazelrc begins with
    `import %workspace%/bedrock.bazelrc`, and has the lines that only this
    project needs after it: of two that disagree the last wins.

    Args:
      name: the target's name.
      coverage: a list of coverage_floor(): what CI measures. Empty only where
        there is no code.
      agents: the agents_page() of the project, or None.
      branch: the branch that pull requests are for.
      cron: when CI saves the machine that the pull requests start from.
      nightly: when CI runs the tests with the tag `manual`, if it does.
      tests: what CI tests in the plain build.
      coverage_tests: the tests that CI measures the coverage of.
      no_sanitizers: the configurations `sanitize`, `tsan` and `msan` that CI
        does not test, each with its reason.
      steps: more steps of CI, each `"NAME": "COMMAND"`. One that fails is
        reported under its name. Join two commands with `&&`.
      without: the files that the project has its own of, each with its reason.
    """

    # Not bedrock.bazelrc: the .bazelrc can take back any line of it.
    known = [copy for copy in _EXACT if copy != "bedrock.bazelrc"]
    _refuse_unknown("without", without, known + _TEMPLATES.keys())
    _refuse_unknown("no_sanitizers", no_sanitizers, _SANITIZERS.keys())
    sources = dict(_TEMPLATES)
    if native.repo_name() != Label("//:BUILD.bazel").repo_name:
        sources.update(_EXACT)
    substitutions = {
        "%{branch}": branch,
        "%{cron}": cron,
        "%{key}": _KEY,
        "%{nightly}": "" if nightly == None else _NIGHTLY
            .replace("%{nightly_cron}", nightly)
            .replace("%{key}", _KEY),
        "%{steps}\n": "".join([
            _project_step(step, command) + "\n"
            for step, command in steps.items()
        ]),
        "%{tests}": "\n".join(
            _test_steps(tests, no_sanitizers) +
            _coverage_steps(branch, coverage_tests, coverage),
        ),
    }
    package = native.package_name()
    top = package + "/" if package else ""
    copies = [copy for copy in sources if copy not in without]
    templates = {copy: Label(sources[copy]) for copy in copies}
    if agents:
        # Its own test compares it (agents_page).
        templates["AGENTS.md"] = agents
    files = {}
    for copy, template in templates.items():
        target = "%s_%s" % (name, copy.rpartition("/")[2].strip("."))
        _made(
            name = target,
            out = "%s.files/%s" % (name, copy),
            substitutions = substitutions if copy in _TEMPLATES else {},
            template = template,
        )
        files[copy] = target
    native.filegroup(
        name = name,
        srcs = files.values(),
    )
    update = name + "_update"
    label = "//%s:%s" % (package, update)
    native_test(
        name = name + "_test",
        size = "small",
        timeout = "short",
        src = Label("//groundrules:shared_files"),
        out = name + "_check",
        args = [label, "check"] + [
            "%s%s=$(rootpath :%s)" % (top, copy, files[copy])
            for copy in copies
        ],
        # Not by name: the test says it if one is missing.
        data = files.values() +
               native.glob(copies + [".bazelrc"], allow_empty = True),
    )
    native_binary(
        name = update,
        src = Label("//groundrules:shared_files"),
        out = update + "_program",
        args = [label, "update"] + [
            "%s%s=$(rootpath :%s)" % (top, copy, target)
            for copy, target in files.items()
        ],
        data = files.values(),
    )
