# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test whose program is built as a release is, whatever the invocation.

So with the features of //third_party/llvm/features:release_features.bzl.
"""

load("//bedrock/testonly:rebuilt_test.bzl", "rebuilt_test", "rebuilt_test_rule")
load("//third_party/llvm/features:release_features.bzl", "RELEASE_FEATURES")

_FEATURES = "//command_line_option:features"

_opt = transition(
    implementation = lambda settings, _attr: {
        "//command_line_option:compilation_mode": "opt",
        _FEATURES: settings[_FEATURES] + RELEASE_FEATURES,
    },
    inputs = [_FEATURES],
    outputs = ["//command_line_option:compilation_mode", _FEATURES],
)

_opt_thin_lto = transition(
    implementation = lambda settings, _attr: {
        "//command_line_option:compilation_mode": "opt",
        _FEATURES: settings[_FEATURES] + RELEASE_FEATURES + ["thin_lto"],
    },
    inputs = [_FEATURES],
    outputs = ["//command_line_option:compilation_mode", _FEATURES],
)

_released_test = rebuilt_test_rule(_opt)
_thin_lto_released_test = rebuilt_test_rule(_opt_thin_lto)

def released_test(name, thin_lto = False, **kwargs):
    """A cc_test whose program is built as a release is.

    Args:
      name: the test's name.
      thin_lto: whether the release has ThinLTO.
      **kwargs: rebuilt_test's.
    """
    rebuilt_test(
        name = name,
        test_rule = _thin_lto_released_test if thin_lto else _released_test,
        **kwargs
    )
