# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Debian's valgrind, which sees what a program does.

The pin and the licence are in README.md. A repository rule, because
http_archive unpacks the package and not the data.tar.xz in it.
"""

_BUILD = """\
load("@rules_cc//cc:defs.bzl", "cc_library")

package(
    default_testonly = 1,
    default_visibility = ["//visibility:public"],
)

exports_files([
    "bin/valgrind.bin",
    # What valgrind.bin looks for in the directory that VALGRIND_LIB names.
    "libexec/valgrind/callgrind-amd64-linux",
    "libexec/valgrind/default.supp",
    "libexec/valgrind/lackey-amd64-linux",
    "libexec/valgrind/vgpreload_core-amd64-linux.so",
])

# The requests that a program makes of callgrind. BSD-style: the programs, which
# are GPL, stay processes of their own.
cc_library(
    name = "callgrind_h",
    hdrs = [
        "include/valgrind/callgrind.h",
        "include/valgrind/valgrind.h",
    ],
    includes = ["include/valgrind"],
    target_compatible_with = ["@platforms//cpu:x86_64"],
)
"""

def _valgrind_impl(rctx):
    rctx.download_and_extract(
        rctx.attr.url,
        "package",
        sha256 = rctx.attr.sha256,
        type = "deb",
    )
    rctx.extract("package/data.tar.xz", strip_prefix = "usr")
    rctx.delete("package")
    rctx.file("BUILD.bazel", _BUILD)
    return rctx.repo_metadata(reproducible = True)

valgrind = repository_rule(
    implementation = _valgrind_impl,
    attrs = {
        "sha256": attr.string(mandatory = True),
        "url": attr.string(mandatory = True),
    },
)
