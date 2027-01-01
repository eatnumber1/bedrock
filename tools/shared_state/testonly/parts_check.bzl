# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test of what shared_state_test refuses in what a program links."""

load("//tools/shared_state:plain_build.bzl", "plain_build")
load("//tools/shared_state:shared_state.bzl", "facts_aspect", "refused_parts")

def _impl(ctx):
    refused = refused_parts(ctx.attr.program, ctx.attr.not_read)
    start = "//%s:%s links " % (ctx.label.package, ctx.attr.program.label.name)
    refused = [
        each.removeprefix(start).split("; fix: ")[0]
            .replace("@@//%s:" % ctx.label.package, ":")
        for each in refused
    ]
    if refused != ctx.attr.expected:
        fail("%s: refused is\n%s\nand not\n%s" % (
            ctx.label,
            "\n".join(refused),
            "\n".join(ctx.attr.expected),
        ))

# A build check, not a test: Bazel's own test of a rule (analysistest) runs a
# script of the host's shell.
parts_check = rule(
    implementation = _impl,
    cfg = plain_build,
    attrs = {
        "expected": attr.string_list(doc = "The refusals, but for what all have."),
        "not_read": attr.string_list(doc = "As shared_state_test's."),
        "program": attr.label(aspects = [facts_aspect]),
    },
)
