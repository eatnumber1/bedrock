# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The sources of LLVM's C++ library, for a build of it with MemorySanitizer."""

# What libcxx.BUILD compiles or includes. The rest is 2 GB unpacked.
_KEPT = ["LICENSE.TXT", "libc", "libcxx", "libcxxabi", "libunwind"]

def _libcxx_source_impl(rctx):
    rctx.download_and_extract(
        rctx.attr.url,
        sha256 = rctx.attr.sha256,
        stripPrefix = rctx.attr.strip_prefix,
    )
    for entry in rctx.path(".").readdir():
        if entry.basename not in _KEPT:
            rctx.delete(entry)
    rctx.file("BUILD.bazel", rctx.read(rctx.attr.build_file))
    return rctx.repo_metadata(reproducible = True)

libcxx_source = repository_rule(
    implementation = _libcxx_source_impl,
    attrs = {
        "build_file": attr.label(mandatory = True, allow_single_file = True),
        "sha256": attr.string(mandatory = True),
        "strip_prefix": attr.string(mandatory = True),
        "url": attr.string(mandatory = True),
    },
)
