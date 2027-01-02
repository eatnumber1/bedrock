# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The proof of a PROVED_TEST or a PROOF (proved_test.h), for any package.

A *_test.cc has the body, with its ordinary tests. A cc_test over
:proved_test_native runs it as gtest does, and `proof` here builds the same
file a second time, as bitcode, and has crux-llvm run the body for every value.
"""

load("@bazel_skylib//lib:shell.bzl", "shell")
load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")
load("@rules_cc//cc/common:cc_common.bzl", "cc_common")
load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")
load("//tools:run_program.bzl", "run_program")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")
load(":bitcode.bzl", "NOT_BUILT_NATIVELY", "bitcode", "replaced_names")
load(":crux.bzl", "crux_module", "crux_run")
load(":crux_proven.bzl", "crux_proof")
load(":rests_on.bzl", "rests_on")
load(":verdict_test.bzl", "plant_source", "verdict_test")

# What :errno_stubs replaces, besides what the stubs of every proof do. The
# names have Abseil's version: they change with the abseil-cpp of MODULE.bazel,
# and in a module that resolves to another one a proof with `errnos` is red.
_ERRNO_REPLACED = [
    "_ZN4absl12lts_202608176Status12ToStringSlowEmNS0_18StatusToStringModeE",
    "_ZN4absl12lts_202608176Status21MakeRepFromStringViewEmNSt3__117basic_" +
    "string_viewIcNS2_11char_traitsIcEEEENS2_15source_locationE",
    "_ZN7bedrock13ErrnoToStatusEiNSt3__117basic_string_viewIcNS0_" +
    "11char_traitsIcEEEE",
    "_ZN7bedrock14ProducedByDcfsERKN4absl12lts_202608176StatusE",
    "_ZN7bedrock18GetErrnoFromStatusERKN4absl12lts_202608176StatusE",
    "_ZN7bedrock18MarkProducedByDcfsEN4absl12lts_202608176StatusE",
    "_ZNK4absl12lts_202608176Status8raw_codeEv",
]

# Those in line in a header, or that their own file calls. The code that a proof
# links need not have each.
ERRNOS_NOT_INLINED = [
    "_ZN4absl12lts_202608176Status12ErasePayloadENSt3__117basic_string_viewIcNS2_11char_traitsIcEEEE",
    "_ZN4absl12lts_20260817eqERKNS0_6StatusES3_",
    "_ZN7bedrock18GetErrnoFromStatusERKN4absl12lts_202608176StatusE",
    "_ZNK4absl12lts_202608176Status10GetPayloadENSt3__117basic_string_viewIcNS2_11char_traitsIcEEEE",
    "_ZNK4absl12lts_202608176Status14ForEachPayloadENS0_11FunctionRefIFvNSt3__117basic_string_viewIcNS3_11char_traitsIcEEEERKNS0_4CordEEEE",
    "_ZNK4absl12lts_202608176Status18GetSourceLocationsEv",
    "_ZNK4absl12lts_202608176Status7messageEv",
    "_ZNK4absl12lts_202608176Status8raw_codeEv",
]

_DefinesInfo = provider(
    doc = "The defines that a library is compiled with and does not hand on.",
    fields = {"local_defines": "list of string"},
)

def _own_defines_aspect_impl(_, ctx):
    for copt in getattr(ctx.rule.attr, "copts", []):
        if copt.startswith(("-D", "-U")):
            fail(("%s: a mistake planted in it would be compiled without its " +
                  "copt %s; fix: put it in local_defines") % (ctx.label, copt))
    return [_DefinesInfo(
        local_defines = getattr(ctx.rule.attr, "local_defines", []),
    )]

_own_defines_aspect = aspect(implementation = _own_defines_aspect_impl)

def _own_defines_impl(ctx):
    return [CcInfo(
        compilation_context = cc_common.create_compilation_context(
            defines = depset(ctx.attr.library[_DefinesInfo].local_defines),
        ),
    )]

# The local_defines of `library`, for a copy of one of its sources.
_own_defines = rule(
    implementation = _own_defines_impl,
    attrs = {
        "library": attr.label(
            aspects = [_own_defines_aspect],
            providers = [CcInfo],
        ),
    },
)

def _label(name):
    return str(Label("//bedrock/proof:" + name))

def planted(name, check, src, old, new, library = None):
    """A mistake that the proof has to find.

    `old` is replaced by `new` in the file `src`, and then the check of that
    text has to fail: `check` is as crux names it, "a == b" for EXPECT_EQ(a, b),
    "a" for EXPECT_TRUE(a) and "!a" for EXPECT_FALSE(a). An `old` that is not in
    the file or no longer matches fails the planted source build.

    `library` is the cc_library of a .cc. What the test includes has none, such
    as a header: the test must include it by the path that is `src` in its
    package, and before any other header that includes it, or the planted source
    does not build. Nor has the test itself, for code that is in it.
    """
    if library and not src.endswith(".cc"):
        fail("%s: only a .cc has a library" % name)
    return struct(
        name = name,
        check = check,
        src = src,
        old = old,
        new = new,
        library = library,
    )

def entry_of(test):
    """The symbol of the body of `test`, "Suite.Name", for crux_run's `entry`."""
    return "proof_" + test.replace(".", "_")

