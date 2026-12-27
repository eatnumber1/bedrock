# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""An analysis test: the steps of a target run no program of the machine."""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")

def _no_host_shell_impl(ctx):
    env = analysistest.begin(ctx)
    ran = [
        action.argv[0]
        for action in analysistest.target_actions(env)
        if action.argv
    ]
    asserts.true(env, len(ran) > 0, "the target runs nothing")

    # A program of the build has a path below the execution root.
    asserts.equals(
        env,
        [],
        [program for program in ran if program.startswith("/") or "/" not in program],
    )
    return analysistest.end(env)

no_host_shell_test = analysistest.make(_no_host_shell_impl)
