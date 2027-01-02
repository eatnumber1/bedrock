# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A shared_memory_test whose program has to run in a guest.

    shared_memory_guest_test(
        name = "shared_memory_guest_test",
        srcs = ["shared_memory_guest.cc"],
        list = "shared_memory_guest.txt",
        pairs = ["getattr+getattr", "getattr+lookup"],
        deps = [":what_it_compares", "@googletest//:gtest_main"],
    )

The one test of `srcs` calls bedrock::PrintSharedMemory (shared_memory.h). Each
pair is a build action of its own, which boots a User-Mode Linux guest and keeps
what it prints in `<name>.<pair>.record`. The test reads these on the host,
which has the debug information that is too large for a guest. So a change of
the list runs no guest, and another test can read the same records
(ReadNamedRecords in shared_names.h).
"""

load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_test")
load("//bedrock/testonly:shared_memory_test.bzl", "debug_release")
load("//test/qemu:host_only.bzl", "HOST_ONLY_COMPATIBLE")
load("//test/qemu:labels.bzl", "own")
load("//test/qemu:qemu_test.bzl", "QEMU_OVERHEAD_MB", "uml_runner_args", "uml_runner_data")
load("//test/qemu:stripped.bzl", "stripped")
load("//test/qemu:unit_initramfs.bzl", "unit_initramfs")

def _debug_program_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.run(
        executable = ctx.executable._copy_file,
        inputs = [ctx.executable.binary],
        outputs = [out],
        arguments = [ctx.executable.binary.path, out.path],
        mnemonic = "CopyDebugProgram",
    )
    return [DefaultInfo(files = depset([out]), executable = out)]

_debug_program = rule(
    implementation = _debug_program_impl,
    cfg = debug_release,
    attrs = {
        "binary": attr.label(
            mandatory = True,
            executable = True,
            cfg = "target",
        ),
        "_copy_file": attr.label(
            default = Label("//tools/copy_file"),
            executable = True,
            cfg = "exec",
        ),
    },
)

def _resources(_os, _inputs):
    # Bazel calls this without the target, so it is the default's.
    return {"cpu": 1, "memory": _MEM + QEMU_OVERHEAD_MB}

def _record_impl(ctx):
    record = ctx.actions.declare_file(ctx.label.name)

    # uml_runner_args has the words of a test's `args`: paths of runfiles, and
    # quotes for a shell.
    words = [
        ctx.expand_location(
            word.replace("$(rootpath ", "$(execpath "),
            ctx.attr.runner_data,
        ).strip("'")
        for word in ctx.attr.runner_args
    ]
    deps = [ctx.attr._host_tools, ctx.attr._runner] + ctx.attr.runner_data
    ctx.actions.run(
        executable = ctx.executable._record,
        arguments = [record.path, ctx.executable._runner.path] + words,
        inputs = depset(
            [ctx.file._pressure_probe],
            transitive = [dep[DefaultInfo].files for dep in deps] +
                         [dep[DefaultInfo].default_runfiles.files for dep in deps],
        ),
        outputs = [record],
        env = {
            "DCFS_HOST_TOOLS": ctx.file._host_tools.path,
            "DCFS_PRESSURE_PROBE": ctx.file._pressure_probe.path,
            "TEST_TARGET": str(ctx.label).lstrip("@"),
            # The guest's limit is a little shorter.
            "TEST_TIMEOUT": str(ctx.attr.seconds),
        },
        execution_requirements = {"timeout": str(ctx.attr.seconds)},
        resource_set = _resources,
        mnemonic = "RecordSharedMemory",
        progress_message = "Recording what two requests share for %{label}",
    )
    return [DefaultInfo(files = depset([record]))]

_record = rule(
    implementation = _record_impl,
    attrs = {
        "runner_args": attr.string_list(mandatory = True),
        "runner_data": attr.label_list(allow_files = True),
        "seconds": attr.int(mandatory = True),
        "_host_tools": attr.label(
            default = Label("//test/qemu:host_tools"),
            allow_single_file = True,
        ),
        "_pressure_probe": attr.label(
            default = Label("//test/qemu:pressure_probe_of_a_test"),
            allow_single_file = True,
        ),
        "_record": attr.label(
            default = Label("//bedrock/testonly:record_shared_memory"),
            executable = True,
            cfg = "exec",
        ),
        "_runner": attr.label(
            default = Label("//test/qemu:uml_runner_main"),
            executable = True,
            cfg = "target",
        ),
    },
)

_VALGRIND = own("@valgrind//:bin/valgrind.bin")
_LACKEY = own("@valgrind//:libexec/valgrind/lackey-amd64-linux")
_DWARFDUMP = own("@llvm_release//:bin/llvm-dwarfdump")
_SYMBOLIZER = own("@llvm_release//:bin/llvm-symbolizer")

# The MiB of a guest's memory. chosen: the program is there, in the image and
# unpacked, and valgrind's log of two requests.
_MEM = 1024

def shared_memory_guest_test(
        name,
        srcs,
        list,
        pairs,
        deps,
        disks = [],
        data = [],
        args = [],
        mem = _MEM,
        seconds = 300,
        tags = [],
        **kwargs):
    """A test of what two requests share that run in a guest.

    Args:
      name: the test's name.
      srcs: the program's.
      list: the file with what is shared.
      pairs: the names that the program knows.
      deps: the program's. shared_memory.h is added.
      disks: the guest's, as qemu_cc_test's.
      data: files for the program, at /test/data.
      args: the program's.
      mem: the MiB of the guest's memory.
      seconds: how long one guest may run.
      tags: of the test.
      **kwargs: the cc_binary's, but for features, malloc and
        target_compatible_with. Its linkopts have no `--wrap`, as
        checks/wrap_binds.h would then want to know of those of malloc.
    """
    compatible_with = HOST_ONLY_COMPATIBLE + select({
        Label("@platforms//cpu:x86_64"): [],
        "//conditions:default": [Label("@platforms//:incompatible")],
    })

    # Those below have the right flags for it, and the test needs them all.
    unasked = dict(tags = ["manual"], target_compatible_with = compatible_with)
    cc_binary(
        name = name + "_binary",
        testonly = True,
        srcs = srcs,
        features = ["fully_static_link"],
        linkstatic = True,
        malloc = own("//bedrock/testonly:traced_malloc"),
        deps = deps + [own("//bedrock/testonly:shared_memory")],
        **(kwargs | unasked)
    )
    program = name + "_program"
    _debug_program(
        name = program,
        testonly = True,
        binary = ":" + name + "_binary",
        **unasked
    )
    stripped(
        name = name + "_stripped",
        src = ":" + program,
        out = program + ".stripped",
        **unasked
    )
    records = []
    for pair in pairs:
        image = "%s.%s.cpio.gz" % (name, pair)
        unit_initramfs(
            name = "%s.%s.initramfs" % (name, pair),
            out = image,
            test = ":" + program + ".stripped",
            args = args + [
                "--valgrind=/test/data/bin/valgrind.bin",
                "--lackey=/test/data/libexec/valgrind/lackey-amd64-linux",
                "--shared_memory_printed_pair=" + pair,
            ],
            disks = disks,
            data = data + [
                _VALGRIND,
                _LACKEY,
                own("@valgrind//:libexec/valgrind/default.supp"),
                own("@valgrind//:libexec/valgrind/vgpreload_core-amd64-linux.so"),
            ],
        )
        record = "%s.%s.record" % (name, pair)
        records.append(":" + record)
        _record(
            name = record,
            testonly = True,
            runner_args = uml_runner_args(
                "//%s:%s" % (native.package_name(), record),
                ":" + image,
                mem,
                mem,
                disks,
                time_travel = "ext",
            ),
            runner_data = uml_runner_data(":" + image, time_travel = "ext"),
            seconds = seconds,
            **unasked
        )
    cc_test(
        name = name,
        size = "medium",
        timeout = "moderate",
        srcs = [own("//bedrock/testonly:shared_memory_guest_test.cc")],
        args = [
            "--shared_list=$(rootpath %s)" % list,
            "--shared_program=$(rootpath :%s)" % program,
            "--shared_records=" + ",".join([
                "$(rootpath %s)" % record
                for record in records
            ]),
            "--dwarfdump=$(rootpath %s)" % _DWARFDUMP,
            "--symbolizer=$(rootpath %s)" % _SYMBOLIZER,
        ],
        data = records + [
            list,
            ":" + program,
            _DWARFDUMP,
            own("@llvm_release//:llvm-dwarfdump"),
            _SYMBOLIZER,
            own("@llvm_release//:symbolizer"),
        ],
        tags = tags,
        target_compatible_with = compatible_with,
        deps = [
            own("//bedrock/testonly:assert_ok_and_assign"),
            own("//bedrock/testonly:shared_names"),
            own("@googletest//:gtest"),
            own("@googletest//:gtest_main"),
        ],
    )
