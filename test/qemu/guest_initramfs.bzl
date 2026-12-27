# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""guest_initramfs: the image of a guest that qemu_test boots."""

load("//test/qemu:labels.bzl", "own")
load("//tools:run_program.bzl", "run_program")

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
    sysroot = own("@llvm_release//sysroot")
    files = {
        "bin/busybox": own("//test/env:busybox"),
        "bin/testutil": own("//test/qemu:stripped/testutil"),
        "init": own("//test/qemu:stripped/init"),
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
    run_program(
        name = name,
        testonly = 1,
        srcs = {
            native.package_relative_label(label): label
            for label in programs.values() + files.values() +
                         debian_programs.values() + srcs + [sysroot]
        }.values(),
        outs = [name + ".cpio.gz"],
        arguments = [
            "--out",
            "$(execpath %s.cpio.gz)" % name,
            "--sysroot",
            "$(execpath %s)" % sysroot,
        ] + [
            word
            for directory in ["cache", "mnt", "sbin", "src"]
            for word in ["--directory", directory]
        ] + [
            word
            for place, label in files.items()
            for word in ["--file", "%s=$(execpath %s)" % (place, label)]
        ] + [
            word
            for program, label in programs.items()
            for word in ["--program", "bin/%s=$(execpath %s)" % (program, label)]
        ] + [
            word
            for link, program in links.items()
            for word in ["--link", "%s=%s" % (link, program)]
        ] + [
            word
            for place, label in debian_programs.items()
            for word in ["--debian", "%s=$(execpath %s)" % (place, label)]
        ] + ["$(execpaths %s)" % label for label in srcs],
        program = own("//test/qemu:make_guest_image"),
        target_compatible_with = target_compatible_with,
        visibility = visibility,
    )
