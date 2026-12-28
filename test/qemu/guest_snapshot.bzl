# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""guest_snapshot: a guest that has booted, saved for tests to resume.

README.md, "Guests from a snapshot", says how it works and which tests use one.
"""

load(
    "//test/qemu:guest_run.bzl",
    "RUNNER_ATTRIBUTES",
    "runner_arguments",
    "runner_environment",
    "runner_inputs",
)
load("//test/qemu:labels.bzl", "own", "own_location")
load("//test/qemu:qemu_test.bzl", "QEMU_OVERHEAD_MB")

# The memory of a unit test's guest in MiB, unless the test says otherwise, and
# so that of the saved one.
UNIT_MEM = 192

# The boot takes a few seconds; this ends one that hangs.
_TIMEOUT_SECONDS = 300

def _resources(_os, _inputs):
    return {"cpu": 1, "memory": UNIT_MEM + QEMU_OVERHEAD_MB}

def _guest_snapshot_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".snapshot")
    guest = ctx.actions.args()
    guest.add_all(["--unit", "--mem", str(UNIT_MEM)])
    guest.add("--save-snapshot", out)
    guest.add_all([ctx.file.kernel, ctx.file.initramfs])
    ctx.actions.run(
        outputs = [out],
        inputs = runner_inputs(ctx, [ctx.file.initramfs, ctx.file.kernel]),
        executable = ctx.executable._guest_run,
        arguments = ["--", runner_arguments(ctx), guest],
        env = runner_environment(ctx, _TIMEOUT_SECONDS),
        mnemonic = "GuestSnapshot",
        progress_message = "Saving a virtual machine for %{label}",
        resource_set = _resources,
    )
    return [DefaultInfo(files = depset([out]))]

guest_snapshot = rule(
    doc = "A guest of UNIT_MEM on `kernel`, saved when `initramfs` (a " +
          "unit_base_initramfs) has booted and waits for its test.",
    implementation = _guest_snapshot_impl,
    attrs = {
        "initramfs": attr.label(mandatory = True, allow_single_file = True),
        "kernel": attr.label(mandatory = True, allow_single_file = True),
    } | RUNNER_ATTRIBUTES,
)

def unit_images(full, test_archive, resumes):
    """The image of a unit test's guest, for run_qemu.

    Args:
        full: the image with everything.
        test_archive: the image with the test's files alone (unit_initramfs's
            test_out).
        resumes: whether the test's guest can be the saved one.

    Returns:
        A struct of `data`, the `options` for them, and the `initramfs` operand.
    """
    boots = struct(
        data = [full],
        initramfs = ["$(location %s)" % full],
        options = [],
    )
    if not resumes:
        return boots
    base = "//test/qemu:unit_base.cpio.gz"
    snapshot = "//test/qemu:unit_snapshot"

    # A build with a sanitizer or for coverage gives its guests more memory.
    plain = own("//tools/build_settings:plain_build")
    return struct(
        data = select({
            plain: [own(base), own(snapshot), test_archive],
            "//conditions:default": boots.data,
        }),
        initramfs = select({
            plain: [own_location(base)],
            "//conditions:default": boots.initramfs,
        }),
        options = select({
            plain: [
                "--snapshot",
                own_location(snapshot),
                "--test-archive",
                "$(location %s)" % test_archive,
            ],
            "//conditions:default": boots.options,
        }),
    )
