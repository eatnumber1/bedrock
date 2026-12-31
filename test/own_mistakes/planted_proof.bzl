# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test that runs a proof with planted mistakes."""

load("@rules_cc//cc:defs.bzl", "cc_test")

def test_of_planted_proof(name, planted, **kwargs):
    """A cc_test with the arguments of the planted_proof_test `planted`.

    They are in its argument --proof, and its program in --proof_program.
    """
    proof = native.existing_rule(planted)
    cc_test(
        name = name,
        data = [":" + planted] + list(proof["data"]),
        args = [
            "'--proof=" + " ".join(proof["args"]) + "'",
            "--proof_program=$(rootpath :%s)" % planted,
        ],
        **kwargs
    )
