# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Pins every refusal of style_findings_here.

One skylib unit test per refusal, each asserting the exact message
(tools/refusals.bzl); the .bzl files of tools/ pass it to fail().
"""

load("@bazel_skylib//lib:unittest.bzl", "asserts", "unittest")
load("//tools/type_names:type_names.bzl", "cc_targets_of")
load(
    ":refusals.bzl",
    "shared_names_refusal",
    "style_build_refusal",
    "style_constraint_refusal",
)
load(":style_checks.bzl", "style_builds_of")

def _style_impl(ctx):
    env = unittest.begin(ctx)
    asserts.equals(
        env,
        "t: target_compatible_with (\"@@platforms//os:linux\",) holds in no " +
        "build; fix: write it " +
        "as a select() over //conditions:default, //tools/build_settings:asan_build " +
        "or //tools/build_settings:ubsan_build; see tools/style_checks.bzl, " +
        "\"_build_of: compatible\"",
        style_constraint_refusal(
            "t",
            "(\"@@platforms//os:linux\",)",
        ),
    )
    asserts.equals(
        env,
        "t: target_compatible_with select() holds in no build " +
        "style_findings knows (plain on x86-64, asan, ubsan); fix: make an " +
        "arm of the select one of those builds: //conditions:default, " +
        "//tools/build_settings:asan_build or //tools/build_settings:ubsan_build (a sum of " +
        "selects and lists holds in a build only if every term does: write " +
        "one select, the arms merged); see tools/style_checks.bzl, " +
        "\"_build_of: compatible\"",
        style_build_refusal("t", "select()"),
    )
    return unittest.end(env)

_style_test = unittest.make(_style_impl)

# `str(select)` as native.existing_rules() returns it. The checks run on
# x86-64 in a plain build: a target is analysed as it is only if its
# constraint holds there.
_INCOMPATIBLE = '("@platforms//:incompatible",)'

def _select(arms):
    return "select({" + ", ".join([
        'Label("%s"): %s' % (key, value)
        for key, value in arms
    ]) + "})"

def _build_impl(ctx):
    env = unittest.begin(ctx)
    cpu = "@@platforms//cpu:x86_64"
    default = "//conditions:default"
    asan_build = "//tools/build_settings:asan_build"
    everywhere = ["", "asan", "ubsan", "msan", "tsan"]
    one = _select([(cpu, "()"), (default, _INCOMPATIBLE)])
    asan = _select([(asan_build, "()"), (default, _INCOMPATIBLE)])
    empty = _select([(default, "()")])

    # The builds a select holds in; the first is where it is analysed.
    for text, builds in (
        (
            _select([(asan_build, _INCOMPATIBLE), (default, "()")]),
            ["", "ubsan", "msan", "tsan"],
        ),
        (one, everywhere),
        (_select([(cpu, "()"), (default, "()")]), everywhere),
        (asan, ["asan"]),
        (
            _select([("//tools/build_settings:tsan_build", "()"), (default, _INCOMPATIBLE)]),
            ["tsan"],
        ),
        (
            _select([("//tools/build_settings:plain_build", "()"), (default, _INCOMPATIBLE)]),
            [""],
        ),
    ):
        asserts.equals(env, builds, style_builds_of(text))

    # Incompatible with x86-64, where the checks run: no build holds it, and
    # the default arm's `()` is for the other CPUs. Analysed as it is it
    # would make //tools:style_checks_test incompatible, which Bazel skips and
    # `bazel test //tools:tree_checks` reports as passed.
    for arms in (
        [(cpu, _INCOMPATIBLE), (default, "()")],
        [("//tools/build_settings:coverage_build", "()"), (cpu, _INCOMPATIBLE), (default, "()")],
    ):
        asserts.equals(env, [], style_builds_of(_select(arms)))

    # What str() prints of a sum, as native.existing_rules() returns it: each
    # list is a select over //conditions:default, an empty one among them. A
    # sum holds in a build only if every term does: this one is incompatible
    # in the plain build by its first term, whatever its second says of
    # x86-64.
    asserts.equals(env, ["asan"], style_builds_of(asan + " + " + one))
    asserts.equals(
        env,
        [],
        style_builds_of(one + " + " + _select([(default, _INCOMPATIBLE)])),
    )
    asserts.equals(
        env,
        [],
        style_builds_of(
            _select([(default, '("@@platforms//os:linux",)')]) + " + " + one,
        ),
    )

    # The empty lists the macros add are no term.
    asserts.equals(env, everywhere, style_builds_of(one + " + " + empty))
    asserts.equals(
        env,
        everywhere,
        style_builds_of(empty + " + " + one + " + " + empty),
    )
    asserts.equals(env, ["asan"], style_builds_of(asan + " + " + empty))
    return unittest.end(env)

_build_test = unittest.make(_build_impl)

def _names_impl(ctx):
    env = unittest.begin(ctx)
    default = "//conditions:default"
    asan_build = "//tools/build_settings:asan_build"
    rules = {
        "a_filegroup": {"kind": "filegroup"},
        "everywhere": {"kind": "cc_library", "target_compatible_with": ()},
        "not_in_asan": {
            "kind": "cc_test",
            "target_compatible_with": _select([(asan_build, _INCOMPATIBLE), (default, "()")]),
        },
        "only_in_asan": {
            "kind": "cc_binary",
            "target_compatible_with": _select([(asan_build, "()"), (default, _INCOMPATIBLE)]),
        },
        "without_the_attribute": {"kind": "cc_library"},
    }
    asserts.equals(
        env,
        [":everywhere", ":not_in_asan", ":without_the_attribute"],
        cc_targets_of(rules),
    )
    asserts.equals(
        env,
        "t: :a is not compatible with the plain build; fix: take it out of " +
        "targets; see tools/type_names/type_names.bzl, " +
        "\"shared_names_test: targets\"",
        shared_names_refusal("t", ":a"),
    )
    return unittest.end(env)

_names_test = unittest.make(_names_impl)

_TESTS = {
    "names": _names_test,
    "style": _style_test,
    "build": _build_test,
}

def tools_refusals_test_suite(name):
    """Declares one small test per refusal and a test_suite `name` of them."""
    names = []
    for test, test_rule in _TESTS.items():
        test_name = name + "_" + test
        test_rule(name = test_name, size = "small", timeout = "short")
        names.append(test_name)
    native.test_suite(name = name, tests = names)
