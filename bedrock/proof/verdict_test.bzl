# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Judging a run of crux-llvm, and a source with a planted break."""

load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")

def _plant_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".cc")
    args = ctx.actions.args()
    args.add(ctx.label)
    args.add(ctx.file.src)
    args.add(out)
    for old, new in ctx.attr.substitutions.items():
        args.add(old)
        args.add(new)
    ctx.actions.run(
        executable = ctx.executable._planter,
        arguments = [args],
        inputs = [ctx.file.src],
        outputs = [out],
        mnemonic = "PlantSource",
    )
    return [DefaultInfo(files = depset([out]))]

# Replace every occurrence of each key, as expand_template did. Every key
# must occur in the original source and still match when applied.
plant_source = rule(
    implementation = _plant_impl,
    attrs = {
        "src": attr.label(allow_single_file = True),
        "substitutions": attr.string_dict(),
        "_planter": attr.label(
            default = "//bedrock/proof:plant_source_tool",
            executable = True,
            cfg = "exec",
        ),
    },
)

def _verdict_test_impl(ctx):
    program = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.symlink(
        output = program,
        target_file = ctx.executable._judge,
        is_executable = True,
    )
    return [DefaultInfo(
        executable = program,
        runfiles = ctx.runfiles(files = ctx.files.data).merge(
            ctx.attr._judge[DefaultInfo].default_runfiles,
        ),
    )]

# Every verdict runs the one program: a cc_test of each would link it again,
# 3,000 times in dcfs.
_verdict_test = rule(
    implementation = _verdict_test_impl,
    test = True,
    attrs = {
        "data": attr.label_list(allow_files = True),
        "_judge": attr.label(
            default = "//bedrock/proof:verdict_main",
            executable = True,
            cfg = "target",
        ),
    },
)

# The proof of a `verdict_test`, run by the test itself, with one of the
# mistakes that //tools/redundant_tests has planted in the code
# (planted_proof_main.cc).
planted_proof_test = rule(
    implementation = _verdict_test_impl,
    test = True,
    attrs = {
        "data": attr.label_list(allow_files = True),
        "_judge": attr.label(
            default = "//bedrock/proof:planted_proof_main",
            executable = True,
            cfg = "target",
        ),
    },
)

_DIS = str(Label("@llvm_release//:bin/llvm-dis"))
_AS = str(Label("@llvm_release//:bin/llvm-as"))

# planted_proof_main runs this tree's crux_run, not @proof_runner's.
_SEEDED_Z3 = str(Label(":seeded_z3"))

def _planted_argument(argument):
    if argument.startswith("--seeded_z3="):
        return "--seeded_z3=$(rootpath %s)" % _SEEDED_Z3
    return argument.replace("$(execpath ", "$(rootpath ")

def _planted(name, run, mode, ends):
    crux = native.existing_rule(run + "_crux")
    if not crux:
        # Of another package, or made in another way than crux_run's.
        return
    planted_proof_test(
        name = name,
        size = "large",
        timeout = "long",
        args = [
            name.removesuffix("_planted"),
            mode,
            "$(rootpath %s)" % _DIS,
            "$(rootpath %s)" % _AS,
            "$(rootpath :%s_module.bc)" % run,
        ] + [
            _planted_argument(argument)
            for argument in crux["arguments"]
            if not argument.startswith("--output=") and
               not argument.startswith("--measure=")
        ] + ["--end=" + end for end in ends],
        data = [_DIS, _AS, _SEEDED_Z3, ":%s_module.bc" % run] +
               [label.replace(":bin/", ":") for label in [_DIS, _AS]] +
               list(crux["srcs"]) + list(crux["tools"]),
        # Only //tools/redundant_tests runs it.
        tags = ["manual"],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )

def verdict_test(name, run, args, planted = True, visibility = None):
    """Judges the output of the crux_run of `run` (verdict_main's arguments).

    A proof's mode may be followed by the names of its ends, if its source asks
    for them (reached_end.h): each then has to be found in this run, once.

    Unless `planted` is false, a proof also gets the test NAME_planted, with
    which //tools/redundant_tests asks whether it finds a mistake.
    """
    _verdict_test(
        name = name,
        size = "small",
        timeout = "short",
        args = [args[0], "$(rootpath :%s_crux.txt)" % run] + args[1:],
        data = [":" + run + "_crux.txt"],
        # crux_run may take minutes: a runner of tests can put such a one beside
        # the slow ones, not ahead of them.
        tags = ["slow-build"],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        visibility = visibility,
    )
    if planted and args[0] in ["valid", "merged"]:
        _planted(name + "_planted", run, args[0], args[1:])
