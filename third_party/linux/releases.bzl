# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Every stable release of Linux since 6.14, for a package of any module.

    load("@bedrock//third_party/linux:linux.bzl", "linux_prepared_tree_run")
    load("@bedrock//third_party/linux:releases.bzl", "linux_release")

    linux_prepared_tree_run(
        name = "compiled",
        config = linux_release("6.14.3").config,
        release_patch = linux_release("6.14.3").patch,
        tarball = linux_release("6.14.3").tarball,
        ...
    )
"""

load("@linux_releases//:releases.bzl", _RELEASES = "RELEASES")
load(":linux.bzl", "linux_config")

# Oldest first.
RELEASES = _RELEASES

# The architectures that a release has a .config for, as make's ARCH names them,
# besides x86_64: the defconfig that each starts from, and what it needs beside
# arch/fuse.config. They differ from x86-64 where the FUSE protocol does: arm64
# in the flags of open(2), mips (here 32-bit and big-endian) also in the numbers
# of errors and ioctls, and in the size of a pointer.
_ARCHES = {
    "arm64": struct(
        base = "defconfig",
        fragments = [],
    ),
    "mips": struct(
        base = "malta_defconfig",
        fragments = ["arch/mips.config"],
    ),
}
ARCHES = ["x86_64"] + _ARCHES.keys()

def _at_least(release, series):
    numbers = [int(part) for part in release.split(".")[:2]]
    return numbers >= series

def linux_release(release, arch = "x86_64"):
    """The labels of what the tree of `release` is made from.

    Args:
      release: one of RELEASES, as kernel.org writes it: 6.14, 6.14.3.
      arch: one of ARCHES.

    Returns:
      A struct of tarball, patch (None for the first release of a series: both
      are linux_prepared_tree_run's arguments, and so is arch) and config: for
      x86_64 the .config of a guest's kernel of that release, and for another
      architecture its defconfig with FUSE over io_uring.
    """
    if release not in RELEASES:
        fail("%s is not in third_party/linux/releases.txt" % release)
    if arch not in ARCHES:
        fail("%s is not one of %s" % (arch, ARCHES))
    return struct(
        tarball = Label("@linux_releases//:%s_tarball" % release),
        patch = Label("@linux_releases//:%s_patch" % release) if release.count(".") == 2 else None,
        config = Label("//third_party/linux:release_%s_config" % (
            release if arch == "x86_64" else "%s_%s" % (release, arch)
        )),
    )

def linux_release_configs(name, fragment, fragment_from_7_0, visibility):
    """Defines the .config of each of RELEASES, for each of ARCHES.

    `:NAME_RELEASE_config` is x86-64's, and `:NAME_RELEASE_ARCH_config` that of
    another architecture.

    Args:
      name: what the names begin with.
      fragment: the kernel_fragment of x86-64's releases before 7.0.
      fragment_from_7_0: that of its others.
      visibility: of every target.
    """
    for release in RELEASES:
        source = linux_release(release)
        linux_config(
            name = "%s_%s_config" % (name, release),
            base = "tinyconfig",
            fragments = [fragment_from_7_0 if _at_least(release, [7, 0]) else fragment],
            release_patch = source.patch,
            tarball = source.tarball,
            # Each is a build of minutes that only its users need.
            tags = ["manual"],
            visibility = visibility,
        )
        for arch, options in _ARCHES.items():
            linux_config(
                name = "%s_%s_%s_config" % (name, release, arch),
                arch = arch,
                base = options.base,
                fragments = ["arch/fuse.config"] + options.fragments,
                release_patch = source.patch,
                tarball = source.tarball,
                tags = ["manual"],
                visibility = visibility,
            )
