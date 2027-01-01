# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test of //checks:own_user.bzl."""

load("//checks:own_user.bzl", "refused_users")

_RefusedInfo = provider(
    "What refused_users says of a target.",
    fields = ["refused"],
)

def _refused_impl(target, ctx):
    # What the target would be refused for if it were not manual.
    return [_RefusedInfo(refused = refused_users(
        target.label,
        [],
        ctx.rule.attr.exec_properties,
    ))]

_refused = aspect(implementation = _refused_impl)

def _users_refused_impl(ctx):
    refused = ctx.attr.target[_RefusedInfo].refused
    names = [sentence.split(" ")[2] for sentence in refused]
    if names != ctx.attr.names:
        fail("%s: refused for %s, expected %s" %
             (ctx.attr.target.label, refused, ctx.attr.names))
    return []

users_refused = rule(
    doc = "Builds only if `target` is refused for its properties `names`.",
    implementation = _users_refused_impl,
    attrs = {
        "names": attr.string_list(),
        "target": attr.label(mandatory = True, aspects = [_refused]),
    },
)
