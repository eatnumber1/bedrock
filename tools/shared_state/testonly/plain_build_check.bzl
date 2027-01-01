# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test that the facts are of the plain build under each sanitizer."""

load("@bazel_skylib//rules:common_settings.bzl", "BuildSettingInfo")
load("//tools/shared_state:plain_build.bzl", "is_of_sanitizer")

_COPT = "//command_line_option:copt"
_LINKOPT = "//command_line_option:linkopt"
_MALLOC = "//command_line_option:custom_malloc"
_SANITIZER = "//tools/build_settings:sanitizer"

# The flags of each, and its C++ library.
_SANITIZERS = {
    "asan": (["-fsanitize=address", "-DADDRESS_SANITIZER"], None),
    "msan": (
        ["-fsanitize=memory", "-DMEMORY_SANITIZER"],
        "@bazel_tools//tools/cpp:malloc",
    ),
    # The second is no flag of bedrock's .bazelrc.
    "ubsan": (["-fsanitize=undefined", "-fsanitize=nullability"], None),
}

def _sanitized_impl(settings, _attr):
    return {
        name: {
            _COPT: settings[_COPT] + flags,
            _LINKOPT: settings[_LINKOPT] + flags[:1],
            _MALLOC: library,
            _SANITIZER: name,
        }
        for name, (flags, library) in _SANITIZERS.items()
    }

_sanitized = transition(
    implementation = _sanitized_impl,
    inputs = [_COPT, _LINKOPT],
    outputs = [_COPT, _LINKOPT, _MALLOC, _SANITIZER],
)

_BuiltWith = provider(
    "What the build of a program is told for a sanitizer.",
    fields = {"found": "A list of words, empty in the plain build."},
)

def _built_with_impl(_target, ctx):
    below = getattr(ctx.rule.attr, "program", None)
    if below:
        return [below[_BuiltWith]]
    cpp = ctx.fragments.cpp
    return [_BuiltWith(found = [
        flag
        for flag in cpp.copts + cpp.linkopts
        if is_of_sanitizer(flag)
    ] + [
        str(each)
        for each in [cpp.custom_malloc, ctx.attr._sanitizer[BuildSettingInfo].value]
        if each
    ])]

_built_with = aspect(
    implementation = _built_with_impl,
    attr_aspects = ["program"],
    attrs = {"_sanitizer": attr.label(default = _SANITIZER)},
    fragments = ["cpp"],
)

def _impl(ctx):
    for name, facts in ctx.split_attr.facts.items():
        # Else the check would find nothing because there is nothing.
        if not ctx.split_attr.program[name][_BuiltWith].found:
            fail("%s: the program is not built with %s" % (ctx.label, name))
        found = facts[_BuiltWith].found
        if found:
            fail("%s: the facts are of a build with %s" % (
                ctx.label,
                " ".join(found),
            ))

# A build check, as parts_check.bzl's.
plain_build_check = rule(
    implementation = _impl,
    attrs = {
        "facts": attr.label(
            doc = "The facts of `program`, which a shared_state_test reads.",
            aspects = [_built_with],
            cfg = _sanitized,
        ),
        "program": attr.label(aspects = [_built_with], cfg = _sanitized),
    },
)
