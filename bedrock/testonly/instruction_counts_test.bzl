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

load("//bedrock/testonly:released_test.bzl", "released_test")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")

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
    released_test(
        name = name,
        thin_lto = thin_lto,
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
