# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The bitcode of a library and what it needs, for crux-llvm.

`bitcode(dep, overrides)` builds `dep` and everything under it in a
configuration whose compile actions write LLVM bitcode in place of objects
(`-emit-llvm`, -O2, no jump tables, no SimplifyCFG speculation: the flags the
proofs are measured with; see
docs/plan/notes/parser-proof-third-party-2026-12-24.md),
then links their objects with llvm-link into one module, and over it the
objects of each of `overrides` (llvm-link --override), which replace what is
defined earlier. Nothing outside these targets is built with those flags.

With `only_needed` the module holds `dep`'s own objects, the overrides, and of
the rest only what those refer to, one reference after another (llvm-link
--only-needed): for a `dep` that reaches libraries crux-llvm cannot read
(SQLite's tables of relative addresses), which its functions do not call. The
objects of `plants` replace, there, what is defined in the rest, and those of
`last` what the overrides define. Clang inlines none of the functions
`not_inlined` (by their symbols), so that an override of one replaces it for its
callers in its own file too. It may still use there what it learned of the real
body, such as a constant that it returns: list none that returns a plain value
and not, as a StatusOr is, through memory, unless it is in line in a header: of
one that the linker may replace, LLVM learns nothing. The output groups `roots`
and `all` are the two, for replaced_names below; `objects` are the files that
are linked, each on its own.

The objects of the sources `left_out`, by their names without an ending, are not
in the module: those of assembly, which has no bitcode. What they define is then
only declared.

Without `asserts` all is compiled as a release is, with NDEBUG. `flags` are more
of the compiler's, for all of it.
"""

load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")
load("//tools:run_program.bzl", "run_program")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")

# The tags of a library that only a `bitcode` reads. Without them `//...` names
# it, and so compiles, archives and links it as native code that nothing uses:
# dcfs's proofs have 4,000.
NOT_BUILT_NATIVELY = ["manual"]

_FLAGS = [
    "-emit-llvm",
    # What a planted mistake asks how it is turned on
    # (//tools/redundant_tests:switched_mistakes.cc).
    "-DBEDROCK_BITCODE",
    "-O2",
    "-fno-jump-tables",
    "-mllvm",
    "-phi-node-folding-threshold=0",
    "-mllvm",
    "-two-entry-phi-node-folding-threshold=0",
    "-mllvm",
    "-speculate-one-expensive-inst=false",
    # Two branches stay two: folded into one, they read the value of an empty
    # std::optional, or of a StatusOr with an error, before the check that there
    # is one, and nothing has set that memory.
    "-mllvm",
    "-bonus-inst-threshold=0",
]

def _transition_impl(settings, attr):
    copt = settings["//command_line_option:copt"] + _FLAGS
    if not attr.asserts:
        copt = copt + ["-DNDEBUG"]
    copt = copt + attr.flags
    for function in attr.not_inlined:
        copt = copt + ["-mllvm", "-force-attribute=%s:noinline" % function]
    return {"//command_line_option:copt": copt}

bitcode_transition = transition(
    implementation = _transition_impl,
    inputs = ["//command_line_option:copt"],
    outputs = ["//command_line_option:copt"],
)

def objects_of(info, only_owner = None):
    objects = []
    for input in info[CcInfo].linking_context.linker_inputs.to_list():
        if only_owner != None and input.owner != only_owner:
            continue
        for library in input.libraries:
            objects.extend(
                library.pic_objects if library.pic_objects else library.objects,
            )
    return objects

def link(ctx, out, arguments, inputs):
    ctx.actions.run(
        executable = ctx.executable._llvm_link,
        arguments = [arguments],
        inputs = inputs,
        outputs = [out],
        tools = [ctx.attr._llvm_link_files[DefaultInfo].files],
        mnemonic = "BitcodeLink",
    )

def own_objects(targets):
    objects = []
    for target in targets:
        objects.extend(objects_of(target, target.label))
    return objects

def link_only_needed(ctx, roots, last, rest, plants, out, after = []):
    """Links `roots`, `last` over them, and of `rest` what they need, to `out`.

    `plants` replace what `rest` defines. The two parts come back as well.
    What makes `after`, a list of File, has to have ended well.
    """
    linked_roots = ctx.actions.declare_file(ctx.label.name + "_roots.bc")
    args = ctx.actions.args()
    args.add("-o", linked_roots)
    args.add_all(roots)
    args.add_all(last, before_each = "--override")
    link(ctx, linked_roots, args, roots + last)

    all = ctx.actions.declare_file(ctx.label.name + "_all.bc")
    args = ctx.actions.args()
    args.add("-o", all)
    args.add_all(rest)
    args.add_all(plants, before_each = "--override")
    link(ctx, all, args, rest + plants)

    # The flag is for the files after the first: what the roots define stays,
    # so an override needs no other.
    args = ctx.actions.args()
    args.add("--only-needed")
    args.add("-o", out)
    args.add(linked_roots)
    args.add(all)
    link(ctx, out, args, [linked_roots, all] + after)
    return {"all": depset([all]), "roots": depset([linked_roots])}

def _bitcode_impl(ctx):
    objects = objects_of(ctx.attr.dep[0])
    stems = {object: object.basename.split(".")[0] for object in objects}
    for stem in ctx.attr.left_out:
        if stem not in stems.values():
            fail("no object of %s in %s" % (stem, ctx.attr.dep[0].label))
    objects = [
        object
        for object in objects
        if stems[object] not in ctx.attr.left_out
    ]
    overrides = own_objects(ctx.attr.overrides)
    out = ctx.actions.declare_file(ctx.label.name + ".bc")
    parts = {"objects": depset(objects + overrides)}
    if ctx.attr.only_needed:
        parts |= link_only_needed(
            ctx,
            roots = objects_of(ctx.attr.dep[0], ctx.attr.dep[0].label) +
                    overrides,
            last = own_objects(ctx.attr.last),
            rest = objects,
            plants = own_objects(ctx.attr.plants),
            out = out,
        )
    else:
        args = ctx.actions.args()
        args.add("-o", out)
        args.add_all(objects)
        args.add_all(overrides, before_each = "--override")
        link(ctx, out, args, objects + overrides)
    return [DefaultInfo(files = depset([out])), OutputGroupInfo(**parts)]

bitcode = rule(
    implementation = _bitcode_impl,
    attrs = {
        "dep": attr.label(providers = [CcInfo], cfg = bitcode_transition),
        "overrides": attr.label_list(
            providers = [CcInfo],
            cfg = bitcode_transition,
        ),
        "only_needed": attr.bool(),
        "left_out": attr.string_list(),
        "not_inlined": attr.string_list(),
        "last": attr.label_list(
            providers = [CcInfo],
            cfg = bitcode_transition,
        ),
        "asserts": attr.bool(default = True),
        "flags": attr.string_list(),
        "plants": attr.label_list(
            providers = [CcInfo],
            cfg = bitcode_transition,
        ),
        "_llvm_link": attr.label(
            default = str(Label("@llvm_release//:bin/llvm-link")),
            executable = True,
            cfg = "exec",
            allow_single_file = True,
        ),
        "_llvm_link_files": attr.label(
            default = str(Label("@llvm_release//:llvm-link")),
            cfg = "exec",
        ),
        "_allowlist_function_transition": attr.label(
            default = (
                "@bazel_tools//tools/allowlists/function_transition_allowlist"
            ),
        ),
    },
)

def replaced_names(name, bc):
    """The symbols that the overrides of `bc` (only_needed) and the rest define.

    One a line in NAME.txt. A function that is in line on both sides (weak),
    from a header, is not one; one that is so on one side alone is.
    """
    for part in ["roots", "all"]:
        native.filegroup(
            name = name + "_" + part,
            testonly = True,
            srcs = [bc],
            output_group = part,
        )
    nm = str(Label("@llvm_release//:bin/llvm-nm"))
    run_program(
        name = name,
        testonly = True,
        srcs = [
            ":" + name + "_roots",
            ":" + name + "_all",
        ],
        outs = [name + ".txt"],
        arguments = [
            "$(execpath %s)" % nm,
            "$(execpath :%s_roots)" % name,
            "$(execpath :%s_all)" % name,
            "$(execpath :%s.txt)" % name,
        ],
        program = str(Label("//bedrock/proof:replaced_names")),
        tools = [nm, str(Label("@llvm_release//:llvm-nm"))],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
