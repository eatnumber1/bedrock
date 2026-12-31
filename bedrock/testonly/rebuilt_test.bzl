# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test whose program is built with other flags than the invocation's."""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("//tools/build_settings:host_only.bzl", "NOT_SANITIZER_COMPATIBLE")

def _impl(ctx):
    binary = ctx.executable.binary
    out = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.run(
        executable = ctx.executable._copy_file,
        inputs = [binary],
        outputs = [out],
        arguments = [binary.path, out.path],
        mnemonic = "CopyRebuiltTest",
    )
    given = ctx.attr.binary
    return [
        DefaultInfo(
            executable = out,
            runfiles = given[DefaultInfo].default_runfiles,
        ),
        given[RunEnvironmentInfo],
    ]

def rebuilt_test_rule(cfg):
    """The rule of a rebuilt_test, to be kept in a global variable.

    Args:
      cfg: the transition that sets the flags.
    """
    return rule(
        implementation = _impl,
        test = True,
        cfg = cfg,
        attrs = {
            "binary": attr.label(
                mandatory = True,
                executable = True,
                cfg = "target",
            ),
            "data": attr.label_list(
                allow_files = True,
                doc = "The binary's too: what a $(rootpath) in args names.",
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

def rebuilt_test(
        name,
        test_rule,
        size = "small",
        timeout = "short",
        compatible_with = NOT_SANITIZER_COMPATIBLE,
        **kwargs):
    """A cc_test whose program is built with the flags of `test_rule`.

    Args:
      name: the test's name.
      test_rule: what rebuilt_test_rule returned.
      size: the test's.
      timeout: the test's.
      compatible_with: the target_compatible_with of both.
      **kwargs: the cc_test's.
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
        # It has the wrong flags where the test below does not build it.
        tags = ["manual"],
        target_compatible_with = compatible_with,
        **kwargs
    )
    test_rule(
        name = name,
        size = size,
        timeout = timeout,
        binary = ":" + name + "_binary",
        data = kwargs.get("data", []),
        target_compatible_with = compatible_with,
        **of_the_test
    )
