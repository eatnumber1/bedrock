# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The pass of //tools/sink_addresses as a plugin for clang and lld.

A repository of its own, so that a change of the pass does not unpack LLVM
again. A target can't make it: every target here needs the toolchain, and the
plugin is a part of that.
"""

_SOURCES = [
    Label("//tools/sink_addresses:address_check.cc"),
    Label("//tools/sink_addresses:plugin.cc"),
    Label("//tools/sink_addresses:sink_addresses.cc"),
]
_HEADERS = [
    Label("//tools/sink_addresses:address_check.h"),
    Label("//tools/sink_addresses:sink_addresses.h"),
]
_CLANG = Label("@llvm_release//:bin/clang++")

_PLUGIN = "sink_addresses.so"

_BUILD = """\
filegroup(
    name = "plugin",
    srcs = ["%s"],
    visibility = ["//visibility:public"],
)
""" % _PLUGIN

def _sink_addresses_plugin_impl(rctx):
    for file in _SOURCES + _HEADERS:
        rctx.watch(file)
    clang = rctx.path(_CLANG)
    release = clang.dirname.dirname
    result = rctx.execute([
        clang,
        # As PLUGIN_COPTS of //tools/tidy_plugin:plugin.bzl, and for a release.
        "-nostdinc",
        "-std=c++17",
        "-fno-rtti",
        "-fno-exceptions",
        "-fPIC",
        "-O2",
        # The same bytes wherever the repository is made.
        "-ffile-prefix-map=%s=." % release,
        # An error names its file from the root, and none is left out:
        # //tools/own_mistakes reads them.
        "-ferror-limit=0",
        "-I.",
    ] + [
        "-isystem%s/%s" % (release, directory)
        for directory in rctx.attr.includes
    ] + [
        # Its undefined symbols are those of the clang or the lld that loads it.
        "-shared",
        "-nostdlib",
        "-Wl,--strip-all",
        "-o",
        rctx.path(_PLUGIN),
    ] + [
        "%s/%s" % (source.package, source.name)
        for source in _SOURCES
    ], working_directory = str(rctx.path(_SOURCES[0]).dirname.dirname.dirname))
    if result.return_code != 0:
        fail("compiling //tools/sink_addresses:\n" + result.stderr)
    rctx.file("BUILD.bazel", _BUILD)
    return rctx.repo_metadata(reproducible = True)

sink_addresses_plugin = repository_rule(
    implementation = _sink_addresses_plugin_impl,
    attrs = {
        "includes": attr.string_list(
            mandatory = True,
            doc = "The directories of @llvm_release with the headers that a " +
                  "plugin needs, in this order.",
        ),
    },
    doc = "Compiles //tools/sink_addresses with @llvm_release.",
)
