# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""deb_data: the files of a Debian package as a tar that is not compressed.

rules_distroless makes a gzip of them with a genrule, which runs the machine's
shell. This runs the same pinned zstd, which reads xz and gzip too, by itself.
"""

_ZSTD = "@bazel_lib//lib:zstd_toolchain_type"

def _deb_data_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".tar")
    ctx.actions.run(
        executable = ctx.toolchains[_ZSTD].zstdinfo.binary,
        # Bazel's sandbox gives an input as a symlink, which zstd reads only with
        # --force.
        arguments = [
            "--decompress",
            "--force",
            "--quiet",
            "-o",
            out.path,
            ctx.file.src.path,
        ],
        inputs = [ctx.file.src],
        outputs = [out],
        toolchain = _ZSTD,
        mnemonic = "DebData",
        progress_message = "Decompressing %{label}",
    )
    return [DefaultInfo(files = depset([out]))]

deb_data = rule(
    implementation = _deb_data_impl,
    attrs = {
        "src": attr.label(
            mandatory = True,
            allow_single_file = [".tar.gz", ".tar.xz", ".tar.zst"],
            doc = "The package's data.tar.xz, or another of dpkg's formats.",
        ),
    },
    toolchains = [_ZSTD],
    doc = "Decompresses the data of a package.",
)
