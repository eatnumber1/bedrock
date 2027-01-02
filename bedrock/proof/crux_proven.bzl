# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What crux-llvm has proven, as a file that others can rest on."""

load(":crux.bzl", "CruxOutputInfo")

CruxRunInfo = provider(
    doc = "A run of crux-llvm that proves something.",
    fields = {
        "canaries": "list of (string, File): a check, and what a run of " +
                    "crux wrote that has to find it",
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
        canaries = [
            (check, run[CruxOutputInfo].file)
            for run, checks in ctx.attr.canaries.items()
            for check in checks.split("\n")
        ],
        mode = ctx.attr.mode,
        output = ctx.attr.run[CruxOutputInfo].file,
        over = ctx.attr.over,
        proves = ctx.attr.proves,
    )]

# Made by the macro that makes the run, which knows its mode (`proof`).
crux_proof = rule(
    implementation = _crux_proof_impl,
    attrs = {
        "canaries": attr.label_keyed_string_dict(
            doc = "The checks, one a line, that each run has to find.",
            mandatory = True,
            allow_empty = False,
            providers = [CruxOutputInfo],
        ),
        "mode": attr.string(mandatory = True, values = ["merged", "valid"]),
        "over": attr.string(mandatory = True),
        "proves": attr.string(mandatory = True),
        "run": attr.label(mandatory = True, providers = [CruxOutputInfo]),
    },
)

def _crux_proven_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".txt")
    runs = [run[CruxRunInfo] for run in ctx.attr.runs]
    arguments = ctx.actions.args()
    arguments.add(out)
    for run in runs:
        arguments.add_all([run.proves, run.over, run.mode, run.output])
        arguments.add(len(run.canaries))
        for check, output in run.canaries:
            arguments.add(check)
            arguments.add(output)
    ctx.actions.run(
        executable = ctx.executable._judge,
        arguments = [arguments],
        inputs = [run.output for run in runs] + [
            output
            for run in runs
            for _, output in run.canaries
        ],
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
          "proof, or a canary of one finds nothing, and then nothing is that " +
          "rests on it.",
)
