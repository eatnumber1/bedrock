# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test that runs a proof with planted mistakes."""

load("@rules_cc//cc:defs.bzl", "cc_test")

def test_of_planted_proof(name, planted, **kwargs):
    """A cc_test with the arguments of the planted_proof_test `planted`.

    They are in the variable PROOF, and its program in PROOF_PROGRAM.
    """
    proof = native.existing_rule(planted)
    cc_test(
        name = name,
        data = [":" + planted] + list(proof["data"]),
        env = {
            "PROOF": " ".join(proof["args"]),
            "PROOF_PROGRAM": "$(rootpath :%s)" % planted,
        },
        **kwargs
    )
