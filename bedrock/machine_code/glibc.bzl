# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What some functions of one build of glibc run, and the proofs of many."""

load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")
load("//bedrock/proof:proved_test.bzl", "proof_of_variant")
load("//tools:run_program.bzl", "run_program")

def _label(name):
    return str(Label("//bedrock/machine_code:" + name))

# The proof in each file.
_PROOFS = {
    "context": "ContextTest.ANewStackBeginsInItsFunction",
    "setjmp": "SetjmpTest.ALongjmpComesBackFromAnotherStack",
}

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
    """The proofs, and the comparison with the CPU, for the libc.so.6 `library`.

    Tests: NAME_context_proof_test, NAME_setjmp_proof_test and
    NAME_same_as_cpu_test.
    """
    glibc_code(
        name = name + "_glibc",
        library = library,
    )
    for proof, test in _PROOFS.items():
        proof_of_variant(
            name = name + "_" + proof,
            source = _label(proof + "_test.cc"),
            test = test,
            deps = [
                ":%s_glibc" % name,
                _label("glibc_code"),
                _label("jump_scene"),
                _label("proof_scene"),
                _label("x86_64"),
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
