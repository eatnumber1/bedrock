# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test that can ask how much a thread has computed (work_count.h)."""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("//tools/build_settings:host_only.bzl", "NOT_SANITIZER_COMPATIBLE")

def _counted_impl(settings, _attr):
    return {
        "//command_line_option:copt": settings["//command_line_option:copt"] +
                                      ["-fsanitize-coverage=trace-pc-guard"],
        # Asserts are no work of a release.
        "//command_line_option:compilation_mode": "opt",
    }

_counted = transition(
    implementation = _counted_impl,
    inputs = ["//command_line_option:copt"],
    outputs = [
        "//command_line_option:copt",
        "//command_line_option:compilation_mode",
    ],
)

def _work_count_test_impl(ctx):
    binary = ctx.executable.binary
    out = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.run(
        executable = ctx.executable._copy_file,
        inputs = [binary],
        outputs = [out],
        arguments = [binary.path, out.path],
        mnemonic = "CopyCountedTest",
    )
    given = ctx.attr.binary
    return [
        DefaultInfo(
            executable = out,
            runfiles = given[DefaultInfo].default_runfiles,
        ),
        given[RunEnvironmentInfo],
    ]

_work_count_test = rule(
    implementation = _work_count_test_impl,
    test = True,
    cfg = _counted,
    attrs = {
        "binary": attr.label(
            mandatory = True,
            executable = True,
            cfg = "target",
        ),
        "_copy_file": attr.label(
            default = Label("//tools/copy_file"),
            executable = True,
            cfg = "exec",
        ),
    },
)

# What is of a test and not of its program.
_OF_THE_TEST = [
    "args",
    "exec_properties",
    "flaky",
    "local",
    "shard_count",
    "tags",
    "visibility",
]

def work_count_test(name, deps, size = "small", timeout = "short", **kwargs):
    """A cc_test in which all but libc and the C++ library counts its blocks.

    It is the program itself that is built once more with the counting, so use
    it for a test of how much work something is, and not for others. A coverage
    run does not see what it runs.

    Args:
      name: the test's name.
      deps: the cc_test's. work_count.h is added.
      size: the test's.
      timeout: the test's.
      **kwargs: the cc_test's, but for target_compatible_with.
    """
    of_the_test = {
        attribute: kwargs.pop(attribute)
        for attribute in _OF_THE_TEST
        if attribute in kwargs
    }
    cc_test(
        name = name + "_binary",
        size = size,
        timeout = timeout,
        # It counts nothing where the test below does not build it.
        tags = ["manual"],
        target_compatible_with = NOT_SANITIZER_COMPATIBLE,
        deps = deps + [str(Label("//bedrock/testonly:work_count"))],
        **kwargs
    )
    _work_count_test(
        name = name,
        size = size,
        timeout = timeout,
        binary = ":" + name + "_binary",
        target_compatible_with = NOT_SANITIZER_COMPATIBLE,
        **of_the_test
    )
