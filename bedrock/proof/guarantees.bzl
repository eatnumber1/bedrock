# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The proofs of the guarantees of a package's functions (bedrock/guarantee.h).

An aspect follows a library and what it depends on. For each one with a
`Guarantee`, which has //bedrock:guarantee in its `deps`, a program writes the
source that checks them (guarantee_code.h), and the aspect compiles it twice, as
what crux runs and as stand-ins. A library is proved over the stand-ins of those
below it, so no proof is made of more than one library's code and what has no
guarantee.

What such a proof does not say is in bedrock/guarantee.h.
"""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("@rules_cc//cc:find_cc_toolchain.bzl", "find_cpp_toolchain", "use_cc_toolchain")
load("@rules_cc//cc/common:cc_common.bzl", "cc_common")
load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")
load("//bedrock/equivalence:equivalence.bzl", "guarantees_proven_test")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")
load(
    ":bitcode.bzl",
    "NOT_BUILT_NATIVELY",
    "bitcode_transition",
    "link",
    "link_only_needed",
    "objects_of",
    "own_objects",
)
load(":crux.bzl", "crux_module", "crux_run")
load(":log_stubs.bzl", "LOG_STUBS")
load(":proved_test.bzl", "ERRNOS_NOT_INLINED", "EVERY_PROOF_STUBS", "replaced_names_test")
load(":rests_on.bzl", "RestsOnInfo", "label_name")
load(":verdict_test.bzl", "verdict_test")

# The function of guaranteed.h's checks at which crux begins.
_ENTRY = "proof_guarantees"

# What the stubs of these proofs may replace, beside stubs_replaced_names.txt:
# the log, and the code, the errno and the text of a status, for which
# errno_stubs.cc has others that keep the first two.
_MAY_BE_REPLACED = LOG_STUBS + ERRNOS_NOT_INLINED + [
    "_ZN4absl12lts_202608176Status21MakeRepFromStringViewEmNSt3__117basic_str" +
    "ing_viewIcNS2_11char_traitsIcEEEENS2_15source_locationE",
    "_ZN4absl12lts_202608176Status12ToStringSlowEmNS0_18StatusToStringModeE",
    "_ZN7bedrock13ErrnoToStatusEiNSt3__117basic_string_viewIcNS0_11char_trait" +
    "sIcEEEE",
    "_ZN7bedrock14ProducedByDcfsERKN4absl12lts_202608176StatusE",
    "_ZN7bedrock18MarkProducedByDcfsEN4absl12lts_202608176StatusE",
]

_GuaranteesInfo = provider(
    doc = "The guarantees of the functions of a library.",
    fields = {
        "below": "depset of File, the stand-ins of the libraries it needs",
        "libraries": "depset of Label, it and those it needs, if they have any",
        "outputs": "the compilation outputs of `own`, None without any",
        "own": "list of File, the stand-ins of its own functions",
        "proof": "list of File, the bitcode of the checks; empty without any",
        "vacuity": "the same, which is to find that all can be kept",
        "stand_ins": "depset of File, `below` and those of its own functions",
    },
)

def _include(header):
    """The name of a header in an #include, from the root of its repository."""
    path = header.short_path
    return path.split("/", 2)[2] if path.startswith("../") else path

def _compile(target, ctx, source, name, defines):
    cc_toolchain = find_cpp_toolchain(ctx)
    _, outputs = cc_common.compile(
        actions = ctx.actions,
        name = "%s_%s" % (target.label.name, name),
        cc_toolchain = cc_toolchain,
        compilation_contexts = [
            target[CcInfo].compilation_context,
            ctx.attr._guaranteed[CcInfo].compilation_context,
        ],
        feature_configuration = cc_common.configure_features(
            ctx = ctx,
            cc_toolchain = cc_toolchain,
            requested_features = ctx.features,
            unsupported_features = ctx.disabled_features,
        ),
        local_defines = defines,
        srcs = [source],
    )
    return outputs

def _objects(outputs):
    return outputs.pic_objects or outputs.objects

