# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What crux-llvm has proven, as a file that others can rest on."""

CruxRunInfo = provider(
    doc = "A run of crux-llvm that proves something.",
    fields = {
        "mode": "string, how verdict.h judges it",
        "output": "File, what crux wrote",
        "over": "string, what the proof takes for granted",
        "proves": "string, what it proves",
    },
)

CruxProvenInfo = provider(
    doc = "What is proven. Only crux_proven gives it, so no file that " +
          "somebody wrote can be taken for it.",
    fields = {"file": "File, the lines of crux_proven_main.cc"},
)

def _crux_proof_impl(ctx):
    return [CruxRunInfo(
        mode = ctx.attr.mode,
        output = ctx.file.output,
        over = ctx.attr.over,
        proves = ctx.attr.proves,
    )]

# Made by the macro that makes the run, which knows its mode (`proof`).
crux_proof = rule(
    implementation = _crux_proof_impl,
    attrs = {
        "mode": attr.string(mandatory = True, values = ["merged", "valid"]),
        "output": attr.label(mandatory = True, allow_single_file = [".txt"]),
        "over": attr.string(mandatory = True),
        "proves": attr.string(mandatory = True),
    },
)

def _crux_proven_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".txt")
    runs = [run[CruxRunInfo] for run in ctx.attr.runs]
    arguments = ctx.actions.args()
    arguments.add(out)
    for run in runs:
        arguments.add_all([run.proves, run.over, run.mode, run.output])
    ctx.actions.run(
        executable = ctx.executable._judge,
        arguments = [arguments],
        inputs = [run.output for run in runs],
        outputs = [out],
        mnemonic = "CruxProven",
    )
    return [DefaultInfo(files = depset([out])), CruxProvenInfo(file = out)]

crux_proven = rule(
    implementation = _crux_proven_impl,
    attrs = {
        "runs": attr.label_list(
            doc = "NAME_proves of each `proof` with `proves`.",
            mandatory = True,
            allow_empty = False,
            providers = [CruxRunInfo],
        ),
        "_judge": attr.label(
            default = "//bedrock/proof:crux_proven_main",
            executable = True,
            cfg = "exec",
        ),
    },
    doc = "NAME.txt: what `runs` prove. It is not built if one of them is no " +
          "proof, and then nothing is that rests on it.",
)
