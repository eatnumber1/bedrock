# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test that Bazel can skip another test in a build with a sanitizer.

A macro of bedrock says so with a label of @platforms. This module has no such
dependency, so Bazel reports an error here where the label is not bedrock's own.
No proof: this is Starlark, which no prover here reads.
"""

load("@bazel_skylib//lib:unittest.bzl", "analysistest")

def _impl(ctx):
    env = analysistest.begin(ctx)
    return analysistest.end(env)

# Where the other test is skipped this one is too.
skipped_under_sanitizer_test = analysistest.make(
    _impl,
    config_settings = {
        str(Label("@bedrock//tools/build_settings:sanitizer")): "msan",
    },
)
