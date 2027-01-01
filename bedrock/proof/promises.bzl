# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The proofs of what the functions of a package promise (bedrock/promise.h).

An aspect follows a library and what it depends on. For each one with a
`Promise`, which has //bedrock:promise in its `deps`, a program writes the
source that checks them (promise_code.h), and the aspect compiles it twice, as
what crux runs and as stand-ins. A library is proved over the stand-ins of those
below it, so no proof is made of more than one library's code and what has no
promise.

What such a proof does not say is in bedrock/promise.h.
"""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("@rules_cc//cc:find_cc_toolchain.bzl", "find_cpp_toolchain", "use_cc_toolchain")
load("@rules_cc//cc/common:cc_common.bzl", "cc_common")
load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")
load("//bedrock/equivalence:equivalence.bzl", "promises_proven_test")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")
load(":bitcode.bzl", "bitcode_transition", "link", "link_only_needed", "objects_of", "own_objects")
load(":crux.bzl", "crux_module", "crux_run")
load(":log_stubs.bzl", "LOG_STUBS")
load(":proved_test.bzl", "ERRNOS_NOT_INLINED", "EVERY_PROOF_STUBS", "replaced_names_test")
load(":verdict_test.bzl", "verdict_test")

# The function of promised.h's checks at which crux begins.
_ENTRY = "proof_promises"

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

_PromisesInfo = provider(
    doc = "What the functions of a library promise.",
    fields = {
        "below": "depset of File, the stand-ins of the libraries it needs",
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
            ctx.attr._promised[CcInfo].compilation_context,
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
    return outputs.pic_objects or outputs.objects

def _promises_impl(target, ctx):
    deps = getattr(ctx.rule.attr, "deps", [])
    below = depset(transitive = [
        dep[_PromisesInfo].stand_ins
        for dep in deps
        if _PromisesInfo in dep
    ])
    if ctx.attr._promise.label not in [dep.label for dep in deps]:
        return [_PromisesInfo(proof = [], vacuity = [], own = [], below = below, stand_ins = below)]
    headers = [
        header
        for header in ctx.rule.files.hdrs
        if header.extension == "h"
    ]

    # A promise in one of these is an error of the program.
    others = [
        file
        for file in ctx.rule.files.hdrs + ctx.rule.files.textual_hdrs +
                    ctx.rule.files.srcs
        if file not in headers
    ]
    source = ctx.actions.declare_file(target.label.name + "_promises.cc")
    ctx.actions.run(
        executable = ctx.executable._code,
        arguments = ["--output=" + source.path] + [
            "%s=%s" % (_include(header), header.path)
            for header in headers
        ] + ["=" + file.path for file in others],
        inputs = headers + others,
        outputs = [source],
        mnemonic = "PromiseCode",
    )
    own = _compile(
        target,
        ctx,
        source,
        "stand_ins",
        ["BEDROCK_PROOF", "BEDROCK_STAND_INS"],
    )
    return [_PromisesInfo(
        proof = _compile(target, ctx, source, "promises", ["BEDROCK_PROOF"]),
        vacuity = _compile(
            target,
            ctx,
            source,
            "vacuity",
            ["BEDROCK_PROOF", "VACUITY"],
        ),
        own = own,
        below = below,
        stand_ins = depset(own, transitive = [below]),
    )]

_promises = aspect(
    implementation = _promises_impl,
    attr_aspects = ["deps"],
    attrs = {
        "_code": attr.label(
            default = "//bedrock/proof:promise_code",
            executable = True,
            cfg = "exec",
        ),
        "_promise": attr.label(default = "//bedrock:promise"),
        "_promised": attr.label(default = "//bedrock/proof:promised"),
    },
    fragments = ["cpp"],
    toolchains = use_cc_toolchain(),
)

def _bitcode_impl(ctx):
    library = ctx.attr.library[0]
    promises = library[_PromisesInfo]
    if not promises.proof:
        fail("%s: %s has no //bedrock:promise in its deps" %
             (ctx.label, library.label))

    # llvm-link refuses two of one name. So no function of the library itself is
    # a stub's, or a promise of it would be proved of the stub.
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
        roots = getattr(promises, ctx.attr.check) + own_objects(ctx.attr.stubs) +
                promises.below.to_list(),
        last = own_objects(ctx.attr.last),
        # The checks call what is in line in the headers of promised.h's deps.
        rest = objects_of(library),
        plants = [],
        out = out,
        after = apart,
    )
    return [
        DefaultInfo(files = depset([out])),
        OutputGroupInfo(**parts),
    ]

_promises_bitcode = rule(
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
            aspects = [_promises],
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
    [stand_ins] = library[_PromisesInfo].own
    stand_ins = _as_text(ctx, stand_ins)
    module = _as_text(ctx, ctx.file.module)
    own = [_as_text(ctx, file) for file in own_objects([library])]
    out = ctx.actions.declare_file(ctx.label.name + ".txt")
    ctx.actions.run(
        executable = ctx.executable._list,
        arguments = [
            "--stand_ins=" + stand_ins.path,
            "--module=" + module.path,
            "--entry=" + _ENTRY,
            "--output=" + out.path,
        ] + [file.path for file in own],
        inputs = own + [stand_ins, module],
        outputs = [out],
        mnemonic = "PromiseList",
    )
    return [DefaultInfo(
        files = depset([out]),
        runfiles = ctx.runfiles([out]),
    )]

_LIST_ATTRS = {
    # For bitcode_transition.
    "asserts": attr.bool(default = True),
    "flags": attr.string_list(),
    "library": attr.label(
        providers = [CcInfo],
        aspects = [_promises],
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
        default = "//bedrock/proof:promise_list",
        executable = True,
        cfg = "exec",
    ),
}

_promise_list = rule(
    implementation = _list_impl,
    attrs = _LIST_ATTRS,
)

def _stand_ins_impl(ctx):
    library = ctx.attr.library[0]
    [stand_ins] = library[_PromisesInfo].own
    return [DefaultInfo(files = depset([_as_text(ctx, stand_ins)]))]

# The text of the stand-ins of what `library` promises.
_stand_ins_text = rule(
    implementation = _stand_ins_impl,
    attrs = {
        name: attribute
        for name, attribute in _LIST_ATTRS.items()
        if name not in ["module", "_list"]
    },
)

def _package_label(name):
    return str(Label("//bedrock/proof:" + name))

def promises_run(name, library, check):
    """crux's run NAME_crux on the promises of `library`, of this package.

    `check` is "proof", or "vacuity": what must find that all can be kept.
    """
    _promises_bitcode(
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

def promises_here(
        replaced = {},
        no_promise = {},
        globals = {},
        proved_apart = {}):
    """The proof LIBRARY_promises_test of each cc_library above with a promise.

    LIBRARY_promises_sometimes_test is green only if all of its functions can
    come back with what they promise, so that the proof is not of nothing.

    LIBRARY_promises_replaced_names_test compares what of the real code the
    stubs replace with stubs_replaced_names.txt, and with the list of symbols
    that `replaced` has for LIBRARY. Look at each: a function that decides by
    what such a one gives is proved of the stub's answer.

    LIBRARY_promises_list_test compares the functions of LIBRARY that have no
    promise, and so no proof, with those that `no_promise` has for it, each with
    the reason: {LIBRARY: {SYMBOL: REASON}}. A function in line in a header, a
    template, a weak one, and one that only its own file sees (static, or in an
    unnamed namespace) are not among them. The same test compares the variables
    that a proved function may read or change with those of `globals`, of the
    same form: a variable has its first value in the proof, and no caller's
    proof sees a change of it. Not those of a function that a stub replaces.

    crux proves no promise that says what a function needs or changes. A LIBRARY
    with such a one is in `proved_apart`, with the labels of the promise_proofs
    of all that it promises (bedrock/equivalence/equivalence.bzl). Of it there
    is only LIBRARY_promises_test, which passes if they are proven. What a proof
    there takes for granted is in its report.

    Put it after the libraries in a BUILD file: it reads the targets so far.
    """
    promise = Label("//bedrock:promise")
    left = dict(replaced)
    unproved = dict(no_promise)
    may_use = dict(globals)
    apart = dict(proved_apart)
    for library, reasons in no_promise.items() + globals.items():
        for symbol, reason in reasons.items():
            if not reason:
                fail("%s: no reason for %s; fix: write it" % (library, symbol))
    for library in native.existing_rules().values():
        if library["kind"] in ["cc_binary", "cc_test"]:
            continue
        deps = library.get("deps") or []
        if type(deps) == "select":
            if ":promise\"" in str(deps):
                fail(("%s: :promise in deps with a select, which no macro " +
                      "can read; fix: put the select in a library below it") %
                     library["name"])
            continue
        deps = [native.package_relative_label(dep) for dep in deps]
        if promise not in deps:
            continue
        if library["kind"] != "cc_library":
            fail("%s: a %s with :promise in its deps, whose promises are not " %
                 (library["name"], library["kind"]) +
                 "proved; fix: put them in a cc_library")
        name = library["name"] + "_promises"
        if library["name"] in apart:
            _stand_ins_text(
                name = name + "_stand_ins",
                testonly = True,
                library = ":" + library["name"],
                target_compatible_with = HOST_ONLY_COMPATIBLE,
            )
            promises_proven_test(
                name + "_test",
                ":" + name + "_stand_ins",
                apart.pop(library["name"]),
                # As below.
                visibility = ["//visibility:public"],
            )
            continue
        promises_run(name, library["name"], "proof")
        verdict_test(
            name + "_test",
            name,
            ["merged"],
            # The proof of any caller rests on it (rests_on.bzl).
            visibility = ["//visibility:public"],
        )
        promises_run(name + "_sometimes", library["name"], "vacuity")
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
        _promise_list(
            name = name + "_list",
            testonly = True,
            library = ":" + library["name"],
            module = ":" + name + "_module",
            target_compatible_with = HOST_ONLY_COMPATIBLE,
        )
        cc_test(
            name = name + "_list_test",
            size = "small",
            timeout = "short",
            data = [":" + name + "_list"],
            deps = [_package_label("promise_list_test_lib")],
            target_compatible_with = HOST_ONLY_COMPATIBLE,
            args = [
                "'--globals=" +
                " ".join(may_use.pop(library["name"], {}).keys()) + "'",
                "--list=$(rootpath :%s_list)" % name,
                "'--no_promise=" +
                " ".join(unproved.pop(library["name"], {}).keys()) + "'",
            ],
        )
    for names in [left, unproved, may_use, apart]:
        if names:
            fail("no library with a promise above: %s; fix: take it out" %
                 ", ".join(names.keys()))
