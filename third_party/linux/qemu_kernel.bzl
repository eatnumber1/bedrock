# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""qemu_kernel: the kernel of a QEMU guest, built from a kernel.org release.

`qemu_kernel(name, tarball, provides)` defines `:NAME` (the bzImage),
`:NAME_config` (its .config), `:NAME_fragment` (the Kconfig fragment of the
needs in `provides`), and `:NAME_config_test`, which checks that .config has
every option of those needs and of qemu/runner.config. Everything is built in:
`CONFIG_MODULES` is off (plan-2026-12-15.md, "russ's answers").
"""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("//test/qemu:host_only.bzl", "HOST_ONLY_COMPATIBLE")
load("//tools:run_program.bzl", "run_program")
load(":kernel_fragment.bzl", "NEED_TABLE", "kernel_fragment")
load(":linux.bzl", "linux_kernel", "llvm_programs")
load(":refusals.bzl", "kernel_release_refusal")

# What LLVM=1 makes the kernel build run besides clang and ld.lld
# (linux.bzl's _LLVM_TOOLS): the archiver and the binutils of llvm.
_LLVM_TOOL_NAMES = [
    "llvm-ar",
    "llvm-nm",
    "llvm-objcopy",
    "llvm-objdump",
    "llvm-readelf",
    "llvm-strip",
]

_LLVM_BINUTILS = llvm_programs(_LLVM_TOOL_NAMES)

# The tools besides linux.bzl's `_USED` that the build resolves, for the
# toolenv test: those above, lld, and what an x86-64 kernel runs besides the
# UML kernel's (below).
_EXTRA_USED = _LLVM_TOOL_NAMES + [
    "dd",
    "diff",
    "install",
    "ld.lld",
    "pahole",
    "python3",
    "sh",
]

# What an x86-64 kernel's build runs besides the UML kernel's: objtool, which
# it always builds, needs libelf (below) and `install` (its libsubcmd's
# Makefile), its sync check runs `diff`, the bzImage is padded with `dd`, and
# BTF (DEBUG_INFO_BTF) runs pahole, and resolve_btfids' libbpf runs
# scripts/bpf_doc.py with python3 (F1541: a tool of the kernel build only,
# linux.bzl's _ABSENT).
_TRIXIE = "//third_party/debian"
_OBJTOOL_NEEDS = [
    _TRIXIE + ":dd",
    _TRIXIE + ":diff",
    _TRIXIE + ":install",
    _TRIXIE + ":pahole",
    _TRIXIE + ":python3",
    _TRIXIE + ":trixie_python_tree",
]

# Make's arguments of every `make` of an x86-64 kernel built by LLVM=1: clang
# compiles and ld.lld links, and the kernel's own host programs (fixdep,
# kconfig, objtool) are linked statically so that they need no libc of the
# host; CPATH and LIBRARY_PATH are where they find libelf and its libraries.
# SHELL is bash as the kernel's Makefiles ask; CONFIG_SHELL is sh.
_LLVM_TOOLCHAIN = [
    "LLVM=1",
    "HOSTCC=clang",
    "MAKE={tools}/make",
    "SHELL=/bin/bash",
    "CONFIG_SHELL=/bin/sh",
    "HOSTLDFLAGS=-static -lz -lzstd {work}/eu_search.o",
    "CPATH={work}/hostinc",
    "LIBRARY_PATH={work}/hostlib",
]

def qemu_kernel(
        name,
        tarball,
        release,
        boot_test,
        provides,
        exceptions,
        gone = None,
        release_patch = None,
        patches = [],
        visibility = None):
    """Defines the kernel `name`, its configuration check and its boot test.

    Args:
      name: of the bzImage target.
      tarball: label of the kernel.org tar.xz release.
      release: what `uname -r` of the kernel prints: the release of the pin,
        a stable MAJOR.MINOR.PATCH (no -rc and no suffix).
      boot_test: name of the test that boots the kernel.
      provides: labels of files of `need | why` rows (qemu/provides.txt):
        the needs the kernel provides, all of them together.
      exceptions: labels of files of `CONFIG_X | why` rows
        (qemu/required_exceptions.txt): the options of required_options.txt
        the kernel does not have.
      gone: label of a file of `CONFIG_X | why` rows (qemu/gone_latest.txt):
        options of the need table that the kernel's Kconfig no longer has,
        because the series made the feature always on. The fragment leaves
        them out and the config check requires them absent.
      release_patch: linux_kernel's.
      patches: labels of patches (`patch -p1`) applied to the source before
        the build, as linux_kernel's.
      visibility: of the kernel's targets.
    """
    refusal = kernel_release_refusal(name, release)
    if refusal:
        fail(refusal)
    all_provides = name + "_provides.txt"
    busybox = "//third_party/debian:busybox_static"
    run_program(
        name = name + "_provides",
        srcs = provides,
        outs = [all_provides],
        arguments = [
            "$(execpath %s)" % all_provides,
            "0",
            "$(execpath %s)" % busybox,
            "cat",
        ] + ["$(execpath %s)" % each for each in provides],
        program = "//tools/capture",
        tools = [busybox],
        visibility = visibility,
    )
    kernel_fragment(
        name = name + "_fragment",
        provides_file = ":" + all_provides,
        runner = "qemu/runner.config",
        gone = gone,
    )
    linux_kernel(
        name = name,
        arch = "x86_64",
        base = "tinyconfig",
        tarball = tarball,
        fragments = [":" + name + "_fragment.config"],
        make_target = "bzImage",
        outputs = {"bzImage": "arch/x86/boot/bzImage"},
        toolchain = _LLVM_TOOLCHAIN,
        extra_tools = _LLVM_BINUTILS + _OBJTOOL_NEEDS,
        host_libraries = True,
        extra_used = _EXTRA_USED,
        release_patch = release_patch,
        patches = patches,
        visibility = visibility,
    )

    # Where each tool of the build resolves to: only declared inputs, but the
    # tree's /bin/sh as `sh`, in a directory of the action.
    cc_test(
        name = name + "_toolenv_test",
        size = "small",
        timeout = "short",
        srcs = ["uml_toolenv_test.cc"],
        data = [":" + name + "_toolenv"],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        deps = [
            "//bedrock/testonly:test_argument",
            "//tools:script_test",
            "@absl//absl/algorithm:container",
            "@absl//absl/strings",
            "@googletest//:gtest",
            "@googletest//:gtest_main",
        ],
        args = [
            "--toolenv=$(rootpath :%s_toolenv)" % name,
            "--toolenv_sh=1",
        ],
    )
    cc_test(
        name = name + "_config_test",
        size = "small",
        timeout = "short",
        srcs = ["qemu_kernel_config_test.cc"],
        data = [
            ":" + all_provides,
            ":" + name + "_config",
            ":need_fragment",
            "required_options.txt",
            "qemu/runner.config",
            NEED_TABLE,
        ] + exceptions + ([gone] if gone else []),
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        deps = [
            "//bedrock/testonly:test_argument",
            "//tools:script_test",
            "@absl//absl/container:flat_hash_set",
            "@absl//absl/status:status_matchers",
            "@absl//absl/status:statusor",
            "@absl//absl/strings",
            "@googletest//:gtest",
            "@googletest//:gtest_main",
        ],
        args = [
            "'--exceptions=" + " ".join(
                ["$(rootpath %s)" % e for e in exceptions],
            ) + "'",
            "--gone=" + ("$(rootpath %s)" % gone if gone else ""),
            "--kernel_config=$(rootpath :%s_config)" % name,
            "--need_fragment=$(rootpath :need_fragment)",
            "--need_table=$(rootpath %s)" % NEED_TABLE,
            "--provides_file=$(rootpath :%s)" % all_provides,
            "--required_options=$(rootpath required_options.txt)",
            "--runner_config=$(rootpath qemu/runner.config)",
        ],
    )

    # The kernel under TCG, as run_qemu boots a guest, with today's QEMU.
    cc_test(
        name = boot_test,
        size = "medium",
        timeout = "moderate",
        srcs = ["qemu_boot_test.cc"],
        data = [
            ":" + name,
            ":qemu_boot_init",
            ":" + all_provides,
            "//test/env:qemu_system",
            "//test/env:qboot",
        ],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        deps = [
            "//bedrock/testonly:test_argument",
            ":qemu_boot_needs",
            "//test/qemu:cpio_newc",
            "//tools:script_test",
            "@absl//absl/status:status_matchers",
            "@absl//absl/status:statusor",
            "@absl//absl/strings",
            "@absl//absl/strings:str_format",
            "@absl//absl/time",
            "@googletest//:gtest",
            "@googletest//:gtest_main",
        ],
        args = [
            "--qemu_boot_init=$(rootpath :qemu_boot_init)",
            "--qemu_boot_kernel=$(rootpath :%s)" % name,
            "--qemu_boot_provides=$(rootpath :%s)" % all_provides,
            "--qemu_boot_qboot=$(rootpath //test/env:qboot)",
            "--qemu_boot_qemu=$(rootpath //test/env:qemu_system)",
            "--qemu_boot_release=" + release,
        ],
    )
