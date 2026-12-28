# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A library of another project whose headers ours can name.

With layering_check a target includes only the headers of a library in its
`deps`. Some libraries of other projects have none of their own: their headers
belong to a library below them that is private.
"""

load("@rules_cc//cc:find_cc_toolchain.bzl", "find_cpp_toolchain", "use_cc_toolchain")
load("@rules_cc//cc/common:cc_common.bzl", "cc_common")
load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")

def _is_named(header, name):
    """Whether the path of `header` ends in `name`, or has that directory."""
    path = "/" + header.path
    if name.endswith("/"):
        return "/" + name in path
    return path.endswith("/" + name)

def _exported_headers_impl(ctx):
    below = ctx.attr.dep[CcInfo]
    all_headers = below.compilation_context.headers.to_list()
    headers = {}
    for name in ctx.attr.headers:
        named = [each for each in all_headers if _is_named(each, name)]
        if not named:
            fail("%s: %s has no header %s; fix: name one that it has" %
                 (ctx.label, ctx.attr.dep.label, name))
        headers.update({each: None for each in named})
    cc_toolchain = find_cpp_toolchain(ctx)

    # Compiles nothing. It makes a module map, which says that these headers are
    # of this target.
    compilation_context, _ = cc_common.compile(
        actions = ctx.actions,
        name = ctx.label.name,
        cc_toolchain = cc_toolchain,
        compilation_contexts = [below.compilation_context],
        feature_configuration = cc_common.configure_features(
            ctx = ctx,
            cc_toolchain = cc_toolchain,
            requested_features = ctx.features,
            unsupported_features = ctx.disabled_features,
        ),
        public_hdrs = headers.keys(),
    )
    return [
        ctx.attr.dep[DefaultInfo],
        CcInfo(
            compilation_context = compilation_context,
            linking_context = below.linking_context,
        ),
    ]

exported_headers = rule(
    doc = "`dep`, as a library whose own headers are `headers`.",
    implementation = _exported_headers_impl,
    attrs = {
        "dep": attr.label(mandatory = True, providers = [CcInfo]),
        "headers": attr.string_list(
            doc = "The end of a header's path, or a directory with a `/` at " +
                  "its end. Each has to name a header of `dep` or of what " +
                  "it depends on.",
            allow_empty = False,
            mandatory = True,
        ),
    },
    fragments = ["cpp"],
    provides = [CcInfo],
    toolchains = use_cc_toolchain(),
)
