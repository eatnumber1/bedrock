# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The calls style_findings_here refuses, and what it says."""

def _join(what, fix, rule):
    return "%s; fix: %s; see %s" % (what, fix, rule)

def refusal_problem(what, fix, rule):
    """The message refusal() fails with for these arguments, or None.

    Starlark can check that the three are non-empty strings and that `rule`
    starts with the path of a .md or .bzl file (then, optionally, a #anchor,
    or a comma and a quoted section). It cannot check that the file exists
    or holds the anchor or section: //tools:repo_shape_test checks that of
    every `rule` written as a string literal.
    """
    fix_it = _join(
        "refusal(): %s",
        "give what, fix and a rule path such as " +
        "tools/README.md",
        "tools/refusals.bzl, \"refusal: rule\"",
    )
    for argument, value in [("what", what), ("fix", fix), ("rule", rule)]:
        if type(value) != "string" or not value.strip():
            return fix_it % ("%s is not a non-empty string" % argument)
    path = rule.split(" ")[0].rstrip(",").split("#")[0]
    if not path.endswith((".md", ".bzl")) or path[0] == "/" or ".." in path:
        return fix_it % (
            "rule %s does not start with a relative .md or .bzl path" % rule
        )
    return None

def refusal(what, fix, rule):
    """The message of a refusal: "WHAT; fix: FIX; see RULE".

    Args:
        what: what is wrong with the call.
        fix: what the author changes: the attribute, the value, the list and
            the entry.
        rule: the file that states the requirement: a path under docs/rules
            or the README or .bzl that does, then optionally `#anchor` or
            `, "Section"` (a heading of the README, or `macro: arg` for an
            argument the .bzl documents).

    Returns:
        The message, for fail().
    """
    problem = refusal_problem(what, fix, rule)
    if problem:
        fail(problem)
    return _join(what, fix, rule)

def shared_names_refusal(name, target):
    """Why shared_names_test refuses a target that the plain build cannot
    have: Bazel would skip the test, and nobody would hear of it."""
    return refusal(
        "%s: %s is not compatible with the plain build" % (name, target),
        "take it out of targets",
        "tools/type_names/type_names.bzl, \"shared_names_test: targets\"",
    )

def style_constraint_refusal(name, constraint):
    """Why style_findings_here refuses a target_compatible_with that is no
    select(): it holds in every build or in none."""
    return refusal(
        "%s: target_compatible_with %s holds in no build" % (
            name,
            constraint,
        ),
        "write it as a select() over //conditions:default, " +
        "//tools/build_settings:asan_build or //tools/build_settings:ubsan_build",
        "tools/style_checks.bzl, \"_build_of: compatible\"",
    )

def style_build_refusal(name, constraint):
    """Why style_findings_here refuses a select() with no arm that holds in
    the plain (x86-64), asan or ubsan build: a target incompatible with the
    CPU the checks run on is one of them, since analysed as it is it would
    make //tools:style_checks_test incompatible, which Bazel skips."""
    return refusal(
        "%s: target_compatible_with %s holds in no build " % (
            name,
            constraint,
        ) + "style_findings knows (plain on x86-64, asan, ubsan)",
        "make an arm of the select one of those builds: " +
        "//conditions:default, //tools/build_settings:asan_build or " +
        "//tools/build_settings:ubsan_build (a sum of selects and lists holds in a " +
        "build only if every term does: write one select, the arms merged)",
        "tools/style_checks.bzl, \"_build_of: compatible\"",
    )
