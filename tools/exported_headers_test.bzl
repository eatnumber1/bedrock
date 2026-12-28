# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test of what exported_headers.bzl refuses. What it does is in //test/checks."""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")

def _unknown_header_impl(ctx):
    env = analysistest.begin(ctx)
    asserts.expect_failure(env, "has no header cript_test.h; fix: ")
    return analysistest.end(env)

unknown_header_test = analysistest.make(
    _unknown_header_impl,
    expect_failure = True,
)
