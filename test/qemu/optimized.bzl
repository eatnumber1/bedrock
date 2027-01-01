# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test binary built as a release is: `-c opt`, whatever the invocation.

`bazel test` builds with -O2 but with the asserts (.bazelrc), and a count of
those instructions is not of what users run. `optimized_binary` forwards a
binary built in the configuration of `--compilation_mode=opt` (its whole
dependency graph: the transition is on this rule), so a plain `bazel test` gets
the release's code, with the toolchain's features of a release. Used by
`qemu_cc_test(optimized = True)` (the instruction counts).
"""

load("//third_party/llvm/features:release_features.bzl", "RELEASE_FEATURES")

_FEATURES = "//command_line_option:features"

def _opt_impl(settings, _attr):
    return {
        "//command_line_option:compilation_mode": "opt",
        _FEATURES: settings[_FEATURES] + RELEASE_FEATURES,
    }

_opt = transition(
    implementation = _opt_impl,
    inputs = [_FEATURES],
    outputs = ["//command_line_option:compilation_mode", _FEATURES],
)

def _optimized_binary_impl(ctx):
    binary = ctx.attr.binary[DefaultInfo].files.to_list()[0]
    out = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.run(
        executable = ctx.executable._copy_file,
        inputs = [binary],
        outputs = [out],
        arguments = [binary.path, out.path],
        mnemonic = "CopyOptimizedBinary",
    )
    return [DefaultInfo(files = depset([out]), executable = out)]

optimized_binary = rule(
    implementation = _optimized_binary_impl,
    cfg = _opt,
    attrs = {
        "binary": attr.label(mandatory = True),
        "_copy_file": attr.label(
            default = "//tools/copy_file",
            executable = True,
            cfg = "exec",
        ),
    },
)
