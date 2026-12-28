# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""linux_kernel: a Linux kernel built from a pinned kernel.org release.

`linux_kernel(name, arch, tarball, fragments, ...)` defines these targets:

- `:NAME_config`, the kernel's `.config`: the `base` configuration of `arch`
  (`defconfig`, `tinyconfig`) with the fragments merged over it, then `make
  olddefconfig`. The action fails when Kconfig dropped or changed an option a
  fragment sets, so a fragment never asks for something it does not get.
  Build this target alone to try a fragment (minutes less than the kernel).
- `:NAME`, the kernel's first output (`outputs`): `linux` for UML, a bzImage
  for a QEMU kernel.

`uml_kernel(name, tarball, config_fragments)` is `linux_kernel` with
`arch = "um"` and the UML outputs. A second kernel (another release, another
fragment list, another architecture) is one more call.

The build runs only declared tools: the repository's pinned clang compiles
it (`CC=clang`, @dcfs_llvm, against its glibc sysroot), and GNU ld, make,
perl, tar, xz, binutils, coreutils and the rest are Debian 13's
(//third_party/debian: the trixie tree, run through its glibc loader). The
action's PATH is the pinned clang's directory and the directory of the
wrappers (one executable per tool, named for it), so a tool of the executor
image is "not found"; `:NAME_toolenv` (a testonly target) records where each tool of
`_USED` resolves. The shells are Debian's too: an action is a debian_shell,
which has that tree at /usr and /bin, so what names /bin/sh (make, popen(3) of
kconfig and perl, a script's first line) gets the tree's. Of the host it uses
the kernel alone.

What a QEMU kernel (F1338 S4) passes: `arch = "x86_64"`, `base =
"tinyconfig"`, `fragments` from `kernel_fragment` (kernel_fragment.bzl),
`make_target = "bzImage"`, `outputs = {"bzImage": "arch/x86/boot/bzImage"}`,
`toolchain` = make's `LLVM=1` arguments in place of `_UML_TOOLCHAIN` (its
`LD=` and `CC=` overrides), and `extra_tools` = the llvm binutils and lld of
@dcfs_llvm that `LLVM=1` runs (llvm-ar, llvm-nm, llvm-objcopy, ...), and the
Debian tools of objtool and BTF (qemu_kernel.bzl).
"""

load("@bazel_skylib//lib:shell.bzl", "shell")
load("//third_party/debian:debian_shell.bzl", "debian_shell")
load("//tools:remote_cpus.bzl", "remote_cpus")

def _own(label):
    """The label of a target that this file names, from any module's package."""
    return str(Label(label))

# The program every action runs (kernel_tree.h). Its PATH is the pinned clang's
# directory, then the wrappers of the Debian tools: `$(execpath ...)` of a
# wrapper is <bin>/third_party/debian/<tool>; the wrappers find their tree from
# their own path, so the directory itself goes on PATH, and bison and flex set
# their own BISON_PKGDATADIR and M4. The fragments are held to the .config in
# both actions, on two olddefconfig results: they may be on two compilers
# (cc-option symbols feed Kconfig).
_ACTION = _own("//third_party/linux:kernel_action")
_CLANG = _own("@llvm_release//:bin/clang")

def _action(mode, flags):
    """A debian_shell's command: `mode` of kernel_action with `flags`, each a name
    and its value or list of values."""
    words = ["$(execpath %s)" % _ACTION, mode]
    for name, value in flags:
        values = value if type(value) == "list" else [value]
        words += [shell.quote("--%s=%s" % (name, v)) for v in values]
    return " ".join(words)

def _source(tarball, release_patch):
    """The flags of what every action unpacks and runs."""
    return [
        ("tarball", "$(execpath %s)" % tarball),
        ("release_patch", _locations([release_patch] if release_patch else [])),
        ("clang", "$(execpath %s)" % _CLANG),
        ("wrapper", "$(execpath %s)" % _own("//third_party/debian:flex")),
    ]

def _locations(labels):
    return ["$(execpath %s)" % label for label in labels]

def llvm_programs(names):
    """The labels of programs of LLVM, and of all that each needs."""
    return [
        _own("@llvm_release//:%s%s" % (directory, name))
        for directory in ["bin/", ""]
        for name in names
    ]

def _release_files(tarball, release_patch):
    return [tarball] + ([release_patch] if release_patch else [])

# What the build runs of LLVM: the compiler (a link to clang-23; clang.cfg
# beside it names the sysroot and the lld linker), which links the kernel's
# own host programs; the kernel itself is linked by GNU ld. With each program
# what starts it: the loader and the libraries that uml_toolenv_test checks
# (with LD_DEBUG=libs), none of them the executor's.
_LLVM_TOOLS = llvm_programs(["clang", "clang-23", "ld.lld", "lld"])

# What the compiler reads: its configuration, the glibc sysroot, its own
# headers and compiler-rt and libunwind (the cfg's `--rtlib` and
# `--unwindlib`).
_LLVM_DATA = [
    _own("@llvm_release//:clang_cfg"),
    _own("@llvm_release//:include"),
    _own("@llvm_release//:lib"),
    _own("@llvm_release//sysroot"),
]

# Every `make` of the kernel: clang compiles and GNU ld links (--ld-path
# beats the lld that clang.cfg asks for; the arguments between the markers
# are not "unused" in a compile), the build's own host programs (fixdep,
# kconfig) are linked statically so that they need no libc of the host. LD
# is the wrapper that --ld-path names, so the linker whose version the banner
# prints is the one that links. SHELL is bash as arch/um/Makefile asks (its
# vmlinux link and loader script use bash features); CONFIG_SHELL is sh.
_UML_TOOLCHAIN = [
    "LD={tools}/ld",
    "HOSTCC=clang",
    "MAKE={tools}/make",
    "SHELL=/bin/bash",
    "CONFIG_SHELL=/bin/sh",
    "CC=clang --start-no-unused-arguments --ld-path={tools}/ld " +
    "--end-no-unused-arguments",
    "HOSTLDFLAGS=-static",
    "KCFLAGS=-momit-leaf-frame-pointer",
]

# The tools the kernel build runs: each must resolve to a declared input of
# the action (a path under external/), never to the executor image's.
_USED = [
    "ar",
    "as",
    "awk",
    "basename",
    "cat",
    "chmod",
    "clang",
    "cmp",
    "cp",
    "cut",
    "date",
    "dirname",
    "echo",
    "env",
    "expr",
    "false",
    "find",
    "flex",
    "getconf",
    "grep",
    "gzip",
    "head",
    "ld",
    "ln",
    "ls",
    "make",
    "mkdir",
    "mktemp",
    "mv",
    "nm",
    "nproc",
    "objcopy",
    "patch",
    "perl",
    "printf",
    "readlink",
    "rm",
    "rmdir",
    "sed",
    "sha1sum",
    "sort",
    "tail",
    "tar",
    "tee",
    "test",
    "touch",
    "tr",
    "true",
    "uname",
    "uniq",
    "wc",
    "xargs",
    "xz",
]

# The wrappers the actions' tools are (a wrapper is a `:NAME` target of
# //third_party/debian, trixie.bzl).
# Those of _USED but clang.
_KBUILD_TOOLS = [t for t in _USED if t != "clang"] + ["bc", "bison", "m4"]

def _debian(tool):
    return _own("//third_party/debian:" + tool)

# The tree of the tools. Neither a genrule nor a debian_shell sees that a
# wrapper finds its tree beside it: the tree is a tool as well.
_TREE = _debian("trixie_host_tree")

# Tools of the executor's image that no kernel action may reach. Each is one
# the 6.18 build adapts to silently, or one that would make the bytes depend
# on the image: binutils and compilers beside the ones declared (cc, c++, g++,
# ld.bfd, ld.gold, objdump, readelf, strip, ranlib); pahole (init/Kconfig
# PAHOLE_VERSION gates the BTF options; a kernel with BTF names it in
# extra_used and so leaves this list); rustc and bindgen
# (scripts/Kconfig.include, availability probes: UML selects HAVE_RUST); git (scripts/setlocalversion appends its
# state to the release); python3 of the image (drivers/gpu/drm/msm/Kconfig
# probes `import lxml`, and a host's python3 could answer it differently on
# two executors).

# python3 is exempt where a kernel names it in extra_used (BTF: F1541, because
# resolve_btfids' libbpf runs scripts/bpf_doc.py): the one it runs is the
# wrapper of //third_party/debian:python3, a pinned python3.13 in a tree of its
# own, so the Kconfig probes stay stable (python3 is always there, at one
# version, with no lxml). It is the kernel's own build dependency, not Python
# of ours (the repository's Python freeze does not apply), and nothing else
# uses it: no guest tree, no other host tool, no UML kernel (still absent).
_ABSENT = [
    "bindgen",
    "c++",
    "cc",
    "g++",
    "git",
    "ld.bfd",
    "ld.gold",
    "objdump",
    "pahole",
    "python3",
    "ranlib",
    "readelf",
    "rustc",
    "strip",
]

def _linux_kernel_impl(
        name,
        visibility,
        arch,
        tarball,
        fragments,
        base,
        make_target,
        outputs,
        toolchain,
        extra_tools,
        host_libraries,
        extra_used,
        overlay,
        patches,
        added,
        edits,
        one_job,
        release_patch):
    # What every action gets: its PATH reaches exactly the pinned clang's
    # directory and the wrappers of the Debian tools.
    source = _source(tarball, release_patch)
    source_srcs = _release_files(tarball, release_patch) + _LLVM_DATA
    if host_libraries:
        eu_search = _own("//third_party/linux:qemu/eu_search.c")
        source += [
            ("library_tree", "$(execpath %s)" % _TREE),
            ("eu_search", "$(execpath %s)" % eu_search),
        ]
        source_srcs.append(eu_search)
    if overlay:
        source.append(("overlay", "$(execpath %s)" % overlay))
        source_srcs.append(overlay)
    source += [
        ("patch", _locations(patches)),
        ("add", ["%s=$(execpath %s)" % item for item in added.items()]),
        ("edit", edits),
    ]
    source_srcs += patches + added.values()
    build = source + [
        ("make_arg", ["-s", "ARCH=" + arch] + toolchain),
        ("fragment", _locations(fragments)),
    ]
    tools = ([_ACTION, _TREE] + _LLVM_TOOLS + extra_tools +
             [_debian(tool) for tool in _KBUILD_TOOLS])
    keys = list(outputs.keys())
    debian_shell(
        name = name + "_config",
        srcs = source_srcs + fragments,
        outs = [name + ".config"],
        cmd = _action("config", build + [
            ("base", base),
            ("output", ".config=$@"),
        ]),
        tools = tools,
        visibility = visibility,
    )
    debian_shell(
        name = name + "_build",
        srcs = source_srcs + [":" + name + "_config"] + fragments,
        outs = ["%s.%s" % (name, k) for k in keys],
        cmd = _action("build", build + [
            ("config", "$(execpath :%s_config)" % name),
            ("target", make_target.split(" ")),
            ("jobs", ["1"] if one_job else []),
            ("output", [
                "%s=$(execpath :%s.%s)" % (outputs[k], name, k)
                for k in keys
            ]),
        ]),
        # The kernel's make is parallel: ask the executor for the cores
        # (remote_cpus: 16 gave 19 and 26 s of make where 3 took 141 s).
        exec_properties = {} if one_job else remote_cpus(16, 8192),
        tools = tools,
        visibility = visibility,
    )
    native.filegroup(
        name = name,
        srcs = [":%s.%s" % (name, keys[0])],
        visibility = visibility,
    )
    for k in keys[1:]:
        native.filegroup(
            name = "%s_%s" % (name, k),
            srcs = [":%s.%s" % (name, k)],
            testonly = 1,
            visibility = visibility,
        )

    # What the actions' PATH reaches, for :uml_toolenv_test: for each tool of
    # the executor's image that a kernel build must not depend on, whether it is
    # found.
    debian_shell(
        name = name + "_toolenv",
        testonly = 1,
        srcs = source_srcs,
        outs = [name + ".toolenv"],
        cmd = _action("toolenv", source + [
            ("shell_tree", "$(execpath %s)" % _TREE),
            ("used", _USED + extra_used),
            ("absent", [t for t in _ABSENT if t not in extra_used]),
        ]) + " > $@",
        tools = tools,
        visibility = visibility,
    )

_RELEASE_PATCH = attr.label(
    configurable = False,
    doc = "kernel.org's patch-A.B.C.xz, where `tarball` is linux-A.B.tar.xz " +
          "and the kernel is to be A.B.C (releases.bzl).",
)

# A symbolic macro, so that a package of another module can call it: Bazel asks
# whether a target that the macro names is visible to this package, not to the
# caller's (https://bazel.build/extending/macros), so the tools of the kernel
# build stay closed to every other package (KBUILD_USERS).
linux_kernel = macro(
    implementation = _linux_kernel_impl,
    doc = """Builds one configuration of the kernel of `tarball`.

    `:NAME` is the first output, and `:NAME_config` the .config.
    """,
    attrs = {
        "added": attr.string_keyed_label_dict(
            configurable = False,
            doc = "files copied into the source, by their paths there. This, " +
                  "`overlay`, `patches` and `edits` are done before every " +
                  "make: the overlay, the patches, these and the edits.",
        ),
        "arch": attr.string(
            configurable = False,
            doc = "make's ARCH (`um`, `x86_64`).",
            mandatory = True,
        ),
        "base": attr.string(
            configurable = False,
            default = "defconfig",
            doc = "the make target that writes the starting .config " +
                  "(`defconfig`, `tinyconfig`).",
        ),
        "edits": attr.string_list(
            configurable = False,
            doc = "what is changed in the source, each FILE=EXPRESSION: a " +
                  "sed -E expression, which must change the file.",
        ),
        "extra_tools": attr.label_list(
            configurable = False,
            doc = "more tools of the build (for `LLVM=1`, the llvm binutils).",
        ),
        "extra_used": attr.string_list(
            configurable = False,
            doc = "names of tools the build runs besides `_USED`, which " +
                  "`:NAME_toolenv` records where they resolve to as well, " +
                  "and which are not looked for as \"absent\" (pahole, for " +
                  "a kernel with BTF).",
        ),
        "fragments": attr.label_list(
            configurable = False,
            doc = "the Kconfig fragments merged over `base`. No option is " +
                  "set by two of them.",
        ),
        "host_libraries": attr.bool(
            configurable = False,
            doc = "whether the kernel's host programs link the Debian " +
                  "tree's libelf, zlib and zstd, which are then in " +
                  "{work}/hostinc and {work}/hostlib, with " +
                  "{work}/eu_search.o (qemu/eu_search.c).",
        ),
        "make_target": attr.string(
            configurable = False,
            default = "linux",
            doc = "what make builds: targets with a space between.",
        ),
        "one_job": attr.bool(
            configurable = False,
            doc = "whether make runs one job at a time, for a " +
                  "`make_target` that kbuild would make twice at once.",
        ),
        "outputs": attr.string_dict(
            configurable = False,
            default = {
                "linux": "linux",
                "stub_exe": "arch/um/kernel/skas/stub_exe",
            },
            doc = "files of the build tree (relative to its O=) to keep, by " +
                  "key; the first is `:NAME`, each later one `:NAME_KEY` " +
                  "(testonly). The files are `:NAME.KEY`.",
        ),
        "overlay": attr.label(
            configurable = False,
            doc = "a tar file unpacked over the source.",
        ),
        "patches": attr.label_list(
            configurable = False,
            doc = "patches (`patch -p1`, from the source's root), in the " +
                  "order they are applied.",
        ),
        "release_patch": _RELEASE_PATCH,
        "tarball": attr.label(
            configurable = False,
            doc = "the kernel.org tar.xz release.",
            mandatory = True,
        ),
        "toolchain": attr.string_list(
            configurable = False,
            default = _UML_TOOLCHAIN,
            doc = "make arguments that name the compiler, linker and " +
                  "shells; {tools} is the directory of the wrappers and " +
                  "{work} the scratch directory.",
        ),
    },
)

def uml_kernel(name, tarball, config_fragments, patches = [], visibility = None):
    """Builds the `linux` executable of one UML configuration.

    `:NAME_stub_exe` is the stub executable the build embeds in it.

    Args:
      name: the target of the executable.
      tarball: label of the kernel.org tar.xz release.
      config_fragments: labels of the Kconfig fragments merged over the
        ARCH=um defconfig. No option is set by two of them.
      patches: as linux_kernel's.
      visibility: of every target.
    """
    linux_kernel(
        name = name,
        arch = "um",
        tarball = tarball,
        fragments = config_fragments,
        patches = patches,
        visibility = visibility,
    )

# make's arguments for a tree that is prepared, not built: LLVM=1 as the QEMU
# kernels, objtool and BTF off (they run tools of the Debian tree that the
# headers and compile commands do not need: `install`, libelf, pahole).
_PREPARE_ARGS = [
    "LLVM=1",
    "HOSTCC=clang",
    "MAKE={tools}/make",
    "SHELL=/bin/bash",
    "CONFIG_SHELL=/bin/sh",
    "HOSTLDFLAGS=-static",
]

# The tools of an action on a tree that is prepared, not built.
_PREPARE_TOOLS = [_ACTION, _TREE] + [
    _debian(tool)
    for tool in _KBUILD_TOOLS + ["diff", "pahole"]
] + _LLVM_TOOLS + llvm_programs([
    "llvm-ar",
    "llvm-nm",
    "llvm-objcopy",
    "llvm-objdump",
    "llvm-readelf",
    "llvm-strip",
])

def _linux_config_impl(
        name,
        visibility,
        tarball,
        release_patch,
        arch,
        base,
        fragments,
        tags):
    debian_shell(
        name = name,
        srcs = _release_files(tarball, release_patch) + _LLVM_DATA + fragments,
        outs = [name + ".config"],
        cmd = _action("config", _source(tarball, release_patch) + [
            ("make_arg", ["-s", "ARCH=" + arch] + _PREPARE_ARGS),
            ("fragment", _locations(fragments)),
            ("base", base),
            ("output", ".config=$@"),
        ]),
        tags = tags,
        tools = _PREPARE_TOOLS,
        visibility = visibility,
    )

# A symbolic macro, as linux_kernel is.
linux_config = macro(
    implementation = _linux_config_impl,
    doc = """The .config of a tree for linux_prepared_tree_run, as `NAME.config`.

    It is `base` with the fragments merged over it, then `make olddefconfig`,
    and the action fails as linux_kernel's where a fragment does not get an
    option that it sets.
    """,
    attrs = {
        "arch": attr.string(
            configurable = False,
            default = "x86_64",
            doc = "make's ARCH.",
        ),
        "base": attr.string(
            configurable = False,
            default = "defconfig",
            doc = "the make target that writes the starting .config.",
        ),
        "fragments": attr.label_list(
            configurable = False,
            doc = "Kconfig fragments. No option is set by two of them.",
        ),
        "release_patch": _RELEASE_PATCH,
        "tags": attr.string_list(
            configurable = False,
            doc = "of the target.",
        ),
        "tarball": attr.label(
            configurable = False,
            doc = "the kernel.org tar.xz release.",
            mandatory = True,
        ),
    },
)

def _linux_prepared_tree_run_impl(
        name,
        visibility,
        tarball,
        release_patch,
        arch,
        config,
        compile_files,
        command,
        out,
        outs,
        srcs,
        tools,
        tags,
        testonly):
    debian_shell(
        name = name,
        srcs = _release_files(tarball, release_patch) + [config] + _LLVM_DATA + srcs,
        outs = [out] + outs,
        cmd = " ".join([
            _action("run", _source(tarball, release_patch) + [
                ("make_arg", ["ARCH=" + arch] + _PREPARE_ARGS),
                ("config", "$(execpath %s)" % config),
                ("target", compile_files),
            ]),
            "--",
        ] + [shell.quote(word) for word in command] + ["> $(execpath %s)" % out]),
        # No CPUs asked for: the parallel part is `make prepare`, 1 to 2 s,
        # and the analysis that follows ran twice as long on the 6 CPUs that
        # 4 compute units give as on the 3 an action gets by default
        # (306 s against 140 s, two runs each, 2026-12-23).
        tags = tags,
        testonly = testonly,
        tools = _PREPARE_TOOLS + tools,
        visibility = visibility,
    )

# A symbolic macro, as linux_kernel is.
linux_prepared_tree_run = macro(
    implementation = _linux_prepared_tree_run_impl,
    doc = """Runs a program in a kernel tree that is prepared, not built.

    The tree is the source of `tarball`, or of the later release that
    `release_patch` makes of it, for `arch`, with `config` as its .config
    (the action fails if `make olddefconfig` would change it, so the tree is
    what that kernel is built from), `make prepare` run, and `compile_files`
    compiled with `V=1`: {work}/compile.log has the compile command that
    kbuild gives each. The program runs in the build directory (`O=`).
    The compiler is the pinned clang and the tools are the Debian tree's, as
    `linux_kernel`'s (the top of this file).
    """,
    attrs = {
        "arch": attr.string(
            configurable = False,
            default = "x86_64",
            doc = "make's ARCH, the architecture that `config` is for.",
        ),
        "command": attr.string_list(
            configurable = False,
            doc = "the program and its arguments, as words of a debian_shell's " +
                  "cmd with {src} for the source, {work} for the scratch " +
                  "directory and {root} for the action's directory, from " +
                  "which $(execpath) names a file.",
            mandatory = True,
        ),
        "compile_files": attr.string_list(
            configurable = False,
            doc = "make targets (`fs/fuse/readdir.o`) whose command is logged.",
            mandatory = True,
        ),
        "config": attr.label(
            configurable = False,
            doc = "the kernel's .config (`NAME_config` of a kernel, or a linux_config).",
            mandatory = True,
        ),
        "out": attr.output(
            doc = "the file of the program's standard output. Its name, and " +
                  "those of `outs`, start with the target's.",
            mandatory = True,
        ),
        "outs": attr.output_list(
            doc = "the other files the program writes.",
        ),
        "release_patch": _RELEASE_PATCH,
        "srcs": attr.label_list(
            configurable = False,
            doc = "what `command` reads.",
        ),
        "tags": attr.string_list(
            configurable = False,
            doc = "of the target.",
        ),
        "tarball": attr.label(
            configurable = False,
            doc = "the kernel.org tar.xz release.",
            mandatory = True,
        ),
        "testonly": attr.bool(
            configurable = False,
            doc = "of the target.",
        ),
        "tools": attr.label_list(
            configurable = False,
            doc = "what `command` runs.",
        ),
    },
)
