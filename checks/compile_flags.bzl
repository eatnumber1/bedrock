# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The check that our code is compiled and linked with every warning an error.

And with layering_check, so that a source includes no header of a library that
its target does not name. Lines of .bazelrc and of REPO.bazel set those flags,
and nothing else notices when one is gone or when a BUILD file takes it back.
The aspect of defs.bzl reads the command line of each step. A dependency's code
is not judged, also when a target of ours compiles it.
"""

_FLAGS_RULE = "docs/rules/style/warnings-are-errors.md"
_EXCEPTIONS_RULE = "docs/rules/style/no-exceptions.md"
_HEADERS_RULE = "docs/rules/style/include-what-you-use.md"

_REFUSAL = ("%s: in a %s, %s; fix: set it for our code, in .bazelrc or, for " +
            "layering_check, in REPO.bazel, and take what undoes it out of " +
            "the BUILD file")

def _is_c(argv):
    """Whether the command line compiles C, which has no exceptions."""
    return "-c" in argv and argv[argv.index("-c") + 1].endswith(".c")

def _last(argv, flags):
    """The one of `flags` that holds, the last, or None."""
    for each in reversed(argv):
        if each in flags:
            return each
    return None

def warning_problems(argv):
    """What the command line `argv` of a compile lacks to refuse a warning."""

    # clang heeds these wherever they stand: a later flag takes none back.
    silent = "-w" in argv or "--no-warnings" in argv
    one_is_no_error = [
        flag
        for flag in argv
        if flag.startswith("-Wno-error=")
    ]
    everything = _last(argv, ["-Weverything", "-Wno-everything"])
    error = _last(argv, ["-Werror", "-Wno-error"])
    problems = []
    if silent or everything != "-Weverything":
        problems.append("-Weverything does not hold (%s)" % _FLAGS_RULE)
    if one_is_no_error or error != "-Werror":
        problems.append("-Werror does not hold (%s)" % _FLAGS_RULE)
    return problems

def exception_problems(argv):
    """What the command line `argv` of a compile lacks to refuse a `throw`."""
    flags = ["-fexceptions", "-fno-exceptions"]
    if _is_c(argv) or _last(argv, flags) == "-fno-exceptions":
        return []
    return ["-fno-exceptions does not hold (%s)" % _EXCEPTIONS_RULE]

def header_problems(argv):
    """What the command line `argv` of a compile lacks to refuse a header.

    The one to refuse is that of a library which the target does not name.
    """

    # Bazel gives an assembler file no module map.
    is_assembler = "-c" in argv and argv[argv.index("-c") + 1].endswith(".S")
    if is_assembler or "-fmodules-strict-decluse" in argv:
        return []
    return ["layering_check is off (%s)" % _HEADERS_RULE]

def _linker_flags(argv):
    """What clang hands the linker of `argv`, without the leading dashes.

    The linker takes a long flag with one dash or with two.
    """
    flags = []
    for at, flag in enumerate(argv):
        if flag.startswith("-Wl,"):
            flags += flag.split(",")[1:]
        elif at > 0 and argv[at - 1] == "-Xlinker":
            flags.append(flag)
    return [flag.lstrip("-") for flag in flags]

def link_problems(argv):
    """What the command line `argv` of a link lacks to refuse a warning."""
    flags = _linker_flags(argv)
    fatal = _last(flags, ["fatal-warnings", "no-fatal-warnings"])

    # The linker heeds these two wherever they stand.
    silent = "w" in flags or "no-warnings" in flags
    if fatal == "fatal-warnings" and not silent:
        return []
    return ["-Wl,--fatal-warnings does not hold (%s)" % _FLAGS_RULE]

def _compiles_a_dependency(argv):
    """Whether the command line compiles a source of another repository."""
    return "-c" in argv and argv[argv.index("-c") + 1].startswith("external/")

def compile_problems(argv, is_of_the_build):
    """What the command line `argv` of a compile lacks.

    Args:
      argv: the command line.
      is_of_the_build: whether what it compiles is for a program that the build
        runs. --per_file_copt is not of those, and their sources are compiled
        for the project too, with the warnings.

    Returns:
      A list of what does not hold, empty if nothing is wrong.
    """
    if _compiles_a_dependency(argv):
        return []
    problems = exception_problems(argv) + header_problems(argv)
    if not is_of_the_build:
        problems += warning_problems(argv)
    return problems

def refused_flags(target, ctx):
    """What is wrong with the flags of a target of this project.

    Args:
      target: the target.
      ctx: that of an aspect at the target.

    Returns:
      A list of sentences, each once, empty if nothing is wrong.
    """
    if target.label.repo_name or "manual" in ctx.rule.attr.tags:
        return []

    # --linkopt is not of the programs that the build runs.
    is_of_the_build = "-exec" in ctx.bin_dir.path
    refused = {}
    for action in target.actions:
        problems = []
        if action.mnemonic == "CppCompile":
            problems = compile_problems(action.argv, is_of_the_build)
        elif action.mnemonic == "CppLink" and not is_of_the_build:
            problems = link_problems(action.argv)
        for problem in problems:
            refused[_REFUSAL % (target.label, action.mnemonic, problem)] = None
    return refused.keys()
