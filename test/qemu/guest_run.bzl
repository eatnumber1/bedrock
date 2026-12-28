# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""guest_run: files that a script makes in a guest, as a build step.

The guest is the one a qemu_test has, and its script runs as root. It finds the
step's inputs in /in and leaves the outputs in /out, which goes to a disk as a
tar once the script has succeeded (guest/init_main.cc, WriteOutputs);
guest_run_main.cc takes the files from there. A guest that fails fails the build, which prints the
guest's console.
"""

load("//test/qemu:device_limit.bzl", "KNOWN_OVER_LIMIT")
load("//test/qemu:labels.bzl", "own")
load("//test/qemu:modules.bzl", "modules_cpio", "test_modules")
load(
    "//test/qemu:qemu_test.bzl",
    "E2E_ASAN_MEM",
    "E2E_MEM",
    "QEMU_OVERHEAD_MB",
    "mem_args_for",
    "resolve_mem",
    "sanitizer_args",
    "scripts_cpio",
)
load("//test/qemu:refusals.bzl", "device_refusal", "virtio_devices")
load("//test/qemu:xfs_mkfs_options.bzl", "XFS_MKFS_WORD")
load("//tools:remote_cpus.bzl", "remote_cpus")
load("//tools:run_program.bzl", "run_program")

# The time limits by the names that Bazel's tests have for them, in seconds.
_TIMEOUTS = {
    "eternal": 3600,
    "long": 900,
    "moderate": 300,
    "short": 60,
}

# The programs of this machine that run_qemu is given: its option for each.
_TOOLS = {
    "_mke2fs": "--mke2fs",
    "_mke2fs_conf": "--mke2fs-conf",
    "_mkfs_btrfs": "--mkfs-btrfs",
    "_mkfs_xfs": "--mkfs-xfs",
    "_qboot": "--qboot",
    "_qemu": "--qemu",
}

def runner_arguments(ctx):
    """run_qemu, as an action starts it, and the options for its programs."""
    arguments = ctx.actions.args()
    arguments.add(ctx.executable._launcher)
    arguments.add(ctx.executable._run_qemu)
    for attribute, option in _TOOLS.items():
        arguments.add(option, getattr(ctx.executable, attribute, None) or getattr(ctx.file, attribute))
    return arguments

def runner_inputs(ctx, files):
    """`files` and all that run_qemu reads itself.

    What a tool reads beside itself is in its runfiles, whose files are listed
    here as inputs: they are then where the build made them, as the tool is.

    Args:
        ctx: of a rule with RUNNER_ATTRIBUTES.
        files: the inputs of its action.

    Returns:
        A depset.
    """
    tools = [getattr(ctx.attr, name) for name in _TOOLS] + [
        ctx.attr._host_tools,
        ctx.attr._launcher,
        ctx.attr._pressure_probe,
        ctx.attr._run_qemu,
    ]
    return depset(
        files,
        transitive = [tool[DefaultInfo].files for tool in tools] +
                     [tool[DefaultInfo].default_runfiles.files for tool in tools],
    )

def runner_environment(ctx, timeout_seconds):
    """What run_qemu reads in its environment."""
    return {
        "DCFS_HOST_TOOLS": ctx.file._host_tools.path,
        "DCFS_PRESSURE_PROBE": ctx.executable._pressure_probe.path,
        "TEST_TIMEOUT": str(timeout_seconds),
    }

def _resources(_os, _inputs):
    # Bazel calls this without the target, so it is a small guest's.
    return {"cpu": 1, "memory": E2E_MEM + QEMU_OVERHEAD_MB}

def _guest_run_impl(ctx):
    arguments = ctx.actions.args()
    arguments.add(ctx.attr.disk_mb, format = "--disk-mb=%s")
    for label, out in zip(ctx.attr.outs, ctx.outputs.outs):
        arguments.add("--out=%s=%s" % (label.name, out.path))
    arguments.add("--")
    guest = ctx.actions.args()
    guest.add_all(ctx.attr.options)
    guest.add("--out-disk", "{out-disk}")
    for archive in ctx.files.archives:
        guest.add("--modules", archive)
    if ctx.file.rootfs:
        guest.add("--rootfs", ctx.file.rootfs)
    guest.add_all([ctx.file.kernel, ctx.file.initramfs, ctx.attr.script])
    guest.add_all(ctx.attr.disks)
    ctx.actions.run(
        outputs = ctx.outputs.outs,
        inputs = runner_inputs(ctx, ctx.files.archives + ctx.files.rootfs + [
            ctx.file.initramfs,
            ctx.file.kernel,
        ]),
        executable = ctx.executable._guest_run,
        arguments = [arguments, runner_arguments(ctx), guest],
        env = runner_environment(ctx, ctx.attr.timeout_seconds),
        mnemonic = "GuestRun",
        progress_message = "Running %{label} in a virtual machine",
        resource_set = _resources,
    )
    return [DefaultInfo(files = depset(ctx.outputs.outs))]

def _program(label):
    return attr.label(default = label, cfg = "exec", executable = True)

def _file(label):
    return attr.label(default = label, cfg = "exec", allow_single_file = True)

# The attributes of a rule whose action runs run_qemu.
RUNNER_ATTRIBUTES = {
    "_guest_run": _program("//test/qemu:guest_run"),
    "_host_tools": _file("//test/qemu:host_tools"),
    "_launcher": _program("//test/qemu:host_sh_launcher"),
    "_mke2fs": _program("//test/env:mke2fs"),
    "_mke2fs_conf": _file("//third_party/e2fsprogs:mke2fs.conf"),
    "_mkfs_btrfs": _program("//test/env:mkfs_btrfs"),
    "_mkfs_xfs": _program("//test/env:mkfs_xfs"),
    "_pressure_probe": _program("//test/qemu:pressure_probe"),
    "_qboot": _file("//test/env:qboot"),
    "_qemu": _program("//test/env:qemu_system"),
    "_run_qemu": _program("//test/qemu:run_qemu"),
}

_guest_run = rule(
    implementation = _guest_run_impl,
    attrs = {
        "archives": attr.label_list(allow_files = True),
        "disk_mb": attr.int(mandatory = True),
        "disks": attr.string_list(),
        "initramfs": attr.label(mandatory = True, allow_single_file = True),
        "kernel": attr.label(mandatory = True, allow_single_file = True),
        "options": attr.string_list(),
        "outs": attr.output_list(mandatory = True, allow_empty = False),
        "rootfs": attr.label(allow_single_file = True),
        "script": attr.string(mandatory = True),
        "timeout_seconds": attr.int(mandatory = True),
    } | RUNNER_ATTRIBUTES,
)

def guest_run(
        name,
        guest_script,
        outs,
        inputs = {},
        disks = [],
        disk_mb = 64,
        rootfs = None,
        initramfs = None,
        mem = None,
        asan_mem = None,
        cpus = 1,
        timeout = "moderate",
        visibility = None):
    """Files that a script makes in a guest.

    They are for tests (testonly): so are the guest and its kernel. They are as
    reproducible as what the script does; the guest's clock has the real time.

    Args:
        name: the target's name.
        guest_script: the script, guest/<name>.sh of the package, as qemu_test's.
            It runs with /bin/sh as root, reads /in, writes /out, and exits 0.
        outs: the files it makes: out/x of the package is /out/out/x. The guest
            has to leave these and no other, each a regular file.
        inputs: the files it reads: a path below /in to a label of one file.
            Each has mode 0755, so that a program can be one.
        disks: empty disks of the guest, (device, file system, size), as
            qemu_test's. The script mounts them.
        disk_mb: the MiB that the outputs may have together, as a tar.
        rootfs: a Debian root file system image to run the script in, as
            qemu_test's.
        initramfs: the guest's image if it needs programs of its own
            (guest_initramfs).
        mem: the guest's memory in MiB. /in and /out are in it.
        asan_mem: the same in a build with a sanitizer.
        cpus: the guest's CPUs.
        timeout: "short", "moderate", "long" or "eternal", as a test's.
        visibility: the target's.
    """
    refusal = device_refusal(
        "//%s:%s" % (native.package_name(), name),
        # The outputs' disk has the place that a test's coverage disk has there.
        virtio_devices(disks, False, rootfs, None, None),
        KNOWN_OVER_LIMIT,
    )
    if refusal:
        fail(refusal)
    if timeout not in _TIMEOUTS:
        fail("guest_run(%s): timeout is one of %s" % (name, ", ".join(_TIMEOUTS)))
    mem, asan_mem = resolve_mem(mem, asan_mem, E2E_MEM, E2E_ASAN_MEM)
    script = guest_script.split("/")[-1]
    if inputs:
        archive = name + "_inputs.cpio.gz"
        run_program(
            name = name + "_inputs",
            testonly = True,
            srcs = {label: None for label in inputs.values()}.keys(),
            outs = [archive],
            arguments = ["$(execpath %s)" % archive] + [
                "%s=$(execpath %s)" % (path, label)
                for path, label in inputs.items()
            ],
            program = own("//test/qemu:guest_inputs"),
            visibility = ["//visibility:private"],
        )
    _guest_run(
        name = name,
        testonly = True,
        archives = [
            modules_cpio(test_modules(disks, [], rootfs != None)),
            scripts_cpio(script, {}, []),
        ] + ([name + "_inputs.cpio.gz"] if inputs else []),
        disk_mb = disk_mb,
        disks = [":".join(disk) for disk in disks],
        exec_properties = remote_cpus(cpus, asan_mem + QEMU_OVERHEAD_MB),
        initramfs = initramfs or own("//test/qemu:initramfs"),
        kernel = own("//test/env:kernel"),
        options = ["--cmdline", XFS_MKFS_WORD, "--cpus", str(cpus)] +
                  mem_args_for(mem, asan_mem) + sanitizer_args(),
        outs = outs,
        rootfs = rootfs,
        script = script,
        timeout_seconds = _TIMEOUTS[timeout],
        visibility = visibility,
    )
