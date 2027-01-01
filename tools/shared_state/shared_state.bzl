# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A test that what the requests of a program share is guarded, or listed."""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("@rules_cc//cc:find_cc_toolchain.bzl", "find_cpp_toolchain", "use_cc_toolchain")
load("@rules_cc//cc/common:cc_common.bzl", "cc_common")
load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")
load("//tools:style_checks.bzl", "compile_flags")

_Facts = provider(
    "What tools/tidy_plugin's bedrock-shared-state says of C++ files.",
    fields = {
        "files": "A depset of the facts of a target and of its deps.",
        "linked": "The object files and libraries that the target's own link " +
                  "takes, but for the toolchain's.",
        "objects": "A depset of the objects of the same targets: a struct of " +
                   "the name (_object) and whether its source is C++.",
    },
)

_CPP = ("C", "c++", "cc", "cpp", "cxx")
_NOT_CPP = ("S", "asm", "c", "s")
_LINKED = ("a", "lo", "o", "so")

_CONFIG = (
    "--config={CheckOptions: {bedrock-shared-state.Output: '%s'}}"
)

def _is_known(label):
    """Whether the types of the library are known by their names."""
    return label.repo_name.startswith("abseil-cpp")

def _object(label, file):
    """What an object file of `label` and the source of it have in common."""
    name = file.basename.removesuffix("." + file.extension)
    return "%s %s" % (label, name.removesuffix(".pic"))

def _linked_files(target, cc_toolchain):
    """What the link of `target` takes, if it has one."""
    links = [each for each in target.actions if each.mnemonic == "CppLink"]
    if not links:
        return []
    toolchain = {file: None for file in cc_toolchain.all_files.to_list()}
    return [
        file
        for link in links
        for file in link.inputs.to_list()
        if file not in toolchain and
           (file.extension in _LINKED or ".so." in file.basename or
            file.is_directory)
    ]

def _facts_aspect_impl(target, ctx):
    below = [
        dep[_Facts]
        for attribute in ("deps", "implementation_deps", "srcs")
        for dep in getattr(ctx.rule.attr, attribute, [])
        if _Facts in dep
    ]
    cc_toolchain = find_cpp_toolchain(ctx)
    code = [] if _is_known(target.label) or CcInfo not in target else [
        source
        for source in getattr(ctx.rule.files, "srcs", [])
        if source.extension in _CPP + _NOT_CPP
    ]
    linked = _linked_files(target, cc_toolchain)
    objects = depset(
        [
            struct(
                name = _object(target.label, each),
                cpp = each.extension in _CPP,
            )
            for each in code
        ],
        transitive = [each.objects for each in below],
    )
    deps = [each.files for each in below]
    sources = [each for each in code if each.extension in _CPP]
    if not sources:
        return [_Facts(
            files = depset(transitive = deps),
            linked = linked,
            objects = objects,
        )]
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
    return [_Facts(
        files = depset(outputs, transitive = deps),
        linked = linked,
        objects = objects,
    )]

facts_aspect = aspect(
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

def refused_parts(program, not_read):
    """What is wrong with what `program` links: each object needs its facts.

    The link action has them all, by whatever attribute they came.

    Args:
      program: the target, which facts_aspect has seen.
      not_read: the canonical labels of what has no C++ source.

    Returns:
      A list of sentences, empty if nothing is wrong.
    """
    facts = program[_Facts]
    if not facts.linked:
        return ["%s links nothing; fix: name a cc_binary" % program.label]
    is_cpp = {}
    for each in facts.objects.to_list():
        # Two sources in two directories can have objects of one name.
        is_cpp[each.name] = each.cpp and is_cpp.get(each.name, True)
    parts = {}
    for file in facts.linked:
        if _is_known(file.owner):
            continue
        has_facts = is_cpp.get(_object(file.owner, file))
        if has_facts:
            continue
        label = str(file.owner)
        no_cpp = file.is_source or has_facts == False
        parts[label] = no_cpp and parts.get(label, True)
    refused = []
    for label, no_cpp in sorted(parts.items()):
        if not no_cpp:
            refused.append(("%s, and nothing says what it shares; fix: name " +
                            "it in `deps` of what uses it, with its C++ in " +
                            "`srcs`") % label)
        elif label not in not_read:
            refused.append(("%s, which is not C++ source alone; fix: name it " +
                            "in not_read, if it may be passed over") % label)
    for label in sorted(not_read):
        if not parts.get(label):
            refused.append(("no %s, which not_read has, without C++ source; " +
                            "fix: take it out") % label)
    name = str(program.label).removeprefix("@@")
    return ["%s links %s" % (name, each) for each in refused]

def _shared_state_facts_impl(ctx):
    refused = refused_parts(ctx.attr.program, ctx.attr.not_read)
    if refused:
        fail("\n".join(refused))
    files = ctx.attr.program[_Facts].files
    runfiles = ctx.runfiles(transitive_files = files)
    return [DefaultInfo(files = files, runfiles = runfiles)]

_shared_state_facts = rule(
    implementation = _shared_state_facts_impl,
    attrs = {
        "not_read": attr.string_list(
            doc = "The canonical labels of what has no C++ source.",
        ),
        "program": attr.label(
            aspects = [facts_aspect],
            mandatory = True,
            providers = [CcInfo],
        ),
    },
    doc = "The facts of each C++ file that `program`, a cc_binary, links.",
)

def _word(text):
    """`text` as one argument of a test, whose shell and variables leave it."""
    return "'%s'" % text.replace("'", "'\\''").replace("$", "$$")

def shared_state_test(
        name,
        program,
        serving,
        roots,
        unguarded,
        not_read = [],
        locks = {},
        **kwargs):
    """Fails for what the requests of a program share and nothing guards.

    README.md says what is found, and what the test assumes.

    Args:
      name: the test's name.
      program: the cc_binary, whose files are all read, also in other modules.
      serving: the function that main calls to serve, qualified.
      roots: the types whose objects the requests share, qualified.
      unguarded: the file of what is not guarded yet, which only shrinks.
      not_read: the labels of what the program links and has no C++ source: a
        library of C or assembly, or one without source. Anything else that is
        linked and not read fails the build.
      locks: the project's own types of locks, qualified, each with the reason
        why it is one. Those of std:: and absl:: are known.
      **kwargs: the test's, its size and timeout among them.
    """
    facts = name + "_facts"
    _shared_state_facts(
        name = facts,
        testonly = True,
        not_read = [
            str(native.package_relative_label(label))
            for label in not_read
        ],
        program = program,
        tags = ["manual"],
    )
    cc_test(
        name = name,
        args = [
            "$(rootpath %s)" % unguarded,
            "'%s'" % serving,
        ] + ["'%s'" % root for root in roots] + [
            _word("--lock=%s|%s" % lock)
            for lock in locks.items()
        ] + [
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
