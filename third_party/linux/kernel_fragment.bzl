# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The Kconfig fragment of the needs a kernel provides.

kernel_fragment(name, provides, runner) writes `name.config`: the `baseline`
row of test/qemu/need_kernel_config.txt, the rows of the needs the kernel
provides, and the runner's own options, as third_party/linux/need_fragment.h
defines. The tool also checks a built .config against the same inputs (its
--check flag), which a kernel's own check uses.
"""

load("//tools:run_program.bzl", "run_program")

NEED_TABLE = "//test/qemu:need_kernel_config.txt"

def kernel_fragment(
        name,
        provides = [],
        provides_file = None,
        runner = None,
        gone = None,
        visibility = None,
        check = None):
    """Defines the fragment `name.config` of a kernel.

    Args:
      name: of the target; the file is name.config.
      provides: the needs the kernel provides (rows of the table).
      provides_file: label of a file of `need | why` rows (uml_provides.txt)
        whose needs the kernel provides as well.
      runner: label of the runner's options (CONFIG_X=y lines), or None.
      gone: label of a file of `CONFIG_X | why` rows: options the kernel's
        Kconfig no longer has, which the fragment leaves out, or None.
      visibility: of the target.
      check: check this built .config instead of writing a fragment.
    """
    srcs = [NEED_TABLE]
    flags = [
        "--table=$(execpath %s)" % NEED_TABLE,
        "--provides=" + ",".join(provides),
    ]
    if provides_file:
        srcs.append(provides_file)
        flags.append("--provides_file=$(execpath %s)" % provides_file)
    if runner:
        srcs.append(runner)
        flags.append("--runner=$(execpath %s)" % runner)
    if gone:
        srcs.append(gone)
        flags.append("--gone=$(execpath %s)" % gone)
    if check:
        srcs.append(check)
        flags.append("--check=$(execpath %s)" % check)
    output = name + (".checked" if check else ".config")
    run_program(
        name = name,
        srcs = srcs,
        outs = [output],
        arguments = [
            "$(execpath %s)" % output,
            "0",
            "$(execpath //third_party/linux:need_fragment)",
        ] + flags,
        program = "//tools/capture",
        tools = ["//third_party/linux:need_fragment"],
        visibility = visibility,
    )
