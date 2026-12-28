# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test of //checks:remote_cpus.bzl."""

load("//checks:remote_cpus.bzl", "refused_cpus")

_RefusedInfo = provider(
    "What refused_cpus says of a target.",
    fields = ["refused"],
)

def _refused_impl(target, ctx):
    # What the target would be refused for if it were not manual.
    return [_RefusedInfo(refused = refused_cpus(
        target.label,
        [],
        ctx.rule.attr.exec_properties,
    ))]

_refused = aspect(implementation = _refused_impl)

def _cpus_refused_impl(ctx):
    refused = ctx.attr.target[_RefusedInfo].refused
    names = [sentence.split(" ")[3] for sentence in refused]
    if names != ctx.attr.names:
        fail("%s: refused for %s, expected %s" %
             (ctx.attr.target.label, refused, ctx.attr.names))
    return []

cpus_refused = rule(
    doc = "Builds only if `target` is refused for its properties `names`.",
    implementation = _cpus_refused_impl,
    attrs = {
        "names": attr.string_list(),
        "target": attr.label(mandatory = True, aspects = [_refused]),
    },
)
