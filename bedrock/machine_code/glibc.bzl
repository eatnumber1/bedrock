# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What setjmp and longjmp of one build of glibc run, and the proofs of many."""

load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")
load("//bedrock/proof:proved_test.bzl", "proof_of_variant")
load("//tools:run_program.bzl", "run_program")

def _label(name):
    return str(Label("//bedrock/machine_code:" + name))

def glibc_code(name, library):
    """The LinkedGlibc of glibc_code.h, from the libc.so.6 `library`."""
    run_program(
        name = name + "_source",
        srcs = [library],
        outs = [name + ".cc"],
        arguments = ["$(execpath %s)" % library, "$(execpath %s.cc)" % name],
        program = _label("glibc_code_main"),
    )
    cc_library(
        name = name,
        srcs = [name + ".cc"],
        deps = [
            _label("glibc_code"),
            _label("x86_64"),
        ],
    )

def glibc_proof(name, library):
    """The proof, and the comparison with the CPU, for the libc.so.6 `library`.

    Tests: NAME_proof_test and NAME_same_as_cpu_test.
    """
    glibc_code(
        name = name + "_glibc",
        library = library,
    )
    proof_of_variant(
        name = name,
        source = _label("setjmp_test.cc"),
        test = "SetjmpTest.ALongjmpComesBackFromAnotherStack",
        deps = [
            ":%s_glibc" % name,
            _label("glibc_code"),
            _label("jump_scene"),
            _label("x86_64"),
            str(Label("//bedrock/proof:crucible")),
        ],
    )
    cc_test(
        name = name + "_same_as_cpu_test",
        size = "small",
        timeout = "short",
        deps = [
            ":%s_glibc" % name,
            _label("same_as_cpu_test_lib"),
        ],
    )
