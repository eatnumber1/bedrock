# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Analysis tests of coverage.bzl: the binaries a guest test reports on.

A daemon or a program a guest ran that is missing here is read as not covered,
with nothing said; the wrong build of the daemon gives numbers of code that
did not run.
"""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")

_ObjectsInfo = provider(
    doc = "The binaries a test gives to run_qemu's coverage step.",
    fields = {
        "named": "the labels its arguments name after --cov-object",
        "data": "the labels of its data",
    },
)

def _label(label):
    """`label` with the form of a label written in a BUILD file."""
    return str(label).removeprefix("@@").removeprefix("@")

def _objects_impl(_target, ctx):
    args = ctx.rule.attr.args
    named = [
        args[i + 1].removeprefix("$(rootpath ").removesuffix(")")
        for i in range(len(args) - 1)
        if args[i] == "--cov-object"
    ]
    return [_ObjectsInfo(
        named = [_label(ctx.label.relative(name)) for name in named],
        data = [_label(data.label) for data in ctx.rule.attr.data],
    )]

_objects = aspect(implementation = _objects_impl)

def _coverage_objects_impl(ctx):
    env = analysistest.begin(ctx)
    info = analysistest.target_under_test(env)[_ObjectsInfo]
    asserts.equals(
        env,
        sorted([_label(label) for label in ctx.attr.objects]),
        sorted(info.named),
    )
    asserts.equals(
        env,
        [],
        [o for o in info.named if o not in info.data],
        "named, but not in the test's data",
    )
    return analysistest.end(env)

_coverage_objects_test = analysistest.make(
    _coverage_objects_impl,
    attrs = {"objects": attr.string_list(mandatory = True)},
    config_settings = {"//command_line_option:collect_code_coverage": True},
    extra_target_under_test_aspects = [_objects],
)

def coverage_objects_test(name, objects, **kwargs):
    """`target_under_test`, analysed as under `bazel coverage`, names `objects`.

    Args:
        name: the test's name.
        objects: the labels, as the calling package writes them, that it hands
            over, and no others.
        **kwargs: the test's other attributes, target_under_test among them.
    """
    _coverage_objects_test(
        name = name,
        objects = [str(native.package_relative_label(o)) for o in objects],
        **kwargs
    )
