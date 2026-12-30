# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""guest_tables: what a repository has measured and decided of its guest tests.

A repository makes one and gives it to each of its guest tests as `tables`.
This one's own tests need not: they have their rows in guest_limits.bzl and
kernel_variants.bzl. A label is written "//package:name", in any repository.
"""

def guest_tables(
        limits = {},
        unmeasured = [],
        push = {},
        not_on = {},
        needs = None,
        refuse_idle_qemu = False):
    """The tables of the guest tests of a repository.

    Args:
        limits: the timeout class of each test, rows as those of GUEST_LIMITS
            (guest_limits.bzl).
        unmeasured: the labels of the tests with no usable measurement, whose
            class is "eternal". A test in neither is refused.
        push: which variant on another kernel is tagged for every push, and
            why, as PUSH (kernel_variants.bzl).
        not_on: which test has no variant on a kernel, and why, as NOT_ON
            (kernel_variants.bzl).
        needs: the label of the file that says what each test needs of its
            environment, rows as those of test_needs.txt, which the runner of
            a `_uml` target reads; None for this repository's.
        refuse_idle_qemu: whether to enforce the measured idle threshold
            for QEMU tests in this table (test/qemu/README.md).

    Returns:
        The struct, for `tables`.
    """
    return struct(
        limits = limits,
        unmeasured = unmeasured,
        push = push,
        not_on = not_on,
        needs = needs,
        refuse_idle_qemu = refuse_idle_qemu,
    )
