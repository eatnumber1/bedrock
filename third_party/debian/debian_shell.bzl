# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""debian_shell: a genrule whose shell is Debian's, not the machine's.

For what cannot do without a shell, as the makefiles of a kernel. A step that
runs one program is a run_program (//tools:run_program.bzl).

The script runs in bash of the `tree`, and nothing that it starts finds the
machine's programs: the tree is at /usr and /bin (debian_root.cc).
"""

def _debian_shell_impl(ctx):
    tree = ctx.file.tree
    text = ctx.expand_location(ctx.attr.cmd)
    text = ctx.expand_make_variables("cmd", text, {
        "@": ctx.outputs.outs[0].path,
    })
    script = ctx.actions.declare_file(ctx.label.name + ".script")
    ctx.actions.write(script, text)
    ctx.actions.run(
        executable = ctx.executable._debian_root,
        # The options of a genrule's bash.
        arguments = [tree.path, "/bin/bash", "-e", "-o", "pipefail", script.path],
        inputs = ctx.files.srcs + [script],
        tools = ctx.files.tools + [tree],
        outputs = ctx.outputs.outs,
        mnemonic = "DebianShell",
        progress_message = "Running the script of %{label}",
    )
    return [DefaultInfo(files = depset(ctx.outputs.outs))]

debian_shell = rule(
    implementation = _debian_shell_impl,
    attrs = {
        "cmd": attr.string(
            mandatory = True,
            doc = "bash, as a genrule's `cmd`: $(location ...) of `srcs`, " +
                  "`tools` and `outs`, $@ for a single output, and $$ for $.",
        ),
        "outs": attr.output_list(mandatory = True),
        "srcs": attr.label_list(allow_files = True),
        "tools": attr.label_list(allow_files = True, cfg = "exec"),
        "tree": attr.label(
            allow_single_file = True,
            cfg = "exec",
            default = "//third_party/debian:trixie_host_tree",
            doc = "The debian_tree, which has bash.",
        ),
        "_debian_root": attr.label(
            default = "//third_party/debian:debian_root",
            executable = True,
            cfg = "exec",
        ),
    },
    doc = "Runs a script with the programs of a debian_tree alone.",
)
