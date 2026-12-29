# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Debian's build of each glibc from 2.38 on, as an extension.

`@glibc_builds//:NAME` is the libc.so.6 of the build NAME, and BUILDS of its
builds.bzl has the names. Each is a repository of its own, which is fetched only
when a target of it is built. README.md says which builds there are, and why.
"""

_URL = "https://snapshot.debian.org/archive/debian/%s/pool/main/g/glibc/libc6_%s_amd64.deb"

# The package libc6 of each: the time of its snapshot, its version and its
# sha256.
_PACKAGES = {
    "glibc_2_38": ("20240705T023049Z", "2.38-14", "92dc7beade1b304ff8b87479bb329b4216d78db6be35b2f7ea4240130c16fbc2"),
    "glibc_2_39": ("20240814T203402Z", "2.39-7", "ed97e0dc6181ef7803da49aca472f4c6a8b9bf111b3c36cff4669db38ebcce75"),
    "glibc_2_40": ("20250215T145719Z", "2.40-7", "5072445cef9e11283bd5aa9ceb3debdc737baf0c93ae77949096ae6fc47a2c96"),
    "glibc_2_42": ("20260619T025701Z", "2.42-17", "23b27afdc6463a607187337c30659d2e3f8d79e83c545e65220ee7692e5b88dc"),
    "glibc_2_43": ("20261217T083433Z", "2.43-10", "3e6250d646dd0d2636b2fc75f9a9ebf79efdefef23df459b6ec04b14fa3d10ab"),
    "glibc_2_44": ("20261225T202854Z", "2.44-7", "cc840db481ca03b3f9f124e099248c39ffc77355b81fffc194f9a8333badc0a0"),
}

_LIBRARY = "libc.so.6"

def _package_impl(rctx):
    rctx.download_and_extract(
        rctx.attr.url,
        "package",
        sha256 = rctx.attr.sha256,
        type = "deb",
    )
    data = [
        member
        for member in rctx.path("package").readdir()
        if member.basename.startswith("data.tar.")
    ]
    if len(data) != 1:
        fail("%s: not one data.tar.*" % rctx.attr.url)
    rctx.extract(data[0], "data")

    rctx.file("BUILD.bazel", "exports_files([%r])\n" % _LIBRARY)
    rctx.file(_LIBRARY, rctx.read("data/usr/lib/x86_64-linux-gnu/" + _LIBRARY), legacy_utf8 = False)
    rctx.delete("package")
    rctx.delete("data")
    return rctx.repo_metadata(reproducible = True)

_package = repository_rule(
    implementation = _package_impl,
    attrs = {
        "sha256": attr.string(mandatory = True),
        "url": attr.string(mandatory = True),
    },
)

def _hub_impl(rctx):
    lines = ["package(default_visibility = [\"//visibility:public\"])"]
    for name, library in rctx.attr.builds.items():
        lines.append("alias(name = %r, actual = %r)" % (name, library))
    rctx.file("BUILD.bazel", "\n".join(lines) + "\n")
    rctx.file("builds.bzl", "BUILDS = %r\n" % rctx.attr.builds.keys())
    return rctx.repo_metadata(reproducible = True)

_hub = repository_rule(
    implementation = _hub_impl,
    attrs = {
        "builds": attr.string_dict(
            doc = "The label of each build's library.",
            mandatory = True,
        ),
    },
)

def _glibc_builds_impl(module_ctx):
    builds = {}
    for name, (snapshot, version, sha256) in _PACKAGES.items():
        _package(name = name, url = _URL % (snapshot, version), sha256 = sha256)
        builds[name] = "@%s//:%s" % (name, _LIBRARY)
    _hub(name = "glibc_builds", builds = builds)
    return module_ctx.extension_metadata(reproducible = True)

glibc_builds = module_extension(implementation = _glibc_builds_impl)
