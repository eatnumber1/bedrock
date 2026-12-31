# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""No program that a guest test runs on the host has ThreadSanitizer in it.

About one executor of BuildBuddy in 40 randomizes addresses more than
ThreadSanitizer can bear, and a program with it dies there at its start
(unsanitized.bzl). The programs are not a list kept here: they are what the
test declares, so a new one is looked at when a test first gets it.
"""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")

_Programs = provider(
    doc = "What a target and the programs it declares are built of.",
    fields = {
        "instrumented": "a depset: the targets below it, itself included, " +
                        "with a C++ action that has ThreadSanitizer",
        "programs": "for a test: {label of a program it declares: the " +
                    "`instrumented` of it, as a list}",
    },
)

# The attributes of a guest test (cc's `data`, host_sh_test's others) that hold
# what it runs or reads on the host. What the guest runs is in files of its
# images, which are no programs of the host.
_HOST_ATTRIBUTES = ["data", "srcs", "_launcher", "_tools"]

def _targets(value):
    if type(value) == "Target":
        return [value]
    if type(value) == "list":
        return [v for v in value if type(v) == "Target"]
    if type(value) == "dict":
        return [k for k in value.keys() if type(k) == "Target"]
    return []

def _instrumented_action(action):
    return (action.mnemonic in ["CppCompile", "CppLink"] and
            action.argv != None and
            "-fsanitize=thread" in action.argv)

def _programs_impl(target, ctx):
    own = []
    if [a for a in target.actions if _instrumented_action(a)]:
        own = [str(target.label)]
    below = [
        dep[_Programs].instrumented
        for name in dir(ctx.rule.attr)
        for dep in _targets(getattr(ctx.rule.attr, name))
        if _Programs in dep
    ]
    programs = {}
    for name in _HOST_ATTRIBUTES:
        for dep in _targets(getattr(ctx.rule.attr, name, None)):
            # The directory of the host tools is no program; its files are.
            program = (name == "_tools" or
                       dep[DefaultInfo].files_to_run.executable != None)
            if program and _Programs in dep:
                programs[str(dep.label)] = dep[_Programs].instrumented.to_list()
    return [_Programs(
        instrumented = depset(own, transitive = below),
        programs = programs,
    )]

_programs = aspect(implementation = _programs_impl, attr_aspects = ["*"])

def _host_programs_impl(ctx):
    env = analysistest.begin(ctx)
    programs = analysistest.target_under_test(env)[_Programs].programs
    for expected in ctx.attr.expected:
        asserts.true(
            env,
            [p for p in programs if p.endswith(expected)],
            "the test does not see its program %s" % expected,
        )
    for program, instrumented in sorted(programs.items()):
        asserts.equals(
            env,
            [],
            sorted(instrumented),
            "%s runs beside a guest, built with ThreadSanitizer" % program,
        )
    return analysistest.end(env)

_host_programs_test = analysistest.make(
    _host_programs_impl,
    attrs = {"expected": attr.string_list(mandatory = True)},
    extra_target_under_test_aspects = [_programs],
    # .bazelrc's `--copt` and `--linkopt` of every build and then of
    # build:tsan: analysistest replaces the lists, and without
    # --fatal-warnings the source checks refuse the link actions.
    config_settings = {
        "//command_line_option:copt": [
            "-D_FILE_OFFSET_BITS=64",
            "-O2",
            "-fsanitize=thread",
        ],
        "//command_line_option:linkopt": [
            "-Wl,--fatal-warnings",
            "-fsanitize=thread",
            "-fsanitize-link-c++-runtime",
        ],
        str(Label("//tools/build_settings:sanitizer")): "tsan",
    },
)

def host_programs_test(name, target_under_test, expected):
    """The host programs of the guest test `target_under_test` under TSan.

    Args:
        name: the test's name.
        target_under_test: a guest test.
        expected: ends of labels of programs that it has to be seen to have.
    """
    _host_programs_test(
        name = name,
        size = "small",
        timeout = "short",
        target_under_test = target_under_test,
        expected = expected,
    )
