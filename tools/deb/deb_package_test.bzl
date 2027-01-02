# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What deb_package refuses."""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")
load(":deb.bzl", "deb_package")

def _refuses_impl(ctx):
    env = analysistest.begin(ctx)
    asserts.expect_failure(env, ctx.attr.says)
    return analysistest.end(env)

_refuses_test = analysistest.make(
    _refuses_impl,
    attrs = {"says": attr.string(doc = "What the rule fails with.")},
    expect_failure = True,
)

def deb_package_tests():
    """Defines the tests."""
    native.filegroup(
        name = "two_files",
        srcs = ["testdata/example.conf", "testdata/program.txt"],
    )
    for name, says, changes in [
        (
            "two_files_at_a_path",
            "is 2 files; fix: name a target of one",
            {"files": {":two_files": "/a"}},
        ),
        (
            "an_empty_field",
            "has an empty Package; fix: give it a text",
            {"package": ""},
        ),
    ]:
        deb_package(
            name = name,
            testonly = True,
            **({
                "architecture": "all",
                "description": "a package that cannot be",
                "maintainer": "Some Body <somebody@example.com>",
                "package": "refused",
                "tags": ["manual"],
                "version": "1",
            } | changes)
        )
        _refuses_test(
            name = "refuses_%s_test" % name,
            size = "small",
            timeout = "short",
            says = says,
            target_under_test = ":" + name,
        )
