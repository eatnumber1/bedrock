# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The tests of what //checks:wraps.bzl reads of a target, and when."""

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

def _with_malloc_impl(_settings, attr):
    return {"//command_line_option:custom_malloc": attr.custom_malloc}

_with_malloc = transition(
    implementation = _with_malloc_impl,
    inputs = [],
    outputs = ["//command_line_option:custom_malloc"],
)

def _wraps_checked_impl(ctx):
    checked = any([
        stamp.basename == ctx.attr.program[0].label.name + ".wrap_binds"
        for stamp in ctx.attr.program[0][SourceChecksInfo].stamps.to_list()
    ])
    if checked != ctx.attr.checked:
        fail("%s with the malloc %s: checked is %s" %
             (ctx.attr.program[0].label, ctx.attr.custom_malloc, checked))
    return []

wraps_checked = rule(
    doc = "Builds only if the wraps of `program`, linked with " +
          "--custom_malloc, are checked as `checked` says.",
    implementation = _wraps_checked_impl,
    attrs = {
        "checked": attr.bool(mandatory = True),
        "custom_malloc": attr.label(),
        "program": attr.label(
            mandatory = True,
            aspects = [source_checks],
            cfg = _with_malloc,
        ),
    },
)

looks_at = rule(
    doc = "Reads how `target_under_test` is made and builds nothing of it, " +
          "as an analysis test of bazel_skylib does.",
    implementation = lambda ctx: [],
    attrs = {"target_under_test": attr.label(mandatory = True)},
)

def _nothing_checked_impl(ctx):
    stamps = ctx.attr.target[SourceChecksInfo].stamps.to_list()
    if stamps:
        fail("%s: has the steps %s, expected none" %
             (ctx.attr.target.label, [stamp.basename for stamp in stamps][:3]))
    return []

nothing_checked = rule(
    doc = "Builds only if `target` brings no step of a check.",
    implementation = _nothing_checked_impl,
    attrs = {"target": attr.label(mandatory = True, aspects = [source_checks])},
)
