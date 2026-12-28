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

def _at_least(release, series):
    numbers = [int(part) for part in release.split(".")[:2]]
    return numbers >= series

def linux_release(release):
    """The labels of what the tree of `release` is made from.

    Args:
      release: one of RELEASES, as kernel.org writes it: 6.14, 6.14.3.

    Returns:
      A struct of tarball, patch (None for the first release of a series: both
      are linux_prepared_tree_run's arguments) and config, the x86-64 .config
      of a guest's kernel of that release.
    """
    if release not in RELEASES:
        fail("%s is not in third_party/linux/releases.txt" % release)
    return struct(
        tarball = Label("@linux_releases//:%s_tarball" % release),
        patch = Label("@linux_releases//:%s_patch" % release) if release.count(".") == 2 else None,
        config = Label("//third_party/linux:release_%s_config" % release),
    )

def linux_release_configs(name, fragment, fragment_from_7_0, visibility):
    """Defines `:NAME_RELEASE_config`, the x86-64 .config of each of RELEASES.

    Args:
      name: what the names begin with.
      fragment: the kernel_fragment of the releases before 7.0.
      fragment_from_7_0: that of the others.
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
