# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The calls tlc_test refuses.

Each *_refusal function returns the refusal message, or None for an
acceptable call; tlc.bzl passes it to fail(). The messages are made by
refusal() of test/qemu/refusals.bzl (what is wrong; fix: what the author
changes; see where the requirement is stated).
third_party/tlaplus/testonly/refusals_test.bzl pins every message.
"""

load("//test/qemu:refusals.bzl", "refusal")

def tlc_outcomes_refusal(name, expect_deadlock, expect_violation):
    """Why tlc_test(name) refuses to expect a deadlock and a violation."""
    if expect_deadlock and expect_violation:
        return refusal(
            "tlc_test %s: expect_deadlock and expect_violation are two " %
            name + "different outcomes",
            "say one: drop expect_deadlock, or drop expect_violation",
            "third_party/tlaplus/tlc.bzl, \"tlc_test: expect_deadlock\"",
        )
    return None

def tlc_resources_refusal(name, resources, classes):
    """Why tlc_test(name) refuses `resources`, given the class names."""
    if resources not in classes:
        return refusal(
            "tlc_test %s: resources must be one of %s, got %r" % (
                name,
                sorted(classes),
                resources,
            ),
            "set resources to one of %s" % sorted(classes),
            "third_party/tlaplus/tlc.bzl, \"tlc_test: resources\"",
        )
    return None

def tlc_workers_refusal(name, resources, workers, resource_sets):
    """Why tlc_test(name) refuses `workers`, given the pairs with a claim."""
    if (resources, workers) not in resource_sets:
        return refusal(
            "tlc_test %s: no claim for %d workers of the class %s" % (
                name,
                workers,
                resources,
            ),
            "add the pair to TLC_RESOURCE_SETS",
            "third_party/tlaplus/tlc.bzl, \"tlc_test: workers\"",
        )
    return None

def tlc_inputs_refusal(name, basenames):
    """Why tlc_test(name) refuses its files, given their basenames."""
    for i, basename in enumerate(basenames):
        if basename in basenames[:i]:
            return refusal(
                "tlc_test %s: two of its files are named %s, and TLC reads " %
                (name, basename) + "all modules from one directory",
                "rename one of them",
                "third_party/tlaplus/tlc.bzl, \"tlc_test: srcs\"",
            )
    return None
