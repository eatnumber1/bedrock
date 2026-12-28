# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""This module's own macro over qemu_cc_test, as one with a daemon has it."""

load("@bedrock//test/qemu:qemu_cc_test.bzl", "qemu_cc_test")

def named_test(name, programs = {}, **kwargs):
    """qemu_cc_test(name, ...) whose guest has this module's program."""
    qemu_cc_test(
        name = name,
        programs = {"whoami": ":whoami"} | programs,
        **kwargs
    )
