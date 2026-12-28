# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The check that no two C++ types that are linked together have one name.

The linker says nothing of it, neither does it with ThinLTO, and the address
sanitizer compares only variables. So everything is compiled once more with
debug information, which names each type with its file, line and size.
"""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("//tools:refusals.bzl", "shared_names_refusal")
load("//tools:style_checks.bzl", "style_builds_of")

_Types = provider(
    "The lists of the types that a target and what it links define.",
    fields = {"lists": "a depset of files"},
)

def _types_impl(target, ctx):
    lists = []
    groups = target[OutputGroupInfo] if OutputGroupInfo in target else None
    objects = [
        file
        for file in getattr(groups, "compilation_outputs", depset()).to_list()
        if file.extension == "o"
    ]
    if objects:
        out = ctx.actions.declare_file(ctx.label.name + ".types")
        args = ctx.actions.args()
        args.add(ctx.file._dwarfdump)
        args.add(out)
        args.add_all(objects)
        ctx.actions.run(
            outputs = [out],
            inputs = objects,
            tools = ctx.files._dwarfdump_files,
            executable = ctx.executable._type_names,
            arguments = [args],
            mnemonic = "TypeNames",
        )
        lists.append(out)
    below = []
    for name in ("deps", "implementation_deps"):
        for dep in getattr(ctx.rule.attr, name, None) or []:
            if _Types in dep:
                below.append(dep[_Types].lists)
    return [_Types(lists = depset(lists, transitive = below))]

_types = aspect(
    implementation = _types_impl,
    attr_aspects = ["deps", "implementation_deps"],
    attrs = {
        "_dwarfdump": attr.label(
            default = "@llvm_release//:bin/llvm-dwarfdump",
            allow_single_file = True,
            cfg = "exec",
        ),
        # The program, what starts it and the libraries that it loads.
        "_dwarfdump_files": attr.label(
            default = "@llvm_release//:llvm-dwarfdump",
            cfg = "exec",
        ),
        "_type_names": attr.label(
            default = "//tools/type_names",
            executable = True,
            cfg = "exec",
        ),
    },
)

def _debug_impl(settings, _attr):
    return {"//command_line_option:copt": settings["//command_line_option:copt"] +
                                          ["-g", "-fstandalone-debug"]}

_debug = transition(
    implementation = _debug_impl,
    inputs = ["//command_line_option:copt"],
    outputs = ["//command_line_option:copt"],
)

def _type_lists_impl(ctx):
    lists = depset(transitive = [
        target[_Types].lists
        for target in ctx.attr.targets
    ])
    names = ctx.actions.declare_file(ctx.label.name + ".txt")
    ctx.actions.write(names, "".join([
        file.short_path + "\n"
        for file in lists.to_list()
    ]))
    return [DefaultInfo(
        files = depset([names]),
        runfiles = ctx.runfiles([names], transitive_files = lists),
    )]

type_lists = rule(
    doc = "The names of a list for each of `targets` and of what they link, " +
          "a line for each: its types (type_names.h).",
    implementation = _type_lists_impl,
    attrs = {
        "targets": attr.label_list(aspects = [_types], cfg = _debug),
    },
)

def _is_in_plain_build(rule):
    compatible = rule.get("target_compatible_with")
    return not compatible or "" in style_builds_of(str(compatible))

def cc_targets_of(rules):
    """The C++ targets of `rules`, a native.existing_rules(), that the plain
    build has. Of one that it has not, Bazel would skip the whole test."""
    return [
        ":" + target
        for target, rule in rules.items()
        if rule["kind"] in ("cc_binary", "cc_library", "cc_test") and
           _is_in_plain_build(rule)
    ]

def shared_names_test(name, targets = None, **kwargs):
    """Fails if two C++ types of what `targets` link have one name.

    Borrowed libraries among it are read too, and everything is compiled once
    more.

    Args:
      name: the test's name.
      targets: C++ targets that one program may link together. Without it, each
        cc_binary, cc_library and cc_test that the package has above this line,
        but those whose target_compatible_with is not empty in the plain build
        on x86-64, such as one that only --config=asan has. Do not name such a
        one: Bazel skips a test of what it cannot build. The load refuses one of
        this package; of another package it cannot tell.
      **kwargs: for the cc_test.
    """
    rules = native.existing_rules()
    for target in targets or []:
        label = native.package_relative_label(target)
        if (label.repo_name == native.repo_name() and
            label.package == native.package_name() and
            not _is_in_plain_build(rules.get(label.name, {}))):
            fail(shared_names_refusal(name, target))
    type_lists(
        name = name + "_types",
        testonly = True,
        targets = targets or cc_targets_of(rules),
    )
    cc_test(
        name = name,
        size = "small",
        timeout = "short",
        data = [":%s_types" % name],
        env = {"TYPE_LISTS": "$(rootpath :%s_types)" % name},
        deps = [Label("//tools/type_names:shared_names_test_lib")],
        **kwargs
    )
