# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Analysis test of optimized_binary: its binary is built as a release is.

Nothing else here notices if it is not: the binary still works, and is slower.
"""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")

_CompilesInfo = provider(
    doc = "How a binary's own sources are compiled.",
    fields = {"compiles": "list of the command lines"},
)

def _compiles_impl(target, ctx):
    forwarded = getattr(ctx.rule.attr, "binary", None)
    if forwarded:
        return [forwarded[_CompilesInfo]]
    return [_CompilesInfo(compiles = [
        a.argv
        for a in target.actions
        if a.mnemonic == "CppCompile"
    ])]

_compiles = aspect(
    implementation = _compiles_impl,
    attr_aspects = ["binary"],
)

def _released_impl(ctx):
    env = analysistest.begin(ctx)
    compiles = analysistest.target_under_test(env)[_CompilesInfo].compiles
    asserts.true(env, compiles, "the binary compiles no source")
    for argv in compiles:
        for flag in ["-DNDEBUG", "-fomit-frame-pointer"]:
            asserts.true(env, flag in argv, "%s missing from %s" % (flag, argv))
    return analysistest.end(env)

optimized_binary_released_test = analysistest.make(
    _released_impl,
    extra_target_under_test_aspects = [_compiles],
)
