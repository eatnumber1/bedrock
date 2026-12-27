# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""guest_rootfs: a Debian root file system image of a guest, of any packages.

What `rootfs` of qemu_test and guest_run takes. The packages are the caller's
own, so another module can have a guest with programs that this one lacks.
"""

load("//test/qemu:labels.bzl", "own", "own_location")

def guest_rootfs(
        name,
        packages,
        epoch,
        size = "768M",
        target_compatible_with = [],
        visibility = None):
    """An ext4 image of Debian packages.

    No maintainer script of a package runs. mkrootfs makes the few files of
    theirs that a guest needs (README.md, "Image assembly"): /bin/sh is a link to
    bash, so the packages have to have bash, and coreutils.

    Args:
        name: the target's name; the image is <name>.ext4.
        packages: the tar of the packages: "@SET//:flat" of an apt.install of
            rules_distroless with that dependency_set in the module's
            MODULE.bazel (test/other_module has one).
        epoch: seconds since 1970, later than each file of the packages, such as
            the time of the archive's snapshot. It is the image's clock.
        size: the image's size, with the unit K, M or G. The guest's own files
            go into what the packages leave of it.
        target_compatible_with: the target's.
        visibility: the target's.
    """
    native.genrule(
        name = name,
        testonly = True,
        srcs = [packages],
        outs = [name + ".ext4"],
        cmd = " ".join([
            own_location("//third_party/debian:mkrootfs"),
            "--flat $(location %s)" % packages,
            "--out $@",
            "--size " + size,
            "--mke2fs " + own_location("//test/env:mke2fs"),
            "--debugfs " + own_location("//test/env:debugfs"),
            "--mke2fs-conf " + own_location("//third_party/e2fsprogs:mke2fs.conf"),
            "--source-date-epoch %d" % epoch,
        ]),
        target_compatible_with = target_compatible_with,
        tools = [
            own("//third_party/debian:mkrootfs"),
            own("//third_party/e2fsprogs:mke2fs.conf"),
            own("//test/env:debugfs"),
            own("//test/env:host_tools_root"),
            own("//test/env:mke2fs"),
        ],
        visibility = visibility,
    )
