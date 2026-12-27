# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""An action that runs one program: a genrule without the shell.

A genrule starts the machine's bash, and a build uses no program of the
machine. What a shell would add, a program does: `//tools/capture` writes the
output of another to a file.
"""

def _run_program_impl(ctx):
    arguments = []
    for argument in ctx.attr.arguments:
        text = ctx.expand_location(argument)
        text = ctx.expand_make_variables("arguments", text, {})
        files = argument.startswith("$(execpaths ")
        arguments.extend(text.split(" ") if files else [text])
    ctx.actions.run(
        executable = ctx.executable.program,
        arguments = arguments,
        inputs = ctx.files.srcs,
        tools = ctx.files.tools,
        outputs = ctx.outputs.outs,
        mnemonic = "RunProgram",
        progress_message = "Running %s for %%{label}" % ctx.executable.program.basename,
    )

run_program = rule(
    implementation = _run_program_impl,
    attrs = {
        "arguments": attr.string_list(
            doc = "Each is one argument, with $(execpath ...) of `srcs`, " +
                  "`tools` and `outs`, and the variables of `toolchains`. " +
                  "$(execpaths ...) is one for each file.",
        ),
        "outs": attr.output_list(mandatory = True),
        "program": attr.label(
            mandatory = True,
            executable = True,
            allow_single_file = True,
            cfg = "exec",
        ),
        "srcs": attr.label_list(allow_files = True),
        "tools": attr.label_list(allow_files = True, cfg = "exec"),
    },
    doc = "Runs `program` with `arguments` to make `outs`.",
)
