# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test that no coroutine of a library calls something that may block."""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("//bedrock/proof:bitcode.bzl", "bitcode")
load("//tools:run_program.bzl", "run_program")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")

# Clang's own output, before any pass: a coroutine is one function still, and
# nothing is in line. With the lines, for the report.
_FLAGS = ["-Xclang", "-disable-llvm-passes", "-gline-tables-only"]

def blocking_calls_test(name, dep, calls = [], finds = [], **kwargs):
    """Follows the calls of each coroutine in `dep` and in all it depends on.

    It fails with the path to each call that may block, however far down. What
    may block is in calls.txt, which also says how it is read. The lint
    (tools/style_matchers/blocking_in_coroutine.query) finds those in the
    coroutine itself sooner, and in tests too.

    It does not see where a pointer leads that was not made in what the
    coroutines call: a virtual method of an object from elsewhere, or a callback
    that was stored. The report counts such calls and gives their places
    (NAME_report.txt). Code that is not C or C++ of the build, such as a library
    that make builds, is a name in a list or reported as unknown.

    Args:
      name: the test's name.
      dep: a cc_library. One without a coroutine fails the test, which would
        say nothing.
      calls: more lists of the form of calls.txt, for the names of your own.
      finds: the calls that it has to find, `COROUTINE -> CALL`, for a test of
        the check itself.
      **kwargs: the test's.
    """
    bitcode(
        name = name + "_bc",
        testonly = True,
        dep = dep,
        flags = _FLAGS,
    )
    lists = [str(Label("//tools/blocking:calls.txt"))] + calls
    dis = str(Label("@llvm_release//:bin/llvm-dis"))
    tool = str(Label("//tools/blocking"))
    run_program(
        name = name + "_text",
        testonly = True,
        srcs = [":" + name + "_bc"],
        outs = [name + ".ll"],
        arguments = [
            "-o",
            "$(execpath :%s.ll)" % name,
            "$(execpath :%s_bc)" % name,
        ],
        program = dis,
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        tools = [str(Label("@llvm_release//:llvm-dis"))],
    )
    run_program(
        name = name + "_report",
        testonly = True,
        srcs = [":%s.ll" % name] + lists,
        outs = [name + "_report.txt"],
        arguments = [
            "$(execpath :%s_report.txt)" % name,
            "0",
            "$(execpath %s)" % tool,
            "$(execpath :%s.ll)" % name,
        ] + ["$(execpath %s)" % list for list in lists],
        program = str(Label("//tools/capture")),
        tools = [tool],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    cc_test(
        name = name,
        size = "small",
        timeout = "short",
        args = ["$(rootpath :%s_report.txt)" % name] + ["'%s'" % call for call in finds],
        data = [":%s_report.txt" % name],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        deps = [str(Label("//tools/blocking:report_test_main"))],
        **kwargs
    )
