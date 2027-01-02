# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test of what two requests that run at once share (shared_memory.h).

    shared_memory_test(
        name = "shared_memory_test",
        srcs = ["shared_memory_test.cc"],
        list = "shared_memory.txt",
        deps = [":what_it_compares", "@googletest//:gtest_main"],
    )

A new one starts with an empty file for `list`, and its failure says what
belongs there.
"""

load("//bedrock/testonly:rebuilt_test.bzl", "rebuilt_test", "rebuilt_test_rule")
load("//third_party/llvm/features:release_features.bzl", "RELEASE_FEATURES")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")

_COPT = "//command_line_option:copt"
_FEATURES = "//command_line_option:features"
_MODE = "//command_line_option:compilation_mode"
_STRIP = "//command_line_option:strip"

# As a release is, with the types of everything.
_debug_release = transition(
    implementation = lambda settings, _attr: {
        _COPT: settings[_COPT] + ["-g", "-fstandalone-debug"],
        _FEATURES: settings[_FEATURES] + RELEASE_FEATURES,
        _MODE: "opt",
        _STRIP: "never",
    },
    inputs = [_COPT, _FEATURES],
    outputs = [_COPT, _FEATURES, _MODE, _STRIP],
)

_shared_memory_test = rebuilt_test_rule(_debug_release)

_VALGRIND = str(Label("@valgrind//:bin/valgrind.bin"))
_LACKEY = str(Label("@valgrind//:libexec/valgrind/lackey-amd64-linux"))
_DWARFDUMP = str(Label("@llvm_release//:bin/llvm-dwarfdump"))
_SYMBOLIZER = str(Label("@llvm_release//:bin/llvm-symbolizer"))
_FILES = [
    _VALGRIND,
    _LACKEY,
    str(Label("@valgrind//:libexec/valgrind/default.supp")),
    str(Label("@valgrind//:libexec/valgrind/vgpreload_core-amd64-linux.so")),
    _DWARFDUMP,
    str(Label("@llvm_release//:llvm-dwarfdump")),
    _SYMBOLIZER,
    str(Label("@llvm_release//:symbolizer")),
]

def shared_memory_test(name, list, deps, data = [], **kwargs):
    """A cc_test that calls bedrock::ExpectSharedMemory.

    Everything that it links is compiled once more, with debug information.

    Args:
      name: the test's name.
      list: the file with what is shared.
      deps: the cc_test's. shared_memory.h is added.
      data: the cc_test's.
      **kwargs: the cc_test's, but for args, features, malloc
      and target_compatible_with.
    """
    rebuilt_test(
        name = name,
        test_rule = _shared_memory_test,
        compatible_with = HOST_ONLY_COMPATIBLE + select({
            Label("@platforms//cpu:x86_64"): [],
            "//conditions:default": [Label("@platforms//:incompatible")],
        }),
        data = data + [list] + _FILES,
        args = [
            "--shared_list=$(rootpath %s)" % list,
            "--valgrind=$(rootpath %s)" % _VALGRIND,
            "--lackey=$(rootpath %s)" % _LACKEY,
            "--dwarfdump=$(rootpath %s)" % _DWARFDUMP,
            "--symbolizer=$(rootpath %s)" % _SYMBOLIZER,
        ],
        features = ["fully_static_link"],
        malloc = str(Label("//bedrock/testonly:traced_malloc")),
        deps = deps + [str(Label("//bedrock/testonly:shared_memory"))],
        **kwargs
    )
