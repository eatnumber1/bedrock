# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Debian's valgrind, which sees what a program does.

The pin and the licence are in README.md. A repository rule, because
http_archive unpacks the package and not the data.tar.xz in it. Its lackey is
built here, from valgrind's source with a patch of ours and the libraries of the
package.
"""

_BUILD = """\
load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library")

package(
    default_testonly = 1,
    default_visibility = ["//visibility:public"],
)

exports_files([
    "bin/valgrind.bin",
    # What valgrind.bin looks for in the directory that VALGRIND_LIB names.
    "libexec/valgrind/callgrind-amd64-linux",
    "libexec/valgrind/default.supp",
    "libexec/valgrind/vgpreload_core-amd64-linux.so",
])

# The requests that a program makes of callgrind. BSD-style: the programs, which
# are GPL, stay processes of their own.
cc_library(
    name = "callgrind_h",
    hdrs = [
        "include/valgrind/callgrind.h",
        "include/valgrind/valgrind.h",
    ],
    includes = ["include/valgrind"],
    target_compatible_with = ["@platforms//cpu:x86_64"],
)

# A program without a libc, as all of valgrind's tools are: it has to work while
# the traced program's own does. It is where their Makefile puts them, which is
# where no program is.
_ARCHIVES = [
    "lib/x86_64-linux-gnu/valgrind/libcoregrind-amd64-linux.a",
    "lib/x86_64-linux-gnu/valgrind/libvex-amd64-linux.a",
    "lib/x86_64-linux-gnu/valgrind/libgcc-sup-amd64-linux.a",
]

cc_binary(
    name = "libexec/valgrind/lackey-amd64-linux",
    srcs = ["lackey/lk_main.c"] + glob(["include/valgrind/**/*.h"]),
    additional_linker_inputs = _ARCHIVES,
    copts = [
        "-fno-builtin",
        "-fno-stack-protector",
        "-fno-strict-aliasing",
        "-fno-pie",
        "-U_FORTIFY_SOURCE",
        # It is not our code, and our warnings are not what it is written for.
        "-w",
    ],
    features = ["fully_static_link"],
    includes = ["include/valgrind"],
    linkopts = [
        "-no-pie",
        "-nostartfiles",
        "-Wl,-u,_start",
        "-Wl,--image-base=0x58000000",
        "-Wl,--start-group",
    ] + ["$(location %s)" % archive for archive in _ARCHIVES] + [
        "-Wl,--end-group",
    ],
    local_defines = [
        "VGA_amd64=1",
        "VGO_linux=1",
        "VGP_amd64_linux=1",
        "VGPV_amd64_linux_vanilla=1",
    ],
    target_compatible_with = ["@platforms//cpu:x86_64"],
)
"""

def _version(rctx, path, before):
    """What stands in quotes after `before` in the file `path`."""
    text = rctx.read(path)
    if before not in text:
        fail("%s has no %s" % (path, before))
    return text.partition(before)[2].partition("'" if before.endswith("'") else '"')[0]

def _valgrind_impl(rctx):
    rctx.download_and_extract(
        rctx.attr.url,
        "package",
        sha256 = rctx.attr.sha256,
        type = "deb",
    )
    rctx.extract("package/data.tar.xz", strip_prefix = "usr")
    rctx.delete("package")
    rctx.download_and_extract(
        rctx.attr.source_url,
        "source",
        sha256 = rctx.attr.source_sha256,
        strip_prefix = rctx.attr.source_strip_prefix,
    )
    packaged = _version(rctx, "include/valgrind/config.h", '#define VERSION "')
    source = _version(rctx, "source/configure", "\nPACKAGE_VERSION='")
    if packaged != source:
        fail("the package is valgrind %s and the source %s: pin both alike" %
             (packaged, source))
    rctx.delete("libexec/valgrind/lackey-amd64-linux")
    rctx.file("lackey/lk_main.c", rctx.read("source/lackey/lk_main.c"))
    rctx.delete("source")
    rctx.patch(rctx.attr.lackey_patch, strip = 1)
    rctx.file("BUILD.bazel", _BUILD)
    return rctx.repo_metadata(reproducible = True)

valgrind = repository_rule(
    implementation = _valgrind_impl,
    attrs = {
        "lackey_patch": attr.label(mandatory = True),
        "sha256": attr.string(mandatory = True),
        "source_sha256": attr.string(mandatory = True),
        "source_strip_prefix": attr.string(mandatory = True),
        "source_url": attr.string(mandatory = True),
        "url": attr.string(mandatory = True),
    },
)
