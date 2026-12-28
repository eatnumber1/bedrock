# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Analysis regression: what a target asks its executor for.

qemu_test and qemu_cc_test give every guest test target (the QEMU sh_test and
the UML cc_test) the exec property GUEST_TEST_EXEC_PROPERTIES (qemu_test.bzl).
Without it a remote executor SIGKILLs a test that times out, and
uml_time_travel_host never writes its report. Same shape as
block_size_env_test.bzl.
"""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")

_Guest = provider(fields = ["exec_properties"])

def _guest_impl(target, ctx):
    return [_Guest(exec_properties = ctx.rule.attr.exec_properties)]

_guest = aspect(implementation = _guest_impl)

def _impl(ctx):
    env = analysistest.begin(ctx)
    guest = analysistest.target_under_test(env)[_Guest]
    asserts.equals(
        env,
        ctx.attr.expected,
        dict(guest.exec_properties),
    )
    return analysistest.end(env)

_exec_properties_test = analysistest.make(
    _impl,
    attrs = {"expected": attr.string_dict(mandatory = True)},
    extra_target_under_test_aspects = [_guest],
)

def exec_properties_test(
        name,
        target,
        expected = {"termination-grace-period": "20s"}):
    """Pins the exec properties of `target`, a guest test if none are given."""
    _exec_properties_test(
        name = name,
        size = "small",
        timeout = "short",
        expected = expected,
        target_under_test = target,
    )
