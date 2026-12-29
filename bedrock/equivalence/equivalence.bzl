# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Whether two versions of a library do the same (README.md)."""

load("//bedrock/proof:bitcode.bzl", "bitcode")
load("//bedrock/proof:crux.bzl", "TARGETS", "Z3")
load("//tools:remote_cpus.bzl", "remote_cpus")
load("//tools:run_program.bzl", "run_program")

# What clang gives before it optimizes: optimized, two versions would differ
# more than their sources do. The names are what a specification uses.
_FLAGS = [
    "-Xclang",
    "-disable-llvm-passes",
    "-fno-discard-value-names",
    "-fno-strict-aliasing",
    "-g0",
    # `bazel coverage` would have clang add its counters to both, and
    # `--config=ubsan` its checks.
    "-fno-profile-instr-generate",
    "-fno-coverage-mapping",
    "-fno-sanitize=all",
]

# chosen: what mutants_main and equivalence_main start, and what they need for
# zlib, twice.
_THREADS = 4
_MEMORY_MB = 8000

def _label(name):
    return str(Label(name))

def program_text(name, dep, flags = [], assembly = []):
    """The whole of `dep`, a C or C++ library, as text for the comparison.

    `assembly` are its sources in assembly, by their names without an ending.
    They are left out, so the report lists what they define with the functions
    that are not part of the programs: whether they do the same is for people
    to say, or for a comparison of the files.
    """
    bitcode(
        name = name + "_bc",
        dep = dep,
        asserts = False,
        left_out = assembly,
        flags = _FLAGS + flags,
        target_compatible_with = TARGETS,
    )
    dis = _label("@llvm_release//:bin/llvm-dis")
    run_program(
        name = name,
        testonly = True,
        srcs = [":" + name + "_bc"],
        outs = [name + ".ll"],
        arguments = [
            "$(execpath :%s_bc)" % name,
            "-o",
            "$(execpath :%s.ll)" % name,
        ],
        program = dis,
        target_compatible_with = TARGETS,
        tools = [_label("@llvm_release//:llvm-dis")],
    )

def _run(name, program, programs, spec, arguments):
    run_program(
        name = name,
        testonly = True,
        srcs = programs + [spec],
        outs = [name + ".txt"],
        arguments = [
            "$(execpath %s)" % Z3,
        ] + [
            "$(execpath %s)" % file
            for file in programs + [spec]
        ] + arguments + ["$(execpath :%s.txt)" % name],
        exec_properties = remote_cpus(_THREADS, _MEMORY_MB),
        program = program,
        target_compatible_with = TARGETS,
        tools = [Z3, _label("@z3_prebuilt//:all")],
    )

def _report_test_impl(ctx):
    program = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.symlink(
        output = program,
        target_file = ctx.executable._judge,
        is_executable = True,
    )
    return [DefaultInfo(
        executable = program,
        runfiles = ctx.runfiles(files = ctx.files.data).merge(
            ctx.attr._judge[DefaultInfo].default_runfiles,
        ),
    )]

_report_test = rule(
    implementation = _report_test_impl,
    test = True,
    attrs = {
        "data": attr.label_list(allow_files = True),
        "_judge": attr.label(
            default = "//bedrock/equivalence:report_main",
            executable = True,
            cfg = "target",
        ),
    },
)

def _proof(name, programs, spec):
    _run(
        name + "_report",
        _label("//bedrock/equivalence:equivalence_main"),
        programs,
        spec,
        [],
    )
    _report_test(
        name = name,
        size = "small",
        timeout = "short",
        args = ["same", "$(rootpath :%s_report.txt)" % name],
        data = [":%s_report.txt" % name],
        tags = ["slow-build"],
        target_compatible_with = TARGETS,
    )

def equivalence_test(name, before, now, spec):
    """Passes if the two program_texts are proven to do the same by `spec`.

    The report is NAME_report.txt. It also has what the proof takes for granted.
    """
    _proof(name, [before, now], spec)

def property_test(name, program, spec):
    """Passes if what `spec` says is always true of a program_text is proven so.

    The report is NAME_report.txt. It also has what the proof takes for granted.
    """
    _proof(name, [program], spec)

def mutants_test(name, before, now, spec, function, each = 1, not_found = []):
    """Passes if small wrong changes of the new `function` are not proven.

    Without this, a proof may hold because the specification asks for nothing.
    It takes each `each`-th change, and `not_found` has the names of those that
    do the same as the function does.
    """
    _mutants(name, [before, now], spec, function, each, not_found)

def property_mutants_test(name, program, spec, function, each = 1, not_found = []):
    """Passes if a property_test fails for small wrong changes of `function`.

    The proof has to come to that function. The rest is as for mutants_test.
    """
    _mutants(name, [program], spec, function, each, not_found)

def _mutants(name, programs, spec, function, each, not_found):
    _run(
        name + "_report",
        _label("//bedrock/equivalence:mutants_main"),
        programs,
        spec,
        [function, str(each)],
    )
    _report_test(
        name = name,
        size = "small",
        timeout = "short",
        args = ["mutants", "$(rootpath :%s_report.txt)" % name] + [
            # Bazel splits what has no quotes at its spaces.
            "'%s'" % change
            for change in not_found
        ],
        data = [":%s_report.txt" % name],
        tags = ["slow-build"],
        target_compatible_with = TARGETS,
    )
