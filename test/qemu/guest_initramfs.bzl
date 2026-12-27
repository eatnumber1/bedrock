# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""guest_initramfs: the image of a guest that qemu_test boots."""

load("//test/qemu:guest_libs.bzl", "GUEST_LIBS_ENV", "GUEST_LIBS_TOOLS")
load("//test/qemu:labels.bzl", "own", "own_location")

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
            guest_bin directory to /bin (scripts/mkinitramfs.sh).
        target_compatible_with: the target's.
        visibility: the target's.
    """
    mkinitramfs = own("//test/qemu:scripts/mkinitramfs.sh")
    busybox = own("//test/env:busybox")
    testutil = own("//test/qemu:stripped/testutil")
    init = own("//test/qemu:guest/init")
    native.genrule(
        name = name,
        testonly = 1,
        srcs = programs.values() + [
            testutil,
            own("//test/qemu:guest_bin/cost_report"),
            own("//test/qemu:guest_bin/drop_caches"),
            own("//test/qemu:guest_bin/flight_recorder"),
            own("//test/qemu:guest_bin/kernel_oops"),
            own("//test/qemu:guest_bin/mem_sampler"),
            own("//test/qemu:guest_bin/quiet_kernel"),
            busybox,
            own("//test/env:fstools_root"),
            own("//test/env:flock_root"),
            init,
            own("//test/qemu:guest/cost_lib.sh"),
        ] + srcs,
        outs = [name + ".cpio.gz"],
        cmd = " ".join([
            GUEST_LIBS_ENV,
            own_location("//test/qemu:scripts/mkinitramfs.sh"),
        ] + [
            "--program %s=$(location %s)" % (program, label)
            for program, label in programs.items()
        ] + [
            "--link %s=%s" % (link, program)
            for link, program in links.items()
        ] + ["$@"] + [
            "$(location %s)" % label
            for label in [busybox, testutil, init]
        ] + ["$(SRCS)"]),
        target_compatible_with = target_compatible_with,
        tools = [mkinitramfs] + GUEST_LIBS_TOOLS,
        visibility = visibility,
    )