def body_checks(name, test, lib, sometimes, visibility = None):
    """What makes sure that a body is proved whole; `proof` has it.

    For a macro of a project's own that runs crux on the body of `test`. `lib` is
    the cc_library of the file as the proof's build has it, with the
    local_defines BEDROCK_PROOF and VACUITY, and `sometimes` the texts that the
    macro has crux look for. NAME_named, which `visibility` is for, is what the
    file's cc_test depends on, and NAME_sometimes_listed_test compares `sometimes` with the body.
    """
    cc_library(
        name = name + "_named",
        linkopts = ["-Wl,--defsym=no_proof_names_%s=0" % test.replace(".", "_")],
        visibility = visibility,
    )
    run = name + "_sometimes_listed"
    bitcode(
        name = run + "_bc",
        dep = lib,
        only_needed = True,
        flags = ["-O0"],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    native.filegroup(
        name = run + "_roots",
        srcs = [":" + run + "_bc"],
        output_group = "roots",
    )
    dis = str(Label("@llvm_release//:bin/llvm-dis"))
    run_program(
        name = run + "_text",
        srcs = [":" + run + "_roots"],
        outs = [run + ".ll"],
        arguments = [
            "-o",
            "$(execpath :%s.ll)" % run,
            "$(execpath :%s_roots)" % run,
        ],
        program = dis,
        tools = [str(Label("@llvm_release//:llvm-dis"))],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    cc_test(
        name = run + "_test",
        size = "small",
        timeout = "short",
        data = [":" + run + ".ll"],
        deps = [_label("sometimes_listed_test_lib")],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        args = [
            "--body=" + entry_of(test),
            shell.quote("--listed=" + "\n".join(sometimes)),
            "--module=$(rootpath :%s.ll)" % run,
        ],
    )

# What each proof has in place of real code, whatever it asks for.
EVERY_PROOF_STUBS = [
    _label("stubs"),
    _label("heap_stubs"),
    _label("proved_test_stubs"),
]

def replaced_names_test(name, beside, maybe):
    """The stubs of the bitcode NAME_bc replace what is written down alone.

    That is what the stubs of every proof may replace, `beside`, which they have
    to, and `maybe`.
    """
    replaced_names(name + "_replaced", ":" + name + "_bc")
    stubs_list = _label("stubs_replaced_names.txt")
    cc_test(
        name = name + "_replaced_names_test",
        size = "small",
        timeout = "short",
        data = [":" + name + "_replaced.txt", stubs_list],
        deps = [_label("replaced_names_test_lib")],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        args = [
            "'--beside=" + " ".join(beside) + "'",
            "'--maybe=" + " ".join(maybe) + "'",
            "--replaced=$(rootpath :%s_replaced.txt)" % name,
            "--stubs=$(rootpath %s)" % stubs_list,
        ],
    )

def _run(
        name,
        source,
        defines,
        deps,
        stubs,
        plants,
        keep,
        entry,
        options):
    cc_library(
        name = name + "_lib",
        srcs = [source],
        local_defines = ["BEDROCK_PROOF"] + defines,
        deps = [_label("proved_test")] + deps,
        tags = NOT_BUILT_NATIVELY,
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    bitcode(
        name = name + "_bc",
        dep = ":" + name + "_lib",
        overrides = EVERY_PROOF_STUBS + stubs,
        only_needed = True,
        plants = plants,
        last = options.last,
        not_inlined = options.not_inlined,
        asserts = options.asserts,
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    crux_module(
        name + "_module",
        ":" + name + "_bc",
        extract = False,
        rewrite = options.rewrite,
    )
    crux_run(
        name + "_crux",
        ":" + name + "_module",
        keep = keep,
        strategy = options.strategy,
        entry = entry,
    )

def _include(src):
    label = native.package_relative_label(src)
    return '#include "%s"' % "/".join([p for p in [label.package, label.name] if p])

def planted_copy(name, plant, source):
    """The code of the test `source` with a mistake (`planted`) in it.

    Its targets have names that begin with `name`. Returns the test to build in
    place of `source`, what it needs besides the deps of `source`, and what is
    linked last, in place of what the library has.
    """
    plant_source(
        name = name + "_plant",
        src = plant.src,
        substitutions = {plant.old: plant.new},
    )
    if plant.src == source:
        return struct(source = ":" + name + "_plant", deps = [], last = [])
    if plant.library:
        _own_defines(name = name + "_defines", library = plant.library)
    cc_library(
        name = name + "_plant_lib",
        srcs = [":" + name + "_plant"] if plant.library else [],
        textual_hdrs = [] if plant.library else [":" + name + "_plant"],
        deps = [plant.library, ":" + name + "_defines"] if plant.library else [],
        # The file that it is a copy of is checked in its own library, whose
        # deps are not known here.
        features = ["-layering_check"],
        tags = NOT_BUILT_NATIVELY,
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    lib = [":" + name + "_plant_lib"]
    if plant.library:
        return struct(source = source, deps = [], last = lib)

    # The test, including the planted header for the real one.
    plant_source(
        name = name + "_test",
        src = source,
        substitutions = {
            _include(plant.src): _include(":" + name + "_plant.cc"),
        },
    )
    return struct(source = ":" + name + "_test", deps = lib, last = [])

def proof(
        name,
        source,
        test,
        sometimes,
        plants,
        deps,
        stubs = [],
        replaced = [],
        last = [],
        not_inlined = [],
        rewrite = [],
        asserts = True,
        strategy = "always-merge",
        errnos = False,
        stand_ins = [],
        proves = None,
        over = None):
    """The body of `test`, "Suite.Name" in the file `source`, for every value.

    Tests: `NAME_proof_test`; `NAME_sometimes_I_test`, green only if some value
    makes the I-th of `sometimes`, the texts of the body's SOMETIMES, true;
    `NAME_plant_X_canary_test`, green only if crux finds the mistake X of
    `plants` (`planted`), so that a check that cannot fail is seen;
    `NAME_sometimes_listed_test`: `sometimes` has every SOMETIMES that the body
    can call; and `NAME_replaced_names_test`: the stubs replace what is written
    down, and nothing else.

    The cc_test of the file depends on `NAME_named` of each `proof` of it, or
    does not link (proved_test.h).

    `deps` are the test's. A function that the kernel or a library answers, or
    that crux cannot run, needs a stand-in: `stubs` are libraries that define
    such functions again, and are linked over `deps`, and `replaced` are the
    symbols they define. `last` are those that replace a function of the stubs
    of every proof (stubs_replaced_names.txt). `not_inlined` are those of
    `replaced` that their own file calls (bitcode.bzl). `rewrite` is
    crux_module's. Without `asserts` the code is a release's, with NDEBUG.
    `strategy` is crux_run's: "split-dfs" for coroutines, whose next step is
    what a pointer to a function says, which must be one function on each path.

    With `errnos` the errno in a status of //bedrock:status is kept as crux can
    follow it (proof_only/errno_stubs.cc says what a proof may then ask: what it
    may not is red). The `deps` must reach //bedrock:status. Without, a proof
    that makes such a status is red, or knows it as an error alone.

    `stand_ins` (`stand_in`) are stubs of functions of ours, each with the proof
    of what it answers, or the reason to trust it. `NAME_rests_on.txt` lists
    them, and the `stubs` and `last`, which nothing here proves.

    `proves` is what the proof shows, for others that rest on it: `NAME_proves`
    is then one of the `runs` of a crux_proven. `over` is what it takes for
    granted itself, such as a model.
    """
    if bool(proves) != bool(over):
        fail("%s: `proves` and `over` need each other" % name)
    if not sometimes:
        fail("%s: no `sometimes`: nothing says that a check is reached" % name)
    if not plants:
        fail("%s: no `plants`: nothing says that a check can fail" % name)
    for function in not_inlined:
        # clang ignores a misspelt one; replaced_names_test checks `replaced`.
        if function not in replaced:
            fail("%s: %s is in not_inlined, not in replaced" % (name, function))
    if errnos:
        last = last + [_label("errno_stubs")]
        replaced = replaced + _ERRNO_REPLACED
        not_inlined = not_inlined + ERRNOS_NOT_INLINED
    rests_on(
        name = name + "_rests_on",
        stand_ins = stand_ins,
        stubs = EVERY_PROOF_STUBS + stubs + last,
    )
    stubs = stubs + [one.library for one in stand_ins]
    entry = entry_of(test)
    options = struct(
        last = last,
        not_inlined = not_inlined,
        rewrite = rewrite,
        asserts = asserts,
        strategy = strategy,
    )

    _run(name, source, [], deps, stubs, [], None, entry, options)
    mode = "merged" if strategy == "always-merge" else "valid"
    verdict_test(name + "_proof_test", name, [mode])
    if proves:
        crux_proof(
            name = name + "_proves",
            testonly = True,
            canaries = {
                ":%s_sometimes_crux" % name: "\n".join(
                    ["sometimes " + condition for condition in sometimes],
                ),
            } | {
                ":%s_plant_%s_crux" % (name, plant.name): plant.check
                for plant in plants
            },
            mode = mode,
            over = over,
            proves = proves,
            run = ":" + name + "_crux",
            target_compatible_with = HOST_ONLY_COMPATIBLE,
        )

    replaced_names_test(name, replaced, ERRNOS_NOT_INLINED if errnos else [])

    vacuity = name + "_sometimes"
    _run(vacuity, source, ["VACUITY"], deps, stubs, [], None, entry, options)
    body_checks(name, test, ":%s_lib" % vacuity, sometimes)
    for i, condition in enumerate(sometimes):
        verdict_test(
            "%s_%d_test" % (vacuity, i),
            vacuity,
            ["found", "'sometimes %s'" % condition],
        )

    for plant in plants:
        run = "%s_plant_%s" % (name, plant.name)
        copy = planted_copy(run, plant, source)
        _run(
            run,
            copy.source,
            [],
            deps + copy.deps,
            stubs,
            copy.last,
            None,
            entry,
            options,
        )
        verdict_test(run + "_canary_test", run, ["found", "'%s'" % plant.check])

def proof_of_variant(name, source, test, deps):
    """The body of a `proof`, for another library that it can link.

    Only `NAME_proof_test`: the `proof` of the body shows that its checks are
    reached and can fail, and //tools/redundant_tests compares tests with it
    alone. `source` and `test` are its own, and `deps` too, but for the library.
    """
    options = struct(
        last = [],
        not_inlined = [],
        rewrite = [],
        asserts = True,
        strategy = "always-merge",
    )
    _run(name, source, [], deps, [], [], None, entry_of(test), options)
    verdict_test(name + "_proof_test", name, ["merged"], planted = False)
