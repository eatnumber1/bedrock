# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test of how many instructions operations take (instruction_counts.h).

    instruction_counts_test(
        name = "instruction_counts_test",
        srcs = ["instruction_counts_test.cc"],
        pins = "instruction_counts.txt",
        deps = [":what_it_counts", "@googletest//:gtest_main"],
    )

A new one starts with an empty file for `pins`, and its failure says what
belongs there.
"""

load("//bedrock/testonly:rebuilt_test.bzl", "rebuilt_test", "rebuilt_test_rule")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")

_opt = transition(
    implementation = lambda _settings, _attr: {
        "//command_line_option:compilation_mode": "opt",
    },
    inputs = [],
    outputs = ["//command_line_option:compilation_mode"],
)

_FEATURES = "//command_line_option:features"

_opt_thin_lto = transition(
    implementation = lambda settings, _attr: {
        "//command_line_option:compilation_mode": "opt",
        _FEATURES: settings[_FEATURES] + ["thin_lto"],
    },
    inputs = [_FEATURES],
    outputs = ["//command_line_option:compilation_mode", _FEATURES],
)

_instruction_counts_test = rebuilt_test_rule(_opt)
_thin_lto_instruction_counts_test = rebuilt_test_rule(_opt_thin_lto)

_VALGRIND = str(Label("@valgrind//:bin/valgrind.bin"))
_CALLGRIND = str(Label("@valgrind//:libexec/valgrind/callgrind-amd64-linux"))
_VALGRIND_FILES = [
    _VALGRIND,
    _CALLGRIND,
    str(Label("@valgrind//:libexec/valgrind/default.supp")),
    str(Label("@valgrind//:libexec/valgrind/vgpreload_core-amd64-linux.so")),
]

def instruction_counts_test(name, pins, deps, data = [], thin_lto = False, **kwargs):
    """A cc_test that calls bedrock::ExpectPinnedInstructions.

    It is built as a release is, and with its own libc, whose instructions count
    too. valgrind runs neither a sanitizer's build nor one for coverage.

    Args:
      name: the test's name.
      pins: the file with the numbers.
      deps: the cc_test's. instruction_counts.h is added.
      data: the cc_test's.
      thin_lto: whether a release has ThinLTO.
      **kwargs: the cc_test's, but for args, features and
      target_compatible_with.
    """
    rebuilt_test(
        name = name,
        test_rule = _thin_lto_instruction_counts_test if thin_lto else _instruction_counts_test,
        compatible_with = HOST_ONLY_COMPATIBLE + select({
            Label("@platforms//cpu:x86_64"): [],
            "//conditions:default": [Label("@platforms//:incompatible")],
        }),
        data = data + [pins] + _VALGRIND_FILES,
        args = [
            "--instruction_pins=$(rootpath %s)" % pins,
            "--valgrind=$(rootpath %s)" % _VALGRIND,
            "--callgrind=$(rootpath %s)" % _CALLGRIND,
        ],
        features = ["fully_static_link"],
        deps = deps + [str(Label("//bedrock/testonly:instruction_counts"))],
        **kwargs
    )
