# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The kernel.org releases of releases.txt, as an extension of this module.

`@linux_releases` has the list, RELEASES of its releases.bzl, and for each
release `:RELEASE_tarball`, the tarball of the first release of its series, and,
but for that first release itself, `:RELEASE_patch`, which makes the one of the
other. Each file is a repository of its own, so that a build fetches those of
the releases it uses and no more. releases.bzl beside this file is how another
file names them.
"""

load("@bazel_tools//tools/build_defs/repo:http.bzl", "http_file")
load(":parse_releases.bzl", "parse_releases")

def _hub_impl(rctx):
    lines = ["package(default_visibility = [\"//visibility:public\"])"]
    for name, file in rctx.attr.files.items():
        lines.append("alias(name = %r, actual = %r)" % (name, file))
    rctx.file("BUILD.bazel", "\n".join(lines) + "\n")
    rctx.file("releases.bzl", "RELEASES = %r\n" % rctx.attr.releases)
    return rctx.repo_metadata(reproducible = True)

_hub = repository_rule(
    implementation = _hub_impl,
    attrs = {
        "files": attr.string_dict(
            doc = "The label of the file that each target is.",
            mandatory = True,
        ),
        "releases": attr.string_list(mandatory = True),
    },
)

def _fetched(name, sha256):
    """Declares the repository of the file `name`, and gives its label."""
    repository = "linux_file_" + name
    http_file(
        name = repository,
        downloaded_file_path = name,
        sha256 = sha256,
        urls = ["https://cdn.kernel.org/pub/linux/kernel/v%s.x/%s" % (
            name.split("-")[1].split(".")[0],
            name,
        )],
    )
    return "@%s//file" % repository

def _kernel_releases_impl(module_ctx):
    releases, error = parse_releases(
        module_ctx.read(Label("//third_party/linux:releases.txt")),
    )
    if error:
        fail("third_party/linux/releases.txt: " + error)
    files = {}
    tarballs = {}
    for release, source in releases.items():
        if source.tarball not in tarballs:
            tarballs[source.tarball] = _fetched(source.tarball, source.tarball_sha256)
        files[release + "_tarball"] = tarballs[source.tarball]
        if source.patch:
            files[release + "_patch"] = _fetched(source.patch, source.patch_sha256)
    _hub(name = "linux_releases", files = files, releases = releases.keys())
    return module_ctx.extension_metadata(reproducible = True)

kernel_releases = module_extension(implementation = _kernel_releases_impl)
