# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test of what //checks:wraps.bzl reads of a target."""

load("//checks:defs.bzl", "SourceChecksInfo", "source_checks")

def _wraps_seen_impl(ctx):
    seen = sorted(ctx.attr.target[SourceChecksInfo].wraps.to_list())
    if seen != ctx.attr.wraps:
        fail("%s: wraps with %s, expected %s" %
             (ctx.attr.target.label, seen, ctx.attr.wraps))
    return []

wraps_seen = rule(
    doc = "Builds only if a program that links `target` wraps by `wraps`.",
    implementation = _wraps_seen_impl,
    attrs = {
        "target": attr.label(mandatory = True, aspects = [source_checks]),
        "wraps": attr.string_list(),
    },
)
