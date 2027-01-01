# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test that what the requests of a program share is guarded, or listed."""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("@rules_cc//cc:find_cc_toolchain.bzl", "find_cpp_toolchain", "use_cc_toolchain")
load("@rules_cc//cc/common:cc_common.bzl", "cc_common")
load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")
load("//tools:style_checks.bzl", "compile_flags")

_Facts = provider(
    "What tools/tidy_plugin's bedrock-shared-state says of C++ files.",
    fields = {"files": "A depset of the facts of a target and of its deps."},
)

_CONFIG = (
    "--config={CheckOptions: {bedrock-shared-state.Output: '%s'}}"
)

def _facts_aspect_impl(target, ctx):
    deps = [
        dep[_Facts].files
        for attribute in ("deps", "implementation_deps", "srcs")
        for dep in getattr(ctx.rule.attr, attribute, [])
        if _Facts in dep
    ]
    outside = target.label.repo_name.startswith("abseil-cpp")
    sources = [] if outside or CcInfo not in target else [
        source
        for source in getattr(ctx.rule.files, "srcs", [])
        if source.extension in ("cc", "cpp", "cxx")
    ]
    if not sources:
        return [_Facts(files = depset(transitive = deps))]
    cc_toolchain = find_cpp_toolchain(ctx)
    feature_configuration = cc_common.configure_features(
        ctx = ctx,
        cc_toolchain = cc_toolchain,
        requested_features = ctx.features,
        unsupported_features = ctx.disabled_features + [
            "layering_check",
            "module_maps",
            "parse_headers",
        ],
    )
    flags = compile_flags(ctx, target, cc_toolchain, feature_configuration)
    inputs = depset(
        ctx.rule.files.srcs,
        transitive = [
            target[CcInfo].compilation_context.headers,
            cc_toolchain.all_files,
        ],
    )
    outputs = []
    for source in sources:
        path = source.short_path.replace("../", "")
        stem = "_shared_state/%s/%s" % (ctx.label.name, path)
        output = ctx.actions.declare_file(stem + ".facts.txt")
        said = ctx.actions.declare_file(stem + ".tidy.txt")
        ctx.actions.run(
            outputs = [output, said],
            inputs = inputs,
            tools = [ctx.file._tidy, ctx.file._plugin] + ctx.files._runtime,
            executable = ctx.executable._capture,
            arguments = [ctx.actions.args()
                .add(said)
                .add("0")
                .add(ctx.file._tidy)
                .add("--quiet")
                .add(ctx.file._plugin, format = "--load=%s")
                .add(output, format = _CONFIG)
                .add("--checks=-*,bedrock-shared-state")
                .add(source)
                .add("--")
                .add_all(flags)],
            mnemonic = "SharedStateFacts",
            progress_message = "What %s shares" % source.short_path,
        )
        outputs.append(output)
    return [_Facts(files = depset(outputs, transitive = deps))]

_facts_aspect = aspect(
    implementation = _facts_aspect_impl,
    attr_aspects = ["deps", "implementation_deps", "srcs"],
    attrs = {
        "_capture": attr.label(
            default = "//tools/capture",
            executable = True,
            cfg = "exec",
        ),
        "_plugin": attr.label(
            default = "//tools/tidy_plugin:tidy_plugin.so",
            allow_single_file = True,
            cfg = "exec",
        ),
        "_runtime": attr.label_list(
            default = ["@llvm_release//:clang-tidy"],
            allow_files = True,
            cfg = "exec",
        ),
        "_tidy": attr.label(
            default = "@llvm_release//:bin/clang-tidy",
            allow_single_file = True,
            cfg = "exec",
        ),
    },
    fragments = ["cpp"],
    toolchains = use_cc_toolchain(),
)

def _shared_state_facts_impl(ctx):
    files = ctx.attr.program[_Facts].files
    runfiles = ctx.runfiles(transitive_files = files)
    return [DefaultInfo(files = files, runfiles = runfiles)]

_shared_state_facts = rule(
    implementation = _shared_state_facts_impl,
    attrs = {
        "program": attr.label(
            aspects = [_facts_aspect],
            mandatory = True,
            providers = [CcInfo],
        ),
    },
    doc = "The facts of each C++ file that `program`, a cc_binary, links.",
)

def shared_state_test(name, program, serving, roots, unguarded, **kwargs):
    """Fails for what the requests of a program share and nothing guards.

    README.md says what is found, and what the test assumes.

    Args:
      name: the test's name.
      program: the cc_binary, whose files are all read, also in other modules.
      serving: the function that main calls to serve, qualified.
      roots: the types whose objects the requests share, qualified.
      unguarded: the file of what is not guarded yet, which only shrinks.
      **kwargs: the test's, its size and timeout among them.
    """
    facts = name + "_facts"
    _shared_state_facts(
        name = facts,
        testonly = True,
        program = program,
        tags = ["manual"],
    )
    cc_test(
        name = name,
        args = [
            "$(rootpath %s)" % unguarded,
            "'%s'" % serving,
        ] + ["'%s'" % root for root in roots] + [
            "--",
            "$(rootpaths :%s)" % facts,
        ],
        data = [
            unguarded,
            ":" + facts,
        ],
        deps = [str(Label("//tools/shared_state:shared_state_test_main"))],
        **kwargs
    )
