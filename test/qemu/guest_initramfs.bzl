# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""guest_initramfs: the image of a guest that qemu_test boots."""

load("//test/qemu:labels.bzl", "own")

def guest_initramfs(
        name,
        programs = {},
        links = {},
        srcs = [],
        target_compatible_with = [],
        visibility = None):
    """An initramfs with busybox, guest/init, testutil and the test's programs.

    guest/init installs the programs and their links in a guest's Debian root
    file system too, counts the memory of a daemon among them in the MEM line,
    and stops them for their coverage profiles.

    Args:
        name: the target's name; the image is <name>.cpio.gz.
        programs: the programs of the test, at /bin/<name>: name to label.
        links: names that a program is also started by: a path of the image,
            such as "sbin/mount.NAME", to the program's name. One in sbin/ is in
            /sbin of a Debian root file system too, where mount(8) looks.
        srcs: labels of more files: a *.sh goes to /tests, a program of a
            guest_bin directory to /bin (make_guest_image.cc).
        target_compatible_with: the target's.
        visibility: the target's.
    """
    maker = own("//test/qemu:make_guest_image")
    sysroot = own("@llvm_release//sysroot")
    files = {
        "bin/busybox": own("//test/env:busybox"),
        "bin/testutil": own("//test/qemu:stripped/testutil"),
        "init": own("//test/qemu:guest/init"),
        "tests/cost_lib.sh": own("//test/qemu:guest/cost_lib.sh"),
    } | {
        "bin/" + program: own("//test/qemu:guest_bin/" + program)
        for program in [
            "cost_report",
            "drop_caches",
            "flight_recorder",
            "kernel_oops",
            "mem_sampler",
            "quiet_kernel",
        ]
    }
    debian_programs = {
        "usr/bin/flock": own("//test/env:flock_root"),
        "usr/bin/strace": own("//test/env:fstools_root"),
        "usr/sbin/dmsetup": own("//test/env:fstools_root"),
    }
    native.genrule(
        name = name,
        testonly = 1,
        srcs = {
            native.package_relative_label(label): label
            for label in programs.values() + files.values() +
                         debian_programs.values() + srcs
        }.values(),
        outs = [name + ".cpio.gz"],
        cmd = " ".join([
            "$(location %s)" % maker,
            "--out $@",
            "--sysroot $(location %s)" % sysroot,
        ] + [
            "--directory " + directory
            for directory in ["cache", "mnt", "sbin", "src"]
        ] + [
            "--file %s=$(location %s)" % (place, label)
            for place, label in files.items()
        ] + [
            "--program bin/%s=$(location %s)" % (program, label)
            for program, label in programs.items()
        ] + [
            "--link %s=%s" % (link, program)
            for link, program in links.items()
        ] + [
            "--debian %s=$(location %s)" % (place, label)
            for place, label in debian_programs.items()
        ] + ["$(locations %s)" % label for label in srcs]),
        target_compatible_with = target_compatible_with,
        tools = [maker, sysroot],
        visibility = visibility,
    )
