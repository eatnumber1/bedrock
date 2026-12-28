# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Analysis regression: a sanitizer leaves a build step's program as it is.

A program that a build step runs is not built with the sanitizer, so the
setting must not reach it either. While it did, STATIC_PROGRAM linked the
program in another way under a sanitizer, and every step that ran it, the
builds of the kernels among them, ran again for each sanitizer.
No proof: this is Starlark, which no prover here reads.
"""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")

_Features = provider(fields = ["features"])

def _features_impl(_target, ctx):
    return [_Features(features = ctx.rule.attr.features)]

_features = aspect(implementation = _features_impl)

def _step_impl(ctx):
    return [ctx.attr.program[_Features]]

_step = rule(
    implementation = _step_impl,
    attrs = {
        "program": attr.label(
            aspects = [_features],
            cfg = "exec",
            mandatory = True,
        ),
    },
)

def _impl(ctx):
    env = analysistest.begin(ctx)
    asserts.true(
        env,
        "fully_static_link" in
        analysistest.target_under_test(env)[_Features].features,
        "a sanitizer changes how a build step's program is linked",
    )
    return analysistest.end(env)

_under_msan_test = analysistest.make(
    _impl,
    config_settings = {
        str(Label("//tools/build_settings:sanitizer")): "msan",
    },
)

def static_program_test(name, program):
    """Checks `program`, which has STATIC_PROGRAM, under a sanitizer."""
    _step(
        name = name + "_step",
        program = program,
        testonly = True,
        tags = ["manual"],
    )
    _under_msan_test(
        name = name,
        size = "small",
        timeout = "short",
        target_under_test = name + "_step",
    )
