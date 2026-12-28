# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What debian_files takes of targets of other shapes than a package set."""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")
load(":debian_packages.bzl", "debian_files")

def _joins_impl(ctx):
    env = analysistest.begin(ctx)
    joined = [
        file.basename
        for action in analysistest.target_actions(env)
        if action.mnemonic == "DebianJoin"
        for file in action.inputs.to_list()
        if file.basename in ctx.attr.of
    ]
    asserts.equals(env, ctx.attr.joins, joined)
    return analysistest.end(env)

_joins_test = analysistest.make(_joins_impl, attrs = {
    "joins": attr.string_list(doc = "The tars that are joined."),
    "of": attr.string_list(doc = "All tars there are."),
})

def _refuses_impl(ctx):
    env = analysistest.begin(ctx)
    asserts.expect_failure(env, "leave mergedusr out")
    return analysistest.end(env)

_refuses_test = analysistest.make(_refuses_impl, expect_failure = True)

def debian_packages_test_suite(name):
    """Declares the tests, and a test_suite `name`."""

    # None of these is built: the tests look at the steps alone.
    fixture = {"tags": ["manual"], "testonly": True}

    # As deb_postfix of rules_distroless, for a package and for one with
    # mergedusr.
    for package, cmd in {
        "postfixed": "false",
        "merged": "false --confirmation",
    }.items():
        native.genrule(
            name = "%s_%s" % (name, package),
            srcs = [package + ".data.tar"],
            outs = ["%s_%s/content.tar.gz" % (name, package)],
            cmd = cmd,
            **fixture
        )

    # A tar that a rule of a module makes itself, from another.
    native.genrule(
        name = name + "_made",
        srcs = ["unfiltered.tar"],
        outs = ["filtered.tar"],
        cmd = "false",
        **fixture
    )
    native.filegroup(
        name = name + "_mixed",
        srcs = [
            ":%s_postfixed" % name,
            ":%s_made" % name,
            "overlay.tar",
        ],
        **fixture
    )

    # The one that is refused is not the first.
    native.filegroup(
        name = name + "_with_merged",
        srcs = [
            ":%s_postfixed" % name,
            ":%s_merged" % name,
        ],
        **fixture
    )
    for packages in ["mixed", "with_merged"]:
        debian_files(
            name = "%s_%s_files" % (name, packages),
            packages = ":%s_%s" % (name, packages),
            **fixture
        )
    _joins_test(
        name = name + "_joins",
        size = "small",
        joins = ["postfixed.data.tar", "filtered.tar", "overlay.tar"],
        of = [
            "content.tar.gz",
            "filtered.tar",
            "overlay.tar",
            "postfixed.data.tar",
            "unfiltered.tar",
        ],
        target_under_test = ":%s_mixed_files" % name,
    )
    _refuses_test(
        name = name + "_refuses",
        size = "small",
        target_under_test = ":%s_with_merged_files" % name,
    )
    native.test_suite(
        name = name,
        tests = [name + "_joins", name + "_refuses"],
    )
