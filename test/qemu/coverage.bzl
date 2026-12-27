# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Coverage plumbing of the QEMU test macros (step 7.2).

Under `bazel coverage` the test binaries and dcfs are built with clang's
source-based coverage; the guest writes their .profraw files, tars them onto
an extra virtio disk, and run_qemu turns them into an lcov file in
COVERAGE_DIR (scripts/cov-lcov.sh). In any other build these return nothing.
"""

load("//test/qemu:labels.bzl", "own", "own_rootpath")

COVERAGE_BUILD = own("//tools/build_settings:coverage_build")

def e2e_coverage_objects():
    """The measured binaries of :initramfs."""
    return [own("//tools/base:testutil")]

_TOOLS = [
    own("//test/qemu:cov_collect"),
    own("//test/qemu:scripts/cov-lcov.sh"),
    own("@llvm_release//:bin/llvm-cov"),
    own("@llvm_release//:bin/llvm-profdata"),
    own("@llvm_release//:llvm-cov"),
    own("@llvm_release//:llvm-profdata"),
]

def coverage_data(objects):
    """Runfiles for run_qemu's coverage step: the LLVM tools and the instrumented binaries."""
    return select({
        COVERAGE_BUILD: _TOOLS + objects,
        "//conditions:default": [],
    })

def coverage_args(objects):
    """run_qemu flags naming the tools and the instrumented binaries."""
    return select({
        COVERAGE_BUILD: [
            "--cov-collect",
            own_rootpath("//test/qemu:cov_collect"),
            "--cov-script",
            own_rootpath("//test/qemu:scripts/cov-lcov.sh"),
            "--cov-llvm-profdata",
            own_rootpath("@llvm_release//:bin/llvm-profdata"),
            "--cov-llvm-cov",
            own_rootpath("@llvm_release//:bin/llvm-cov"),
        ] + [
            a
            for o in objects
            for a in ["--cov-object", "$(rootpath %s)" % o]
        ],
        "//conditions:default": [],
    })
