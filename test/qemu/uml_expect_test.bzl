# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Analysis test: the file of expected numbers reaches a UML guest's runner."""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")

_Guest = provider(
    doc = "How a UML test is run.",
    fields = {"args": "its arguments", "data": "the labels of its data"},
)

def _guest_impl(_target, ctx):
    return [_Guest(
        args = ctx.rule.attr.args,
        data = [data.label for data in ctx.rule.attr.data],
    )]

_guest = aspect(implementation = _guest_impl)

def _impl(ctx):
    env = analysistest.begin(ctx)
    guest = analysistest.target_under_test(env)[_Guest]
    expect = ctx.attr.expect.label
    asserts.true(env, "--expect" in guest.args, "the runner gets no --expect")
    asserts.true(env, expect in guest.data, "%s is not in the data" % expect)
    return analysistest.end(env)

uml_expect_test = analysistest.make(
    _impl,
    attrs = {"expect": attr.label(allow_single_file = True, mandatory = True)},
    extra_target_under_test_aspects = [_guest],
)
