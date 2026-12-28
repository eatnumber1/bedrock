# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test of which files the aspect of defs.bzl reads."""

load(":defs.bzl", "SourceChecksInfo", "source_checks")

def _source_checks_read_impl(ctx):
    target = ctx.attr.target
    files = [file.path for file in target[SourceChecksInfo].files]
    if files != ctx.attr.files:
        fail("%s: the checks read %s, expected %s" %
             (target.label, files, ctx.attr.files))

    # What Bazel makes with the target although nobody asks for it.
    made = [
        file.owner
        for file in target[OutputGroupInfo]._validation.to_list()
    ]
    expected = [each.label for each in ctx.attr.checked]
    missing = [label for label in expected if label not in made]
    if missing or (made and not expected):
        fail("%s: the sources of %s are checked with it, expected %s" %
             (target.label, made, expected))
    return []

source_checks_read = rule(
    doc = "Builds only if the checks read what is given here of `target`.",
    implementation = _source_checks_read_impl,
    attrs = {
        "checked": attr.label_list(
            doc = "Targets whose sources are checked when `target` is built, " +
                  "or none if nothing is.",
        ),
        "files": attr.string_list(
            doc = "All that is read of `target` itself.",
        ),
        "target": attr.label(mandatory = True, aspects = [source_checks]),
    },
)