def _guarantees_impl(target, ctx):
    deps = getattr(ctx.rule.attr, "deps", [])
    below = depset(transitive = [
        dep[_GuaranteesInfo].stand_ins
        for dep in deps
        if _GuaranteesInfo in dep
    ])
    libraries = [
        dep[_GuaranteesInfo].libraries
        for dep in deps
        if _GuaranteesInfo in dep
    ]
    if ctx.attr._guarantee.label not in [dep.label for dep in deps]:
        return [_GuaranteesInfo(
            proof = [],
            vacuity = [],
            own = [],
            outputs = None,
            libraries = depset(transitive = libraries),
            below = below,
            stand_ins = below,
        )]
    headers = [
        header
        for header in ctx.rule.files.hdrs
        if header.extension == "h"
    ]

    # A guarantee in one of these is an error of the program.
    others = [
        file
        for file in ctx.rule.files.hdrs + ctx.rule.files.textual_hdrs +
                    ctx.rule.files.srcs
        if file not in headers
    ]
    source = ctx.actions.declare_file(target.label.name + "_guarantees.cc")
    ctx.actions.run(
        executable = ctx.executable._code,
        arguments = ["--output=" + source.path] + [
            "%s=%s" % (_include(header), header.path)
            for header in headers
        ] + ["=" + file.path for file in others],
        inputs = headers + others,
        outputs = [source],
        mnemonic = "GuaranteeCode",
    )
    outputs = _compile(
        target,
        ctx,
        source,
        "stand_ins",
        ["BEDROCK_PROOF", "BEDROCK_STAND_INS"],
    )
    own = _objects(outputs)
    return [_GuaranteesInfo(
        proof = _objects(
            _compile(target, ctx, source, "guarantees", ["BEDROCK_PROOF"]),
        ),
        vacuity = _objects(_compile(
            target,
            ctx,
            source,
            "vacuity",
            ["BEDROCK_PROOF", "VACUITY"],
        )),
        own = own,
        outputs = outputs,
        libraries = depset([target.label], transitive = libraries),
        below = below,
        stand_ins = depset(own, transitive = [below]),
    )]

_guarantees = aspect(
    implementation = _guarantees_impl,
    attr_aspects = ["deps"],
    attrs = {
        "_code": attr.label(
            default = "//bedrock/proof:guarantee_code",
            executable = True,
            cfg = "exec",
        ),
        "_guarantee": attr.label(default = "//bedrock:guarantee"),
        "_guaranteed": attr.label(default = "//bedrock/proof:guaranteed"),
    },
    fragments = ["cpp"],
    toolchains = use_cc_toolchain(),
)

def _bitcode_impl(ctx):
    library = ctx.attr.library[0]
    guarantees = library[_GuaranteesInfo]
    if not guarantees.proof:
        fail("%s: %s has no //bedrock:guarantee in its deps" %
             (ctx.label, library.label))

    # llvm-link refuses two of one name. So no function of the library itself is
    # a stub's, or a guarantee of it would be proved of the stub.
    apart = []
    own = own_objects([library])
    for stub in ctx.attr.stubs + ctx.attr.last:
        apart.append(ctx.actions.declare_file(
            "%s_apart_%s.bc" % (ctx.label.name, stub.label.name),
        ))
        objects = own + own_objects([stub])
        args = ctx.actions.args()
        args.add("-o", apart[-1])
        args.add_all(objects)
        link(ctx, apart[-1], args, objects)
    out = ctx.actions.declare_file(ctx.label.name + ".bc")
    parts = link_only_needed(
        ctx,
        roots = getattr(guarantees, ctx.attr.check) +
                own_objects(ctx.attr.stubs) + guarantees.below.to_list(),
        last = own_objects(ctx.attr.last),
        # The checks call what is in line in the headers of guaranteed.h's deps.
        rest = objects_of(library),
        plants = [],
        out = out,
        after = apart,
    )
    return [
        DefaultInfo(files = depset([out])),
        OutputGroupInfo(**parts),
    ]

