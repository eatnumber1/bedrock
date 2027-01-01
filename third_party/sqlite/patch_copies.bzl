# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test that another project's copies of the patches are bedrock's."""

load("@bazel_skylib//rules:native_binary.bzl", "native_test")

def patch_copies_test(name, copies = None):
    """Fails unless `copies` are the patches of the bedrock that is pinned.

    Args:
      name: the test's name.
      copies: the project's patches. If not given, each `.patch` file of the
        package.
    """
    patches = Label("//third_party/sqlite:patches")
    if copies == None:
        copies = native.glob(["*.patch"])
    native_test(
        name = name,
        size = "small",
        timeout = "short",
        src = Label("//tools/same_files"),
        out = name + "_same_files",
        args = ["$(rootpaths %s)" % patches, "--"] +
               ["$(rootpaths %s)" % copy for copy in copies],
        data = [patches] + copies,
    )
