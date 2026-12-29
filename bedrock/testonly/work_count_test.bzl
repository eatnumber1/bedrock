# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test that can ask how much a thread has computed (work_count.h)."""

load("//bedrock/testonly:rebuilt_test.bzl", "rebuilt_test", "rebuilt_test_rule")

def _counted_impl(settings, _attr):
    return {
        "//command_line_option:copt": settings["//command_line_option:copt"] +
                                      ["-fsanitize-coverage=trace-pc-guard"],
        # Asserts are no work of a release.
        "//command_line_option:compilation_mode": "opt",
    }

_counted = transition(
    implementation = _counted_impl,
    inputs = ["//command_line_option:copt"],
    outputs = [
        "//command_line_option:copt",
        "//command_line_option:compilation_mode",
    ],
)

_work_count_test = rebuilt_test_rule(_counted)

def work_count_test(name, deps, **kwargs):
    """A cc_test in which all but libc and the C++ library counts its blocks.

    It is the program itself that is built once more with the counting, so use
    it for a test of how much work something is, and not for others. A coverage
    run does not see what it runs.

    Args:
      name: the test's name.
      deps: the cc_test's. work_count.h is added.
      **kwargs: the cc_test's, but for target_compatible_with.
    """
    rebuilt_test(
        name = name,
        test_rule = _work_count_test,
        deps = deps + [str(Label("//bedrock/testonly:work_count"))],
        **kwargs
    )
