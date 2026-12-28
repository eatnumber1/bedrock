# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The tests of //checks:compile_flags.bzl."""

load(
    "//checks:compile_flags.bzl",
    "compile_problems",
    "exception_problems",
    "header_problems",
    "link_problems",
    "refused_flags",
    "warning_problems",
)

_PROBLEMS = {
    "compile": lambda argv: compile_problems(argv, is_of_the_build = False),
    "exceptions": exception_problems,
    "headers": header_problems,
    "link": link_problems,
    "warnings": warning_problems,
}

def _command_line_judged_impl(ctx):
    problems = _PROBLEMS[ctx.attr.judge](ctx.attr.argv)
    flags = [problem.split(" ")[0] for problem in problems]
    if flags != ctx.attr.lacks:
        fail("%s: %s lacks %s, expected %s" %
             (ctx.label, ctx.attr.argv, flags, ctx.attr.lacks))
    return []

command_line_judged = rule(
    doc = "Builds only if `judge` finds that `argv` lacks the flags `lacks`.",
    implementation = _command_line_judged_impl,
    attrs = {
        "argv": attr.string_list(),
        "judge": attr.string(mandatory = True, values = _PROBLEMS.keys()),
        "lacks": attr.string_list(),
    },
)

_RefusedInfo = provider(
    "What refused_flags says of a target.",
    fields = ["refused"],
)

def _refused_impl(target, ctx):
    # What the target would be refused for if it were not manual.
    return [_RefusedInfo(refused = refused_flags(target, struct(
        bin_dir = ctx.bin_dir,
        rule = struct(attr = struct(tags = [])),
    )))]

_refused = aspect(implementation = _refused_impl)

def _flags_refused_impl(ctx):
    refused = ctx.attr.target[_RefusedInfo].refused
    if len(refused) != len(ctx.attr.says):
        fail("%s: refused for %s, expected %s" %
             (ctx.attr.target.label, refused, ctx.attr.says))
    for sentence, part in zip(refused, ctx.attr.says):
        if part not in sentence:
            fail("%s: %s does not say %s" %
                 (ctx.attr.target.label, sentence, part))
    return []

flags_refused = rule(
    doc = "Builds only if what is wrong with the flags of `target` is `says`.",
    implementation = _flags_refused_impl,
    attrs = {
        "says": attr.string_list(doc = "A part of each sentence, in order."),
        "target": attr.label(mandatory = True, aspects = [_refused]),
    },
)
