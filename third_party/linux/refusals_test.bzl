# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Pins every refusal of qemu_kernel, and what parse_releases reads.

One skylib unit test per refusal, each asserting the exact message
(third_party/linux/refusals.bzl); qemu_kernel.bzl passes it to fail().
"""

load("@bazel_skylib//lib:unittest.bzl", "asserts", "unittest")
load(":parse_releases.bzl", "parse_releases")
load(":refusals.bzl", "kernel_release_refusal")

def _release_impl(ctx):
    env = unittest.begin(ctx)
    asserts.equals(env, None, kernel_release_refusal("k", "6.18.2"))
    for release in ["6.18", "6.18.2.1", "6.18.x", "6.19-rc1", "6.18.", ""]:
        asserts.equals(
            env,
            "release %r of k is not a stable MAJOR.MINOR.PATCH release; " %
            release + "fix: set release to what `uname -r` prints for the " +
            "pinned stable release, three numbers joined by dots; see " +
            "third_party/linux/qemu_kernel.bzl, \"qemu_kernel: release\"",
            kernel_release_refusal("k", release),
        )
    return unittest.end(env)

_release_test = unittest.make(_release_impl)

_A = "a" * 64
_B = "b" * 64
_C = "c" * 64

# No proof: parse_releases is Starlark, which bedrock/proof, a prover of LLVM
# bitcode, cannot read.
def _releases_impl(ctx):
    env = unittest.begin(ctx)
    releases, error = parse_releases("\n".join([
        "# words",
        "",
        _A + "  linux-6.14.tar.xz",
        _B + "  patch-6.14.10.xz",
        _C + "  linux-7.0.tar.xz",
        "",
    ]))
    asserts.equals(env, None, error)
    asserts.equals(env, {
        "6.14": struct(
            patch = None,
            patch_sha256 = None,
            tarball = "linux-6.14.tar.xz",
            tarball_sha256 = _A,
        ),
        "6.14.10": struct(
            patch = "patch-6.14.10.xz",
            patch_sha256 = _B,
            tarball = "linux-6.14.tar.xz",
            tarball_sha256 = _A,
        ),
        "7.0": struct(
            patch = None,
            patch_sha256 = None,
            tarball = "linux-7.0.tar.xz",
            tarball_sha256 = _C,
        ),
    }, releases)
    first = _A + "  linux-6.14.tar.xz\n"
    for text, wanted in [
        (first + first, "6.14 is there twice"),
        (_A + "  patch-6.14.1.xz", "patch-6.14.1.xz comes before the tarball of its series"),
        (first + _B + "  patch-6.15.1.xz", "patch-6.15.1.xz comes before the tarball of its series"),
        ("abc  linux-6.14.tar.xz", "no sha256, two spaces and a file: \"abc  linux-6.14.tar.xz\""),
        ("g" * 64 + "  linux-6.14.tar.xz", "no sha256, two spaces and a file: \"" + "g" * 64 + "  linux-6.14.tar.xz\""),
    ] + [
        (_A + "  " + name, "neither linux-A.B.tar.xz nor patch-A.B.C.xz: \"%s\"" % name)
        for name in [
            "linux-6.14.1.tar.xz",
            "linux-6.14.tar.gz",
            "linux-6.15-rc1.tar.xz",
            "patch-6.14.xz",
            "patch-6.14.01.xz",
            "patch-6.14.1.2.xz",
            "",
        ]
    ]:
        asserts.equals(env, (None, wanted), parse_releases(text))
    return unittest.end(env)

_releases_test = unittest.make(_releases_impl)

def linux_refusals_test_suite(name):
    """Declares the small test of each refusal and a test_suite `name`."""
    release_test = name + "_release"
    _release_test(name = release_test, size = "small", timeout = "short")
    releases_test = name + "_releases"
    _releases_test(name = releases_test, size = "small", timeout = "short")
    native.test_suite(name = name, tests = [release_test, releases_test])
