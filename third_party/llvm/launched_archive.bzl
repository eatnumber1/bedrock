# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""An archive of prebuilt programs that run with the C library of @llvm_release.

    launched_archive(
        name = "z3_prebuilt",
        url = "https://...",
        integrity = "sha256-...",
        programs = ["z3-4.15.2-x64-glibc-2.39/bin/z3"],
    )

A dynamically linked program takes the loader and the libraries of the machine.
Each of `programs`, DIR/bin/NAME, is the launcher of @llvm_release instead
(launcher.h), and the program is DIR/bin/real/NAME. DIR/lib has the libraries
that @llvm_release pins. An action takes the whole archive, `:all`.
"""

_LAUNCHER = Label("@llvm_release//:bin/launcher")

# All that a program may load: @llvm_release pins no other.
_LIBRARIES = [
    "ld-linux-x86-64.so.2",
    "libc.so.6",
    "libgcc_s.so.1",
    "libgmp.so.10",
    "libm.so.6",
    "libstdc++.so.6",
    "libz.so.1",
]

_BUILD = """\
exports_files(glob(["**"]))

filegroup(
    name = "all",
    srcs = glob(["**"]),
    visibility = ["//visibility:public"],
)
"""

def copy_program(rctx, label, destination):
    """A copy of a file of another repository, which this one then watches.

    Not a link: that breaks where Bazel keeps the repository elsewhere
    (--repo_contents_cache), and a glob leaves it out while the other
    repository is fetched again.
    """
    rctx.file(
        destination,
        rctx.read(label),
        executable = True,
        legacy_utf8 = False,
    )

def _launched_archive_impl(rctx):
    rctx.download_and_extract(rctx.attr.url, integrity = rctx.attr.integrity)
    rctx.file("BUILD.bazel", _BUILD)
    roots = {}
    for program in rctx.attr.programs:
        directory, _, name = program.rpartition("/")
        if not directory.endswith("/bin"):
            fail("%s is not DIR/bin/NAME" % program)
        rctx.rename(program, "%s/real/%s" % (directory, name))
        copy_program(rctx, _LAUNCHER, program)
        roots[directory.removesuffix("/bin")] = True
    for root in roots:
        for library in _LIBRARIES:
            copy_program(
                rctx,
                _LAUNCHER.same_package_label("lib/" + library),
                "%s/lib/%s" % (root, library),
            )
    return rctx.repo_metadata(reproducible = True)

launched_archive = repository_rule(
    implementation = _launched_archive_impl,
    attrs = {
        "integrity": attr.string(mandatory = True),
        "programs": attr.string_list(mandatory = True),
        "url": attr.string(mandatory = True),
    },
    doc = "Prebuilt programs, run with the C library of @llvm_release.",
)
