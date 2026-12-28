# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""debian_shell: a genrule whose shell is Debian's, not the machine's.

For what cannot do without a shell, as the makefiles of a kernel. A step that
runs one program is a run_program (//tools:run_program.bzl).

The script runs in bash of the `tree`, and nothing that it starts finds the
machine's programs: the tree is at /usr and /bin (debian_root.cc).
"""

load("//tools:user_namespace.bzl", "USER_NAMESPACE")

def _debian_shell_impl(ctx):
    tree = ctx.file.tree
    text = ctx.expand_location(ctx.attr.cmd)
    outs = ctx.outputs.outs
    text = ctx.expand_make_variables(
        "cmd",
        text,
        {"@": outs[0].path} if len(outs) == 1 else {},
    )
    script = ctx.actions.declare_file(ctx.label.name + ".script")
    ctx.actions.write(script, text)
    ctx.actions.run(
        executable = ctx.executable._debian_root,
        # The options of a genrule's bash.
        arguments = [tree.path, "/bin/bash", "-e", "-o", "pipefail", script.path],
        inputs = ctx.files.srcs + [script],
        # A program comes with its runfiles, as a genrule's.
        tools = [
            tool[DefaultInfo].files_to_run
            for tool in ctx.attr.tools
            if tool[DefaultInfo].files_to_run.executable
        ] + ctx.files.tools + [tree],
        outputs = outs,
        mnemonic = "DebianShell",
        progress_message = "Running the script of %{label}",
    )
    return [DefaultInfo(files = depset(outs))]

_debian_shell = rule(
    implementation = _debian_shell_impl,
    attrs = {
        "cmd": attr.string(
            mandatory = True,
            doc = "bash, as a genrule's `cmd`: $(location ...) of `srcs`, " +
                  "`tools` and `outs`, $@ for a single output, and $$ for $. " +
                  "Not $(SRCS), $< and $(@D).",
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

# A function, because the initializer of a rule cannot set exec_properties.
def debian_shell(name, exec_properties = {}, **kwargs):
    """A target of _debian_shell, which has the attributes' texts.

    Args:
      name: of the target.
      exec_properties: what the action asks for besides a machine that lets
        debian_root make a user namespace.
      **kwargs: the other attributes.
    """
    _debian_shell(
        name = name,
        exec_properties = USER_NAMESPACE | exec_properties,
        **kwargs
    )
