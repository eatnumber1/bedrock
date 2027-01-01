# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A program without its symbols, as a release ships it."""

load("@bazel_skylib//rules:run_binary.bzl", "run_binary")

def stripped_program(name, program, **kwargs):
    """Runs llvm-strip on a program.

    Args:
      name: the target's name.
      program: the program's label.
      **kwargs: run_binary's.
    """
    out = name + ".stripped_of_all"
    run_binary(
        name = name,
        srcs = [
            program,
            Label("@llvm_release//:strip"),
        ],
        outs = [out],
        args = [
            "-o",
            "$(execpath %s)" % out,
            "$(execpath %s)" % program,
        ],
        tool = Label("@llvm_release//:bin/llvm-strip"),
        **kwargs
    )
