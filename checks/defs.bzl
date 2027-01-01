# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The aspect that runs the checks of this directory on a project's targets.

A project turns it on in its .bazelrc (README.md, "The checks of the sources").
Each target that a command builds, and each that it depends on, then has a step
that fails for a file that a check refuses. A target that uses a program of the
machine (host_programs.bzl), or whose flags let a warning pass
(compile_flags.bzl), or that links what may not be shipped
(linked_licenses.bzl), or that asks for CPUs in a way that BuildBuddy passes
over (remote_cpus.bzl), or that can change the inputs of other actions there
(own_user.bzl), is refused before that. A program that is linked with
`-Wl,--wrap` has a step of its own (wraps.bzl). README.md says what is not read.
"""

load(":compile_flags.bzl", "refused_flags")
load(
    ":host_programs.bzl",
    "HostPrograms",
    "host_programs",
    "refused_host_programs",
)
load(":linked_licenses.bzl", "Licenses", "linked_labels", "refused_links")
load(":names_flag.bzl", "Names")
load(":own_user.bzl", "refused_users")
load(":remote_cpus.bzl", "refused_cpus")
load(":wraps.bzl", "WRAPPING_ATTRIBUTES", "check_wraps", "wrap_flags")

SourceChecksInfo = provider(
    "What the checks read of a target.",
    fields = {
        "files": "a list of the target's own C and C++ files",
        "stamps": "a depset of what the steps make that check the target and " +
                  "all that it depends on",
        "wraps": "a depset of the linkopts with which a program that links " +
                 "the target wraps functions",
    },
)

_ATTRIBUTES = ("srcs", "hdrs", "textual_hdrs")

# As IsReadByChecks (source_checks.h).
_EXTENSIONS = ("c", "cc", "h")

def _own_files(target, ctx):
    """The files that the checks read of `target`."""
    if target.label.repo_name:
        return []
    files = []
    for name in _ATTRIBUTES:
        for file in getattr(ctx.rule.files, name, []):
            # Neither what a step made nor what another repository has.
            if (file.is_source and not file.owner.repo_name and
                file.extension in _EXTENSIONS):
                files.append(file)
    return files

def _check(ctx, files):
    """The file that a step makes if nothing of `files` is refused."""
    stamp = ctx.actions.declare_file(ctx.label.name + ".source_checks")
    arguments = ctx.actions.args()
    arguments.add(ctx.file._exceptions, format = "--exceptions=%s")
    if ctx.rule.kind == "cc_library":
        arguments.add(str(ctx.label), format = "--library=%s")
    arguments.add(stamp, format = "--stamp=%s")
    arguments.add_all(files)
    ctx.actions.run(
        executable = ctx.executable._source_checks,
        arguments = [arguments],
        inputs = files + [ctx.file._exceptions],
        outputs = [stamp],
        mnemonic = "SourceChecks",
        progress_message = "Checking the sources of %{label}",
    )
    return stamp

def _stamps_below(ctx):
    """The `stamps` of each target that this one depends on."""
    stamps = []
    for name in dir(ctx.rule.attr):
        # An analysis test (bazel_skylib's analysistest) reads how its target
        # would be built, often with flags that no build has. The steps would
        # really build it.
        if name == "target_under_test":
            continue
        value = getattr(ctx.rule.attr, name)
        if type(value) == "dict":
            value = value.keys() + value.values()
        for each in value if type(value) == "list" else [value]:
            if type(each) == "Target" and SourceChecksInfo in each:
                stamps.append(each[SourceChecksInfo].stamps)
    return stamps

def _targets_of(ctx, name):
    """The targets of the attribute `name`, if it is a list."""
    value = getattr(ctx.rule.attr, name, None)
    return value if type(value) == "list" else []

def _source_checks_impl(target, ctx):
    refused = refused_host_programs(
        target.label,
        ctx.rule.attr.tags,
        target[HostPrograms],
        ctx.attr._host_programs_allowed[Names].names,
    ) + refused_flags(target, ctx) + refused_links(
        target,
        ctx,
        ctx.attr._licenses[Licenses],
        ctx.attr._not_shipped[Names].names,
    ) + refused_cpus(
        target.label,
        ctx.rule.attr.tags,
        getattr(ctx.rule.attr, "exec_properties", {}),
    ) + refused_users(
        target.label,
        ctx.rule.attr.tags,
        getattr(ctx.rule.attr, "exec_properties", {}),
    )
    if refused:
        fail("\n".join(refused))
    files = _own_files(target, ctx)
    wraps = wrap_flags(ctx, [
        each[SourceChecksInfo].wraps
        for name in WRAPPING_ATTRIBUTES
        for each in _targets_of(ctx, name)
        if SourceChecksInfo in each
    ])
    stamps = depset(
        ([_check(ctx, files)] if files else []) +
        check_wraps(target, ctx, wraps),
        transitive = _stamps_below(ctx),
    )
    return [
        SourceChecksInfo(files = files, stamps = stamps, wraps = wraps),
        # Made with every target that is built, and nobody has to ask for it.
        OutputGroupInfo(_validation = stamps),
    ]

source_checks = aspect(
    doc = "Fails a target with a C or C++ file that a check refuses, or that " +
          "uses a program of the host, whose flags let a warning pass, that " +
          "links what may not be shipped, or that asks for CPUs in a way " +
          "that BuildBuddy passes over.",
    implementation = _source_checks_impl,
    # `bazel test --build_tests_only` names only the tests: their libraries are
    # reached from them.
    attr_aspects = ["*"],
    attrs = {
        "_exceptions": attr.label(
            default = "//checks:exceptions",
            allow_single_file = True,
        ),
        "_host_programs_allowed": attr.label(
            default = "//checks:host_programs_allowed",
        ),
        "_licenses": attr.label(default = "//checks:licenses"),
        "_nm": attr.label(
            default = "@llvm_release//:bin/llvm-nm",
            allow_single_file = True,
            executable = True,
            cfg = "exec",
        ),
        "_nm_files": attr.label(
            default = "@llvm_release//:llvm-nm",
            cfg = "exec",
        ),
        "_not_shipped": attr.label(default = "//checks:not_shipped"),
        "_source_checks": attr.label(
            default = "//checks:source_checks",
            executable = True,
            cfg = "exec",
        ),
        "_uncounted_wraps": attr.label(default = "//checks:uncounted_wraps"),
        "_wrap_binds": attr.label(
            default = "//checks:wrap_binds",
            executable = True,
            cfg = "exec",
        ),
    },
    provides = [SourceChecksInfo],
    requires = [host_programs, linked_labels],
)
