# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The pinned LLVM distribution with its own sysroot and runtime (7.1b).

    llvm_distribution(
        name = "llvm_release",
        url = "https://github.com/llvm/llvm-project/releases/download/...",
        sha256 = "...",
        strip_prefix = "LLVM-23.1.8-Linux-X64",
        llvm_major_version = "23",
        sysroot_debs = {"https://snapshot.debian.org/...deb": "<sha256>"},
        runtime_debs = {
            "https://snapshot.debian.org/...deb": [
                "<sha256>",
                "usr/lib/x86_64-linux-gnu",
            ],
        },
    )

One repository holds everything a C/C++ action needs from outside the Bazel
workspace, so that the host contributes only its kernel and the shell Bazel
itself uses:

- LLVM's own release tarball (clang, lld, libc++, compiler-rt, the tools),
  laid out as toolchains_llvm's `BUILD.llvm_repo` expects, so toolchain.bzl
  hands the repository to toolchains_llvm as its toolchain root.
  extract.py leaves out the static libraries of LLVM, MLIR and flang, lldb
  and the tools nothing here runs (9.7 of the 11.6 GB).
- `sysroot/`: the target's glibc headers and static libraries and the Linux
  UAPI headers, merged from pinned Debian packages (a package of its own with
  a `sysroot` filegroup, which is the shape toolchains_llvm's `sysroot` takes).
  `bin/clang.cfg` makes it the default sysroot of every clang invocation, and
  names the linker and the runtime libraries, so a configure script's probe
  (liburing's) sees the same headers and links the same way as the build.
- `lib/`: the shared libraries the release's binaries link, from pinned Debian
  packages: libstdc++, libgcc_s, zlib and libgmp, and the sysroot's libc,
  libm and loader.
- `plugin_api/`: the headers a plugin of clang-tidy is compiled against
  (`:plugin_api`).
- `bin/NAME` for each program of the release is `launcher` (launcher.h), and
  the program itself is `bin/real/NAME`. The launcher starts it with the loader
  and the libraries of `lib/`, so no program of the release takes the host's.
  This rule compiles the launcher, with the release's clang and linker, which it
  runs by that loader itself. An action that runs `bin/NAME` takes the target
  `NAME`, which is all three.

The rule re-runs when any of its inputs changes: its attributes, this file,
extract.py, the launcher, the hermetic Python and the template of
toolchains_llvm. It returns
`repo_metadata(reproducible = True)`, so Bazel's repository contents cache
shares one fetch across output bases.

The pins are in toolchain.bzl.
"""

_BUILD_TEMPLATE = Label("@toolchains_llvm//toolchain:BUILD.llvm_repo.tpl")
_PYTHON = Label("@python_3_12_x86_64-unknown-linux-gnu//:bin/python3")
_EXTRACT = Label("//third_party/llvm:extract.py")
_LAUNCHER = [
    Label("//third_party/llvm:launcher.cc"),
    Label("//third_party/llvm:launcher_main.cc"),
]
_LAUNCHER_HEADER = Label("//third_party/llvm:launcher.h")

# What sink_addresses.bzl makes, in a repository of its own.
_SINK_ADDRESSES = str(Label("@sink_addresses//:plugin"))

# What a program of the release loads from the C library, and the loader.
_LIBC = ["ld-linux-x86-64.so.2", "libc.so.6", "libm.so.6"]

# The major version of the GCC whose C++ library runtime_debs and
# plugin_api_debs name.
_LIBSTDCXX = "14"

# Where _unpack_libc puts them.
_LIBC_LIB = "libc6/data/usr/lib/x86_64-linux-gnu"

# Flags for every clang the repository provides (clang.cfg; clang++.cfg adds
# the C++ library). The link-only ones sit between the markers that stop
# clang warning about an unused argument in a compile that does not link.
_CONFIG = """\
--sysroot=<CFGDIR>/../sysroot
--start-no-unused-arguments
-fuse-ld=lld
--rtlib=compiler-rt
--unwindlib=libunwind
%s--end-no-unused-arguments
"""

# What the launcher needs in every action that runs a program of the release.
# Not `lib/*.so*`: it holds libclang-cpp (80 MB).
_RUNTIME_FILEGROUP = """
filegroup(
    name = "runtime_libs",
    srcs = glob([
        "lib/ld-linux-x86-64.so.2",
        "lib/libc.so.6",
        "lib/libgcc_s.so.1",
        "lib/libgmp.so.10",
        "lib/libm.so.6",
        "lib/libstdc++.so.6*",
        "lib/libz.so.1*",
    ]),
    visibility = ["//visibility:public"],
)
"""

# LLVM's libunwind, which each program is linked with (--unwindlib, above).
_LIBUNWIND = """
cc_library(
    name = "libunwind",
    hdrs = [
        "include/__libunwind_config.h",
        "include/libunwind.h",
    ],
    strip_include_prefix = "include",
    visibility = ["//visibility:public"],
)
"""

# What a plugin of clang-tidy (//tools/tidy_plugin) is compiled against: the
# headers of its libraries, and those of the C++ library that the release's
# programs are linked with, which is GCC's and not the toolchain's. A plugin
# has its symbols from the clang-tidy that loads it. The compiler's and the C
# library's headers are named too: libstdc++ takes <stdlib.h> from the next
# directory, which would be the toolchain's libc++.
_PLUGIN_API = """
cc_library(
    name = "plugin_api",
    hdrs = glob(["plugin_api/**"]),
    includes = %s,
    visibility = ["//visibility:public"],
)
"""

def plugin_api_includes(llvm_major_version):
    """The directories of plugin_api's headers, in the order they need."""
    return [
        "plugin_api/libstdc++/c++/" + _LIBSTDCXX,
        "plugin_api/libstdc++/x86_64-linux-gnu/c++/" + _LIBSTDCXX,
        "plugin_api/include",
        "lib/clang/%s/include" % llvm_major_version,
        "sysroot/usr/include/x86_64-linux-gnu",
        "sysroot/usr/include",
    ]

# For each program of bin/, a target of its name with all that it needs, beside
# those of the template.
_PROGRAM_FILEGROUPS = """
[
    filegroup(
        name = real.removeprefix("bin/real/"),
        srcs = [
            real.replace("/real/", "/"),
            real,
            ":runtime_libs",
        ],
        visibility = ["//visibility:public"],
    )
    for real in glob(["bin/real/*"])
    if not existing_rule(real.removeprefix("bin/real/"))
]
"""

# The configuration files and the runtime libraries as inputs of compile and
# link actions, through the template's `clang` filegroup, which both take. Not
# through toolchains_llvm's extra_compiler_files: those also become umbrellas
# of the toolchain's module map, and clang warns about each file that is one
# (//tools/warnings:umbrella_fixture). So are the plugins, which a flag names.
_CFG_FILEGROUP = """
filegroup(
    name = "clang_cfg",
    srcs = [
        "bin/clang++.cfg",
        "bin/clang-cpp.cfg",
        "bin/clang.cfg",
        "bin/real/clang",
        "bin/real/clang++",
        "bin/real/clang-cpp",
        "bin/real/clang-scan-deps",
        ":runtime_libs",
        "%s",
    ],
    visibility = ["//visibility:public"],
)
"""

# The template's filegroups of the tools that run on their own (the archiver,
# the assembler, objcopy and the others): toolchains_llvm has no hook for extra
# files of these actions, so their srcs get the runtime libraries here.
_TOOL_FILEGROUPS = {
    "ar": ["bin/llvm-ar"],
    "as": ["bin/clang", "bin/llvm-as"],
    "clang-apply-replacements": ["bin/clang-apply-replacements"],
    "clang-format": ["bin/clang-format"],
    "clang-tidy": ["bin/clang-tidy"],
    "dwp": ["bin/llvm-dwp"],
    "nm": ["bin/llvm-nm"],
    "objcopy": ["bin/llvm-objcopy"],
    "objdump": ["bin/llvm-objdump"],
    "profdata": ["bin/llvm-profdata"],
    "ranlib": ["bin/llvm-ranlib"],
    "readelf": ["bin/llvm-readelf"],
    "strip": ["bin/llvm-strip"],
    "symbolizer": ["bin/llvm-symbolizer"],
}

def _with_runtime_libs(template):
    """The template's BUILD text with the libraries and .cfg files added."""
    for name, srcs in _TOOL_FILEGROUPS.items():
        old = 'filegroup(\n    name = "%s",\n    srcs = [%s],\n)' % (
            name,
            ", ".join(['"%s"' % src for src in srcs]) if len(srcs) == 1 else "\n" + "".join(['        "%s",\n' % src for src in srcs]) + "    ",
        )
        real = [src.replace("bin/", "bin/real/") for src in srcs]
        new = old.replace(
            "],\n)",
            "] + [%s],\n)" % ", ".join(['"%s"' % src for src in real + [":runtime_libs"]]),
        )
        if template.count(old) != 1:
            fail("the toolchains_llvm template has no filegroup %s of " % name +
                 "the shape llvm.bzl rewrites; update _TOOL_FILEGROUPS")
        template = template.replace(old, new)
    for name, more in {
        "clang": [":clang_cfg"],
        "ld": ["bin/real/ld.lld", "bin/real/ld64.lld", ":runtime_libs"],
    }.items():
        old = 'filegroup(\n    name = "%s",\n' % name
        start = template.find("    srcs = [\n", template.find(old))
        if template.count(old) != 1 or start < 0:
            fail("the toolchains_llvm template has no filegroup %s of the " % name +
                 "shape llvm.bzl rewrites")
        start += len("    srcs = [\n")
        template = (template[:start] +
                    "".join(['        "%s",\n' % src for src in more]) +
                    template[start:])
    old = 'srcs = glob(["bin/**"]),'
    if template.count(old) != 1:
        fail("the toolchains_llvm template has no filegroup bin of the shape " +
             "llvm.bzl rewrites")
    return template.replace(old, 'srcs = glob(["bin/**"]) + [":runtime_libs"],')

def _loaded(rctx, program):
    """The words that run `program` with the C library of _unpack_libc."""
    libc = rctx.path(_LIBC_LIB)
    return [
        libc.get_child("ld-linux-x86-64.so.2"),
        "--inhibit-cache",
        "--library-path",
        "%s:%s" % (libc, rctx.path("lib")),
        "--argv0",
        program,
        program,
    ]

def _run(rctx, words, what):
    result = rctx.execute(words, timeout = 3600)
    if result.return_code != 0:
        fail("%s: %s" % (what, result.stderr.strip()))

def _python(rctx, args, what):
    python = _loaded(rctx, rctx.path(_PYTHON).realpath)
    _run(rctx, python + ["-I", rctx.path(_EXTRACT)] + args, what)

def _unpack_deb(rctx, url, sha256, index, output, strip_prefix = ""):
    deb = "debs/%d.deb" % index
    work = "debs/%d" % index
    rctx.download(url, deb, sha256 = sha256)
    rctx.extract(deb, output = work)  # the ar archive: control and data
    data = None
    for member in rctx.path(work).readdir():
        if member.basename.startswith("data.tar."):
            data = member
    if data == None:
        fail("%s: no data.tar.* member" % url)
    args = ["deb", data, output]
    if strip_prefix:
        args += ["--strip-prefix", strip_prefix]
    _python(rctx, args, "unpacking %s" % url)
    rctx.delete(work)
    rctx.delete(deb)

def _unpack_libc(rctx):
    """Unpacks the sysroot's C library with nothing but Bazel: what runs the
    programs of the fetch, Python among them, before there is a sysroot."""
    urls = [
        url
        for url in rctx.attr.sysroot_debs
        if url.split("/")[-1].startswith("libc6_")
    ]
    if len(urls) != 1:
        fail("sysroot_debs names %d libc6 packages, not one" % len(urls))
    rctx.download(urls[0], "libc6.deb", sha256 = rctx.attr.sysroot_debs[urls[0]])
    rctx.extract("libc6.deb", output = "libc6")
    rctx.extract("libc6/data.tar.xz", output = "libc6/data")
    rctx.delete("libc6.deb")

def _compile_launcher(rctx):
    """Compiles bin/launcher, which starts every program of bin/ (launcher.h)."""
    bin = rctx.path("bin")
    root = str(bin.dirname)
    objects = []
    for source in _LAUNCHER:
        name = source.name.removesuffix(".cc") + ".o"
        objects.append(name)
        _run(rctx, _loaded(rctx, bin.get_child("clang++")) + [
            "-no-canonical-prefixes",
            "-std=c++20",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-DLAUNCHER_REPOSITORY=\"%s\"" % rctx.name.lstrip("@"),
            # The same bytes wherever the repository is made.
            "-ffile-prefix-map=%s=." % root,
            "-I" + str(rctx.path(_LAUNCHER_HEADER).dirname.dirname.dirname),
            "-c",
            rctx.path(source),
            "-o",
            name,
        ], "compiling the launcher")

    # As `clang++ -static` links. It would run bin/ld.lld with the host's loader.
    compiler = "lib/clang/%s/lib/x86_64-unknown-linux-gnu/" % rctx.attr.llvm_major_version
    libc = "sysroot/usr/lib/x86_64-linux-gnu/"
    _run(rctx, _loaded(rctx, bin.get_child("ld.lld")) + [
        "--sysroot=sysroot",
        "-static",
        "--strip-all",
        "-o",
        "launcher",
        libc + "crt1.o",
        libc + "crti.o",
        compiler + "clang_rt.crtbegin.o",
        "-Llib/x86_64-unknown-linux-gnu",
        "-L" + libc,
    ] + objects + [
        "-lc++",
        "-lc++abi",
        "-lm",
        "--start-group",
        compiler + "libclang_rt.builtins.a",
        "-l:libunwind.a",
        "-lc",
        "--end-group",
        compiler + "clang_rt.crtend.o",
        libc + "crtn.o",
    ], "linking the launcher")
    for name in objects:
        rctx.delete(name)

def _llvm_distribution_impl(rctx):
    # A path of a label is not watched by itself: without these, editing the
    # script (its skip list) or changing the interpreter would not refetch
    # the repository.
    for label in [_EXTRACT, _PYTHON, _LAUNCHER_HEADER] + _LAUNCHER:
        rctx.watch(label)

    template = _with_runtime_libs(rctx.read(_BUILD_TEMPLATE))
    rctx.file("BUILD.bazel", template.format(
                                 LLVM_VERSION = rctx.attr.llvm_major_version,
                             ) + _RUNTIME_FILEGROUP + _LIBUNWIND + _CFG_FILEGROUP % _SINK_ADDRESSES + _PROGRAM_FILEGROUPS +
                             _PLUGIN_API % repr(plugin_api_includes(rctx.attr.llvm_major_version)))
    _unpack_libc(rctx)
    rctx.download(rctx.attr.url, "llvm.tar.xz", sha256 = rctx.attr.sha256)
    _python(
        rctx,
        ["llvm", "llvm.tar.xz", rctx.attr.strip_prefix, "."],
        "extracting the LLVM release",
    )
    rctx.delete("llvm.tar.xz")

    # The target sysroot, merged in package order (a later package's file
    # replaces an earlier one's).
    rctx.file("sysroot/BUILD.bazel", """\
# Generated by third_party/llvm/llvm.bzl.
filegroup(
    name = "sysroot",
    srcs = ["."],
    visibility = ["//visibility:public"],
)
""")
    index = 0
    for url, sha256 in rctx.attr.sysroot_debs.items():
        _unpack_deb(rctx, url, sha256, index, "sysroot")
        index += 1

    # Debian 13's packages are merged-usr: libc.so's linker script names
    # /lib/x86_64-linux-gnu/libc.so.6 and /lib64/ld-linux-x86-64.so.2.
    _python(rctx, ["usrmerge", "sysroot"], "merging the sysroot's /usr")
    rctx.file("bin/clang.cfg", _CONFIG % "")
    rctx.file("bin/clang-cpp.cfg", _CONFIG % "")
    rctx.file("bin/clang++.cfg", _CONFIG % "-stdlib=libc++\n")

    # The runtime libraries of the release's binaries, flattened into lib/.
    for url, spec in rctx.attr.runtime_debs.items():
        _unpack_deb(rctx, url, spec[0], index, "lib", spec[1])
        index += 1

    # The headers of that C++ library.
    for url, sha256 in rctx.attr.plugin_api_debs.items():
        _unpack_deb(rctx, url, sha256, index, "plugin_api/libstdc++", "usr/include")
        index += 1

    _compile_launcher(rctx)
    _python(
        rctx,
        ["launchers", ".", "launcher", _LIBC_LIB] + _LIBC,
        "putting the launcher in place of each program",
    )
    rctx.delete("launcher")
    rctx.delete("libc6")
    rctx.delete("debs")

    # What this fetch wrote is a function of the attributes and of the files
    # watched above: every download is pinned by sha256, the programs that ran
    # are pinned too, with the C library they ran with, and the release's tree
    # is the same for every output base. Bazel's repository contents cache
    # therefore serves it to every output base, so a cold worktree does not extract
    # the release again.
    return rctx.repo_metadata(reproducible = True)

llvm_distribution = repository_rule(
    implementation = _llvm_distribution_impl,
    attrs = {
        "llvm_major_version": attr.string(mandatory = True),
        "plugin_api_debs": attr.string_dict(
            doc = "{URL of a .deb: sha256}, whose usr/include goes to " +
                  "plugin_api/libstdc++: the C++ library of the release's " +
                  "programs.",
        ),
        "runtime_debs": attr.string_list_dict(
            doc = "{URL of a .deb: [sha256, directory of the package whose " +
                  "files go to lib/]}.",
        ),
        "sha256": attr.string(mandatory = True),
        "strip_prefix": attr.string(mandatory = True),
        "sysroot_debs": attr.string_dict(
            doc = "{URL of a .deb: sha256}, merged into sysroot/ in order.",
        ),
        "url": attr.string(mandatory = True),
    },
    doc = "LLVM's release plus a pinned Debian sysroot and runtime libraries.",
)
