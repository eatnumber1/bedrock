# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The kernel variants of a guest test: it runs on the series we build.

dcfs supports Linux 6.12 and later, and a guest test runs on the default
kernel (6.18). qemu_test and qemu_cc_test declare, beside every such test, a
variant of its QEMU target on each other series kernel, from one list
(VARIANT_KERNELS): `NAME_6_12` on the 6.12 minimum and `NAME_latest` on the
newest. A test opts out with `kernel_series = "reason"` (a native oracle, a
harness self-test that starts no dcfs, a test about one kernel, an expensive
family the owner of CI sizes), and a package refuses a default-kernel test
with neither its variants nor a reason (kernel_missing_refusal). A variant is
the same rule with another kernel: the one binary, image and guest script, so
it adds one rule and no build action.

Development is on 6.18 alone (russ, 2026-12-22: "run only against 6.18 in
normal development, and use CI to detect regressions against other kernel
versions"), so no variant is in the default `bazel test //...`: all are
`manual` and tagged `dcfs-kernel-6-12` or `dcfs-kernel-7-3`. CI runs them by
tag (ci_test_driver --tag=T --include-manual), in two sets: the PUSH SET (PUSH
below, and every variant of a kernel facts test) is also tagged
`dcfs-kernel-push`, chosen by what differs between kernels, each with its
reason, and runs in every landing (//:presubmit holds it, and Bazel's cache
serves what a change does not reach) and on every push to main; the FULL SET is
every variant, and runs nightly, one tag for each kernel.

A change of dcfs takes most variants out of the cache (dir_cache_fs.cc: 596 of
the 841 of //test/qemu), so the gate runs that fixed set alone. A guest test
outside it that is green on 6.18 and red on another kernel is found by the
night after the push.

A variant is plain-only (PLAIN_ONLY_COMPATIBLE): the sanitizer and coverage
builds run the test on the default kernel, where their findings are the same.
The push set's are not: CI also runs that set under asan and ubsan, nightly,
since it holds what differs between the kernels (a btrfs that can be stopped).

Only the tests declared by qemu_test and qemu_cc_test have variants. The
trace tests of formal/trace.bzl (tla_trace_test) have none: they run the
default kernel alone (row F3050 asks for it on the others). A UML target
has its own `NAME_uml_latest` twin when the
test has no `kernel_series` opt-out or explicit UML kernel. That twin is
plain-only and manual, and bedrock's `other_kernels` suite runs it in
presubmit. An entry of PUSH for `NAME_uml` on `latest` puts the twin in the
push set, as an entry for `NAME` does with the QEMU variant.
The rows of test/qemu/test_needs.txt are the base test's: a variant has none
of its own (tools:test_needs_test reads them from the base), so a need that a
series lacks (6.18's fuse_io_uring) puts the test in NOT_ON for that kernel,
which the same check enforces. A variant's timeout class is its own row of
GUEST_LIMITS if it has one, else its base's.
"""

load("//test/env:kernel.bzl", "DEFAULT_KERNEL", "KERNEL_RELEASES", "kernel_label")
load("//test/qemu:host_only.bzl", "PLAIN_ONLY_COMPATIBLE")
load("//test/qemu:refusals.bzl", "kernel_series_refusal")

# The series kernels a variant runs on, beside the default's.
VARIANT_KERNELS = ["6_12", "latest"]

# The kernels that are a series kernel with one more option, by label: the
# name that follows the series in their variants' kernels (kernel_6_12_shrinker
# is the 6.12 kernel with CONFIG_SHRINKER_DEBUG). A test on one has its
# variants on the same flavour of each series, from the series' own list.
FLAVOURS = {
    "//test/env:kernel_shrinker": "shrinker",
}

# The tag of a kernel's variants: the version the kernel is.
KERNEL_TAGS = {
    "6_12": "dcfs-kernel-6-12",
    "latest": "dcfs-kernel-7-3",
}

# The tag of a test on the default kernel, and the marker of one that gives
# the reason it has no variants.
DEFAULT_KERNEL_TAG = "dcfs-kernel-6-18"
OFF_TAG = "dcfs-kernel-series-off"

# The tag of the push set: the variants CI runs on every push to main.
PUSH_TAG = "dcfs-kernel-push"

# The push set, beside every variant of a kernel facts test (kernel_facts.bzl):
# label of the base test -> kernel -> why this test is on that kernel in every
# push. The choice is by what differs between kernels (writeback, syncfs,
# forget, passthrough, INIT, readdir, mount, revalidation, crash recovery,
# NFS): each reason names the part of the kernel its test depends on, which
# fs/fuse and the file systems changed between them.
PUSH = {}

# The variants that do not exist: label of the base test -> kernel -> the
# kernel and the change behind it (a commit or a source line), or the
# failure that keeps the test off the kernel until it is fixed.
NOT_ON = {}

def facts_variant_tags(series):
    """The tags of a kernel facts test's variant on `series`: all are pushed.

    Args:
        series: the kernel's name, "6_18", "6_12" or "latest".

    Returns:
        [] for the default kernel; else the kernel's tag, the push tag and
        `manual`, which keeps the variant out of a local `bazel test //...`.
    """
    if series not in VARIANT_KERNELS:
        return []
    return [KERNEL_TAGS[series], PUSH_TAG, "manual"]

def uml_latest_plan(label, tags, push):
    """The parts of the newest kernel's twin of a UML target.

    Args:
        label: of the UML target, "//package:name_uml".
        tags: of the UML target.
        push: the PUSH table.

    Returns:
        A dict, as one of kernel_variant_plan's: tags (the target's, the
        kernel's, the push tag if the push set has the twin, and `manual`)
        and plain_only.
    """
    pushed = [PUSH_TAG] if "latest" in push.get(label, {}) else []
    return {
        "tags": tags + [KERNEL_TAGS["latest"]] + pushed + ["manual"],
        "plain_only": not pushed,
    }

def kernel_variant_plan(label, name, tags, push, not_on, flavour = None):
    """The variants of the test `label`, as a list of their parts.

    Args:
        label: of the base test, "//package:name".
        name: of the base test.
        tags: of the base test.
        push: the PUSH table.
        not_on: the NOT_ON table.
        flavour: None, or the name of the kernel flavour the test is on
            (FLAVOURS): its variants are on that flavour of each series.

    Returns:
        A list of dicts, one for each variant: name, kernel (its label),
        release (what `uname -r` prints on it), tags (the base's, the
        kernel's, the push tag if the push set has it, and manual) and
        plain_only (whether the sanitizer and coverage builds leave it out:
        all but the push set's).
    """
    plan = []
    for series in VARIANT_KERNELS:
        if series in not_on.get(label, {}):
            continue
        variant_tags = tags + [KERNEL_TAGS[series]]
        if series in push.get(label, {}):
            variant_tags.append(PUSH_TAG)
        if "manual" not in tags:
            variant_tags.append("manual")
        plan.append({
            "name": name + "_" + series,
            "kernel": kernel_label(series + ("_" + flavour if flavour else "")),
            "release": KERNEL_RELEASES[series],
            "tags": variant_tags,
            "plain_only": PUSH_TAG not in variant_tags,
        })
    return plan

def kernel_series(name, kernel, tags, off, package, tables = None):
    """The tags of a guest test, and its variants on the other kernels.

    Every guest test on the default kernel has its variants, unless it gives
    the reason it has none; one on another kernel (no NFS, failslab) is not
    of the series, unless the kernel is a flavour of the series (FLAVOURS).

    Args:
        name: of the test.
        kernel: its kernel label.
        tags: its tags.
        off: None, or the reason the test has no variants.
        package: the package being loaded.
        tables: another repository's guest_tables (guest_tables.bzl), whose
            `push` and `not_on` it goes by; None for this one's.

    Returns:
        A dict: tags (the test's, with the tag of the default kernel, and the
        opt-out's marker when `off`), variants (kernel_variant_plan's dicts,
        each with its target_compatible_with).
    """
    problem = kernel_series_refusal(name, off)
    if problem:
        fail(problem)

    # Another repository writes the label with this one's name before it.
    kernel_of = Label(kernel)
    flavours = {Label(label): flavour for label, flavour in FLAVOURS.items()}
    flavour = flavours.get(kernel_of)
    if kernel_of != Label(kernel_label(DEFAULT_KERNEL)) and not flavour:
        return {"tags": tags, "variants": []}
    base_tags = tags + [DEFAULT_KERNEL_TAG]
    if off:
        return {"tags": base_tags + [OFF_TAG], "variants": []}
    label = "//%s:%s" % (package, name)
    push = tables.push if tables else PUSH
    not_on = tables.not_on if tables else NOT_ON
    plan = kernel_variant_plan(label, name, tags, push, not_on, flavour)
    for variant in plan:
        variant["target_compatible_with"] = (
            PLAIN_ONLY_COMPATIBLE if variant["plain_only"] else []
        )
    return {"tags": base_tags, "variants": plan}
