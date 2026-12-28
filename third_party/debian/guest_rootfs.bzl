# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""guest_rootfs: a Debian root file system image of a guest, of any packages.

What `rootfs` of qemu_test and guest_run takes. The packages are the caller's
own, so another module can have a guest with programs that this one lacks.
"""

load("//test/qemu:labels.bzl", "own")
load("//tools:run_program.bzl", "run_program")
load(":debian_packages.bzl", "debian_files")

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
        name: the target's name; the image is <name>.ext4. <name>_debian_files
            is the tar of its packages.
        packages: the packages: "@SET//:flat" of an apt.install of
            rules_distroless with that dependency_set in the module's
            MODULE.bazel (test/other_module has one). That tar is not made: its
            rule runs the machine's shell, and debian_files makes one of the
            same files without.
        epoch: seconds since 1970, later than each file of the packages, such as
            the time of the archive's snapshot. It is the image's clock.
        size: the image's size, with the unit K, M or G. The guest's own files
            go into what the packages leave of it.
        target_compatible_with: the target's.
        visibility: the target's.
    """
    mke2fs = own("//test/env:mke2fs")
    debugfs = own("//test/env:debugfs")
    conf = own("//third_party/e2fsprogs:mke2fs.conf")
    files = name + "_debian_files"
    debian_files(
        name = files,
        testonly = True,
        packages = packages,
        target_compatible_with = target_compatible_with,
        visibility = ["//visibility:private"],
    )
    run_program(
        name = name,
        testonly = True,
        srcs = [":" + files],
        outs = [name + ".ext4"],
        arguments = [
            "--flat",
            "$(execpath :%s)" % files,
            "--out",
            "$(execpath %s.ext4)" % name,
            "--size",
            size,
            "--mke2fs",
            "$(execpath %s)" % mke2fs,
            "--debugfs",
            "$(execpath %s)" % debugfs,
            "--mke2fs-conf",
            "$(execpath %s)" % conf,
            "--source-date-epoch",
            str(epoch),
        ],
        program = own("//third_party/debian:mkrootfs"),
        target_compatible_with = target_compatible_with,
        tools = [
            conf,
            debugfs,
            mke2fs,
            own("//test/env:host_tools_root"),
        ],
        visibility = visibility,
    )