_guarantees_bitcode = rule(
    implementation = _bitcode_impl,
    attrs = {
        "asserts": attr.bool(default = True),
        "check": attr.string(values = ["proof", "vacuity"]),
        "flags": attr.string_list(),
        "last": attr.label_list(
            providers = [CcInfo],
            cfg = bitcode_transition,
        ),
        "library": attr.label(
            providers = [CcInfo],
            aspects = [_guarantees],
            cfg = bitcode_transition,
        ),
        "not_inlined": attr.string_list(default = ERRNOS_NOT_INLINED),
        "stubs": attr.label_list(
            providers = [CcInfo],
            cfg = bitcode_transition,
        ),
        "_allowlist_function_transition": attr.label(
            default = (
                "@bazel_tools//tools/allowlists/function_transition_allowlist"
            ),
        ),
        "_llvm_link": attr.label(
            default = str(Label("@llvm_release//:bin/llvm-link")),
            executable = True,
            cfg = "exec",
            allow_single_file = True,
        ),
        "_llvm_link_files": attr.label(
            default = str(Label("@llvm_release//:llvm-link")),
            cfg = "exec",
        ),
    },
)

def _as_text(ctx, bitcode):
    text = ctx.actions.declare_file("%s_%s.ll" % (ctx.label.name, bitcode.basename))
    ctx.actions.run(
        executable = ctx.executable._dis,
        arguments = [bitcode.path, "-o", text.path],
        inputs = [bitcode],
        tools = [ctx.attr._dis_files[DefaultInfo].files],
        outputs = [text],
        mnemonic = "BitcodeText",
    )
    return text

def _list_impl(ctx):
    library = ctx.attr.library[0]
    [stand_ins] = library[_GuaranteesInfo].own
    stand_ins = _as_text(ctx, stand_ins)
    own = [_as_text(ctx, file) for file in own_objects([library])]
    arguments = []
    inputs = own + [stand_ins]
    if ctx.file.module:
        module = _as_text(ctx, ctx.file.module)
        arguments = ["--module=" + module.path, "--entry=" + _ENTRY]
        inputs.append(module)
    out = ctx.actions.declare_file(ctx.label.name + ".txt")
    ctx.actions.run(
        executable = ctx.executable._list,
        arguments = arguments + [
            "--stand_ins=" + stand_ins.path,
            "--output=" + out.path,
        ] + [file.path for file in own],
        inputs = inputs,
        outputs = [out],
        mnemonic = "GuaranteeList",
    )
    return [DefaultInfo(
        files = depset([out]),
        runfiles = ctx.runfiles([out]),
    )]

_guarantee_list = rule(
    implementation = _list_impl,
    attrs = {
        # For bitcode_transition.
        "asserts": attr.bool(default = True),
        "flags": attr.string_list(),
        "library": attr.label(
            providers = [CcInfo],
            aspects = [_guarantees],
            cfg = bitcode_transition,
        ),
        "module": attr.label(allow_single_file = True),
        "not_inlined": attr.string_list(default = ERRNOS_NOT_INLINED),
        "_allowlist_function_transition": attr.label(
            default = (
                "@bazel_tools//tools/allowlists/function_transition_allowlist"
            ),
        ),
        "_dis": attr.label(
            default = str(Label("@llvm_release//:bin/llvm-dis")),
            executable = True,
            cfg = "exec",
            allow_single_file = True,
        ),
        "_dis_files": attr.label(
            default = str(Label("@llvm_release//:llvm-dis")),
            cfg = "exec",
        ),
        "_list": attr.label(
            default = "//bedrock/proof:guarantee_list",
            executable = True,
            cfg = "exec",
        ),
    },
)

