# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A proof that the coroutines of a program do a bounded amount of work."""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("//bedrock/proof:bitcode.bzl", "bitcode")
load("//tools:run_program.bzl", "run_program")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")

_FLAGS = [
    # The lines, for the report.
    "-gline-tables-only",
    # The types of virtual tables, and of functions that a pointer may lead to.
    # The first needs the other two.
    "-Xclang",
    "-fwhole-program-vtables",
    "-Xclang",
    "-flto-unit",
    "-fvisibility=hidden",
    "-Xclang",
    "-fexperimental-call-graph-section",
]

def bounded_work_test(
        name,
        dep,
        most_steps = 10000000,
        calls = [],
        finds = [],
        **kwargs):
    """Proves that each coroutine in `dep` waits after a bounded amount of work.

    It covers `dep` and all it depends on, optimized as a release is. It fails
    with the path to each loop, copy or recursion for which LLVM finds no
    maximum, and to each function that it cannot read. An input can then make no
    coroutine work for longer, whatever its size. README.md here says what the
    proof assumes.

    Args:
      name: the test's name.
      dep: a cc_library with the whole program but its main: a virtual method
        that is not in it is not seen.
      most_steps: how many instructions a coroutine may run from one wait to the
        next. The report (NAME_report.txt) has the number for each.
      calls: more lists of the form of work.txt, for functions of your own.
      finds: what it has to find, `COROUTINE -> CAUSE`, for a test of the check
        itself.
      **kwargs: the test's.
    """
    bitcode(
        name = name + "_bc",
        testonly = True,
        dep = dep,
        flags = _FLAGS,
    )
    lists = [str(Label("//tools/bounded:work.txt"))] + calls
    clang = str(Label("@llvm_release//:bin/clang"))
    plugin = str(Label("//tools/bounded:work_plugin.so"))
    tool = str(Label("//tools/bounded"))
    run_program(
        name = name + "_work",
        testonly = True,
        srcs = [":" + name + "_bc"],
        outs = [name + "_work.txt"],
        arguments = [
            "$(execpath :%s_work.txt)" % name,
            "0",
            "$(execpath %s)" % clang,
            "-fpass-plugin=$(execpath %s)" % plugin,
            # The bitcode is optimized already.
            "-O0",
            "-S",
            "-emit-llvm",
            "-o",
            "/dev/null",
            "-x",
            "ir",
            "$(execpath :%s_bc)" % name,
        ],
        program = str(Label("//tools/capture")),
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        tools = [clang, plugin, str(Label("@llvm_release//:clang"))],
    )
    run_program(
        name = name + "_report",
        testonly = True,
        srcs = [":%s_work.txt" % name] + lists,
        outs = [name + "_report.txt"],
        arguments = [
            "$(execpath :%s_report.txt)" % name,
            "0",
            "$(execpath %s)" % tool,
            "$(execpath :%s_work.txt)" % name,
            str(most_steps),
        ] + ["$(execpath %s)" % list for list in lists],
        program = str(Label("//tools/capture")),
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        tools = [tool],
    )
    cc_test(
        name = name,
        size = "small",
        timeout = "short",
        args = ["$(rootpath :%s_report.txt)" % name] +
               ["'%s'" % cause for cause in finds],
        data = [":%s_report.txt" % name],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        deps = [str(Label("//tools/blocking:report_test_main"))],
        **kwargs
    )
