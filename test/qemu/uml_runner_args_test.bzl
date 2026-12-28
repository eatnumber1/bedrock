# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What a `_uml` target is given to say what its test needs (qemu_test.bzl)."""

load("@bazel_skylib//lib:unittest.bzl", "asserts", "unittest")
load("//test/qemu:labels.bzl", "own")
load("//test/qemu:qemu_test.bzl", "uml_runner_args", "uml_runner_data")

def _needs_impl(ctx):
    env = unittest.begin(ctx)
    ours = own("//test/qemu:test_needs.txt")
    for needs, file in [
        (None, ours),
        ("//x:needs.txt", "//x:needs.txt"),
    ]:
        # The memory is a select, so the arguments are read as text.
        args = str(uml_runner_args("//x:t", "//x:i", 128, 256, [], needs = needs))
        asserts.true(env, '"--needs", "$(rootpath %s)"' % file in args, args)
        data = str(uml_runner_data("//x:i", needs = needs))
        asserts.true(env, '"%s"' % file in data, data)
        asserts.equals(env, needs == None, '"%s"' % ours in data)
    return unittest.end(env)

_needs_test = unittest.make(_needs_impl)

def uml_runner_args_test_suite(name):
    """Declares the tests and a test_suite `name` of them."""
    _needs_test(name = name + "_needs", size = "small", timeout = "short")
    native.test_suite(name = name, tests = [name + "_needs"])