def _with_stand_ins_impl(ctx):
    library = ctx.attr.library
    guarantees = library[_GuaranteesInfo]
    if not guarantees.outputs:
        fail("%s: %s has no //bedrock:guarantee in its deps" %
             (ctx.label, library.label))
    cc_toolchain = find_cpp_toolchain(ctx)
    deps = [dep[CcInfo] for dep in [library] + ctx.attr.deps]
    linking, _ = cc_common.create_linking_context_from_compilation_outputs(
        actions = ctx.actions,
        name = ctx.label.name,
        cc_toolchain = cc_toolchain,
        compilation_outputs = guarantees.outputs,
        disallow_dynamic_library = True,
        feature_configuration = cc_common.configure_features(
            ctx = ctx,
            cc_toolchain = cc_toolchain,
            requested_features = ctx.features,
            unsupported_features = ctx.disabled_features,
        ),
        linking_contexts = [dep.linking_context for dep in deps],
    )
    return [CcInfo(linking_context = linking)]

# `library` and the stand-ins of its guarantees, as one to link.
_with_stand_ins = rule(
    implementation = _with_stand_ins_impl,
    attrs = {
        "deps": attr.label_list(
            doc = "What the stand-ins need.",
            providers = [CcInfo],
        ),
        "library": attr.label(providers = [CcInfo], aspects = [_guarantees]),
    },
    fragments = ["cpp"],
    toolchains = use_cc_toolchain(),
)

def _rests_on_impl(ctx):
    own = ctx.attr.library.label
    lines = [
        "{0} is proved by {0}_guarantees_test".format(label_name(label))
        for label in ctx.attr.library[_GuaranteesInfo].libraries.to_list()
        if label != own
    ]
    out = ctx.actions.declare_file(ctx.label.name + ".txt")
    ctx.actions.write(out, "".join([line + "\n" for line in lines]))
    return [DefaultInfo(files = depset([out])), RestsOnInfo(lines = lines)]

_guarantees_rest_on = rule(
    implementation = _rests_on_impl,
    attrs = {
        "library": attr.label(providers = [CcInfo], aspects = [_guarantees]),
    },
)

def _package_label(name):
    return str(Label("//bedrock/proof:" + name))

