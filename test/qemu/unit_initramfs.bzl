# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""unit_initramfs: the image of a guest that runs one test binary.

qemu_cc_test makes one for each test. A test with a guest of its own (another
runner, or some of a binary's cases) makes its own.
"""

load("//test/qemu:labels.bzl", "own")
load("//tools:run_program.bzl", "run_program")

def _relpath(label):
    """Best-effort package-relative path for a same-package source label."""
    s = str(label)
    if s.startswith(":"):
        return s[1:]
    if "//" in s:
        s = s.split("//", 1)[1]
    if ":" in s:
        pkg, name = s.split(":", 1)
        return name
    return s

def _pairs(flag, places):
    return [
        word
        for place, label in places.items()
        for word in [flag, "%s=$(execpath %s)" % (place, label)]
    ]

def _different(labels):
    """`labels` without those that name a target again in another form."""
    return {
        native.package_relative_label(label): label
        for label in reversed(labels)
    }.values()

def _image(
        name,
        out,
        files,
        program_files = {},
        debian_programs = {},
        options = [],
        **kwargs):
    sysroot = own("@llvm_release//sysroot")
    run_program(
        name = name,
        testonly = 1,
        srcs = _different(
            files.values() + program_files.values() + debian_programs.values(),
        ) + [sysroot],
        outs = [out],
        arguments = [
                        "--out",
                        "$(execpath %s)" % out,
                        "--sysroot",
                        "$(execpath %s)" % sysroot,
                    ] + options +
                    _pairs("--file", files) +
                    _pairs("--program", program_files) +
                    _pairs("--debian", debian_programs),
        program = own("//test/qemu:make_guest_image"),
        **kwargs
    )

def unit_base_initramfs(name, out, **kwargs):
    """What the images of unit_initramfs have in common, without a test."""
    _image(name, out, _base_files(), **kwargs)

def _base_files():
    # guest/init runs the programs of guest_bin and testutil in every guest: the
    # flight recorder, the settings of the quiet kernel before any test, the
    # memory sampler, and the reports of the costs and the kernel's failures.
    return {
        "bin/busybox": own("//test/env:busybox"),
        "bin/testutil": own("//tools/base:testutil"),
        "init": own("//test/qemu:stripped/init"),
    } | {
        "bin/" + program: own("//test/qemu:guest_bin/" + program)
        for program in [
            "cost_report",
            "flight_recorder",
            "kernel_oops",
            "mem_sampler",
            "quiet_kernel",
        ]
    }

def unit_initramfs(
        name,
        out,
        test,
        args = [],
        disks = [],
        data = [],
        program_files = {},
        dmsetup = False,
        strace = False,
        test_out = None):
    """An initramfs whose guest/init runs `test` and powers the guest off.

    Args:
        name: the target's name.
        out: the image's file name.
        test: the label of the statically linked test binary.
        args: its arguments.
        disks: the disks of the guest, as qemu_cc_test's: the first is mounted.
        data: files for the test, at /test/data/<path in its package>.
        program_files: programs for the test: a path of the image to the label.
        dmsetup: put dmsetup in the image, at /usr/sbin/dmsetup.
        strace: put strace in the image, at /usr/bin/strace.
        test_out: the file name of a second image, if one is wanted: only what
            this one has beside unit_base_initramfs's, for a guest that resumes
            from a snapshot (guest_snapshot.bzl).
    """

    # "<device>:<fstype>": guest/init mounts the first disk as that type; an
    # empty text (no disk, or a raw one) mounts nothing.
    mounted = disks and disks[0][1] != "raw"
    disk0 = disks[0][0] + ":" + disks[0][1] if mounted else ""

    files = {"test/run": test} | {
        "test/data/" + _relpath(file): file
        for file in data
    }
    debian_programs = {}
    if dmsetup:
        debian_programs["usr/sbin/dmsetup"] = own("//test/env:dmsetup_root")
    if strace:
        debian_programs["usr/bin/strace"] = own("//test/env:strace_root")

    options = [
        "--directory",
        "test/data",
        "--text",
        "test/disk0=" + disk0,
        "--text",
        "test/args=" + " ".join(args),
    ]
    _image(
        name,
        out,
        _base_files() | files,
        program_files,
        debian_programs,
        options,
    )
    if test_out:
        _image(
            name + "_test",
            test_out,
            files,
            program_files,
            debian_programs,
            options,
        )
