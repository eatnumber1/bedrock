# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The step that checks what a program's `-Wl,--wrap` flags bind (wrap_binds.h).

It reads the flags of the target and of the libraries that it links. It does
not see one of a toolchain or of `malloc`. So there is no step in a build with
--custom_malloc, whose library may have wrappers for every program: the build
without it reads the same program.
"""

load(":names_flag.bzl", "Names", "is_named")

# Where a C++ target names the libraries that a program links with it.
WRAPPING_ATTRIBUTES = ["deps", "implementation_deps"]

def wrap_flags(ctx, below):
    """The linkopts of a target that say "wrap", with those of its libraries.

    Args:
      ctx: the aspect's.
      below: a list of depsets, what this gave for each target of the
        WRAPPING_ATTRIBUTES.

    Returns:
      A depset of the linkopts.
    """
    return depset(
        [
            option
            for option in getattr(ctx.rule.attr, "linkopts", None) or []
            if "wrap" in option
        ],
        transitive = below,
    )

def check_wraps(target, ctx, flags):
    """Checks the program of a target, if it is one and has wraps.

    Args:
      target: the target.
      ctx: the aspect's.
      flags: what wrap_flags gave for the target.

    Returns:
      A list of the file that the step makes, empty if there is no step.
    """
    linkopts = flags.to_list()
    program = target[DefaultInfo].files_to_run.executable
    if (not linkopts or not program or target.label.repo_name or
        ctx.rule.kind not in ("cc_binary", "cc_test") or
        getattr(ctx.rule.attr, "_default_malloc", None)):
        return []
    stamp = ctx.actions.declare_file(ctx.label.name + ".wrap_binds")
    arguments = ctx.actions.args()
    arguments.add(ctx.executable._nm)
    arguments.add(stamp)
    arguments.add(str(ctx.label).removeprefix("@@"))
    arguments.add(ctx.rule.attr.generator_function)
    uncounted = is_named(ctx.label, ctx.attr._uncounted_wraps[Names].names)
    arguments.add("uncounted" if uncounted else "counted")
    arguments.add(program)
    arguments.add_all(linkopts)
    ctx.actions.run(
        executable = ctx.executable._wrap_binds,
        arguments = [arguments],
        inputs = [program],
        tools = [ctx.executable._nm, ctx.attr._nm_files[DefaultInfo].files],
        outputs = [stamp],
        mnemonic = "WrapBinds",
        progress_message = "Checking the wrapped symbols of %{label}",
    )
    return [stamp]
