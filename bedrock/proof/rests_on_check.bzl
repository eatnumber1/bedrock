# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test of rests_on.bzl: a wrong list fails the build."""

load(":rests_on.bzl", "RestsOnInfo")

def _impl(ctx):
    package = "//%s:" % ctx.label.package
    expected = [package + line for line in ctx.attr.expected]
    lines = ctx.attr.list[RestsOnInfo].lines
    if sorted(lines) != sorted(expected):
        fail("%s has %s, not %s" % (ctx.attr.list.label, lines, expected))

# A build check, not a test: Bazel's own test of a rule (analysistest) runs a
# script of the host's shell.
rests_on_check = rule(
    implementation = _impl,
    attrs = {
        "expected": attr.string_list(
            doc = "The lines, in any order, each without the package.",
        ),
        "list": attr.label(providers = [RestsOnInfo]),
    },
)
