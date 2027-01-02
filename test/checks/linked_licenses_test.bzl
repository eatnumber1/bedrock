# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The tests of //checks:linked_licenses.bzl."""

load(
    "//checks:linked_licenses.bzl",
    "Licenses",
    "SHARED_LICENSES",
    "license_problem",
    "linked_labels",
    "refused_links",
)

def _license_judged_impl(ctx):
    problem = license_problem(
        ctx.attr.linked,
        ctx.attr.declared or SHARED_LICENSES,
        ctx.attr.exempt,
    ) or ""
    says = ctx.attr.says
    if not problem.startswith(says) or bool(problem) != bool(says):
        fail("%s: %s is refused for '%s', expected '%s'" %
             (ctx.label, ctx.attr.linked, problem, says))
    return []

license_judged = rule(
    doc = "Builds only if the check says `says` of the label `linked`.",
    implementation = _license_judged_impl,
    attrs = {
        "declared": attr.string_dict(
            doc = "Empty for what bedrock declares for every project.",
        ),
        "exempt": attr.string_dict(),
        "linked": attr.string(mandatory = True),
        "says": attr.string(doc = "Its start. Empty if it may be linked."),
    },
)

_RefusedInfo = provider(
    "What refused_links says of a target.",
    fields = ["refused"],
)

def _refused_impl(target, ctx):
    # What the target would be refused for if it were not manual.
    return [_RefusedInfo(refused = refused_links(target, struct(
        bin_dir = ctx.bin_dir,
        rule = struct(
            attr = struct(tags = [], testonly = ctx.rule.attr.testonly),
            kind = ctx.rule.kind,
        ),
    ), ctx.attr._licenses[Licenses], []))]

_refused = aspect(
    implementation = _refused_impl,
    attrs = {"_licenses": attr.label(default = ":licenses")},
    requires = [linked_labels],
)

def _links_refused_impl(ctx):
    refused = ctx.attr.target[_RefusedInfo].refused
    if len(refused) != len(ctx.attr.says):
        fail("%s: refused for %s, expected %s" %
             (ctx.attr.target.label, refused, ctx.attr.says))
    for sentence, part in zip(refused, ctx.attr.says):
        if part not in sentence:
            fail("%s: %s does not say %s" %
                 (ctx.attr.target.label, sentence, part))
    return []

links_refused = rule(
    doc = "Builds only if what is wrong with what `target` links is `says`.",
    implementation = _links_refused_impl,
    attrs = {
        "says": attr.string_list(doc = "A part of each sentence, in order."),
        "target": attr.label(mandatory = True, aspects = [_refused]),
    },
)