def guarantees_run(name, library, check):
    """crux's run NAME_crux on the guarantees of `library`, of this package.

    `check` is "proof", or "vacuity": what must find that all can be kept.
    """
    _guarantees_bitcode(
        name = name + "_bc",
        testonly = True,
        check = check,
        last = [_package_label("log_stubs"), _package_label("errno_stubs")],
        library = ":" + library,
        stubs = EVERY_PROOF_STUBS + [_package_label("duration_text_stub")],
        tags = ["manual"],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    crux_module(
        name + "_module",
        ":" + name + "_bc",
        extract = False,
        unused_stand_ins = True,
    )
    crux_run(
        name + "_crux",
        ":" + name + "_module",
        strategy = "always-merge",
        entry = _ENTRY,
    )

def _list_test(name, library, unproved, may_use, module = None):
    """NAME_list_test of `library`, without `module` of its functions alone."""
    _guarantee_list(
        name = name + "_list",
        testonly = True,
        library = ":" + library,
        module = module,
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    cc_test(
        name = name + "_list_test",
        size = "small",
        timeout = "short",
        data = [":" + name + "_list"],
        deps = [_package_label("guarantee_list_test_lib")],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        args = [
            "'--globals=" +
            " ".join(may_use.pop(library, {}).keys()) + "'",
            "--list=$(rootpath :%s_list)" % name,
            "'--no_guarantee=" +
            " ".join(unproved.pop(library, {}).keys()) + "'",
        ],
    )

def guarantees_here(
        replaced = {},
        no_guarantee = {},
        globals = {},
        proved_apart = {}):
    """Makes LIBRARY_guarantees_test, a proof, of each library with a guarantee.

    LIBRARY_guarantees_sometimes_test is green only if all of its functions can
    come back with what they say, so that the proof is not of nothing.

    LIBRARY_guarantees_replaced_names_test compares what of the real code the
    stubs replace with stubs_replaced_names.txt, and with the list of symbols
    that `replaced` has for LIBRARY. Look at each: a function that decides by
    what such a one gives is proved of the stub's answer.

    LIBRARY_guarantees_list_test compares the functions of LIBRARY that have no
    guarantee, and so no proof, with those that `no_guarantee` has for it, each
    with the reason: {LIBRARY: {SYMBOL: REASON}}. A function in line in a
    header, a template, a weak one, and one that only its own file sees (static,
    or in an unnamed namespace) are not among them. The same test compares the
    variables that a proved function may read or change with those of `globals`,
    of the same form: a variable has its first value in the proof, and no
    caller's proof sees a change of it. Not those of a function that a stub
    replaces.

    crux proves no guarantee that says what a function needs or changes. A
    LIBRARY with such a one is in `proved_apart`, with the labels of the
    guarantee_proofs of all that it has (bedrock/equivalence/equivalence.bzl).
    LIBRARY_guarantees_test then passes if they are proven of the functions and
    the guarantees that LIBRARY has, and a call of each can come back. Its
    report has a line `left:` for what they leave to prove. Of it there is
    LIBRARY_guarantees_list_test too, but for the variables: a function that
    changes one does not keep the guarantee, and it may have any value.

    LIBRARY_guarantees_rests_on.txt has a line for each library of whose
    guarantees the proof has the stand-ins, with the test that proves them.

    Put it after the libraries in a BUILD file: it reads the targets so far.
    """
    guarantee = Label("//bedrock:guarantee")
    left = dict(replaced)
    unproved = dict(no_guarantee)
    may_use = dict(globals)
    apart = dict(proved_apart)
    for library, reasons in no_guarantee.items() + globals.items():
        for symbol, reason in reasons.items():
            if not reason:
                fail("%s: no reason for %s; fix: write it" % (library, symbol))
    for library in native.existing_rules().values():
        if library["kind"] in ["cc_binary", "cc_test"]:
            continue
        deps = library.get("deps") or []
        if type(deps) == "select":
            if ":guarantee\"" in str(deps):
                fail(("%s: :guarantee in deps with a select, which no macro " +
                      "can read; fix: put the select in a library below it") %
                     library["name"])
            continue
        deps = [native.package_relative_label(dep) for dep in deps]
        if guarantee not in deps:
            continue
        if library["kind"] != "cc_library":
            fail("%s: a %s with :guarantee in its deps, whose guarantees are " %
                 (library["name"], library["kind"]) +
                 "not proved; fix: put them in a cc_library")
        name = library["name"] + "_guarantees"
        _guarantees_rest_on(
            name = name + "_rests_on",
            testonly = True,
            library = ":" + library["name"],
        )
        if library["name"] in apart:
            _with_stand_ins(
                name = name + "_linked",
                testonly = True,
                library = ":" + library["name"],
                tags = NOT_BUILT_NATIVELY,
                target_compatible_with = HOST_ONLY_COMPATIBLE,
                deps = [
                    _package_label("guaranteed"),
                    _package_label("proved_test_stubs"),
                ],
            )
            guarantees_proven_test(
                name + "_test",
                ":" + name + "_linked",
                apart.pop(library["name"]),
                # As below.
                visibility = ["//visibility:public"],
            )
            _list_test(name, library["name"], unproved, may_use)
            continue
        guarantees_run(name, library["name"], "proof")
        verdict_test(
            name + "_test",
            name,
            ["merged"],
            # The proof of any caller rests on it (rests_on.bzl).
            visibility = ["//visibility:public"],
        )
        guarantees_run(name + "_sometimes", library["name"], "vacuity")
        verdict_test(
            name + "_sometimes_test",
            name + "_sometimes",
            ["found", "'sometimes all_kept'"],
        )
        replaced_names_test(
            name,
            left.pop(library["name"], []),
            _MAY_BE_REPLACED,
        )
        _list_test(
            name,
            library["name"],
            unproved,
            may_use,
            ":" + name + "_module",
        )
    for names in [left, unproved, may_use, apart]:
        if names:
            fail("no library with a guarantee above: %s; fix: take it out" %
                 ", ".join(names.keys()))
