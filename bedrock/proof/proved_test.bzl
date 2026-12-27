# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The proof of a PROVED_TEST or a PROOF (proved_test.h), for any package.

A *_test.cc has the body, with its ordinary tests. A cc_test over
:proved_test_native runs it as gtest does, and `proof` here builds the same
file a second time, as bitcode, and has crux-llvm run the body for every value.
"""

load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")
load(":bitcode.bzl", "bitcode", "replaced_names")
load(":crux.bzl", "crux_module", "crux_run")
load(":verdict_test.bzl", "plant_source", "verdict_test")

# What //bedrock/proof:errno_stubs replaces, for `replaced`.
ERRNO_STUBS_REPLACED = [
    "_ZN4absl12lts_202608176Status21MakeRepFromStringViewEmNSt3__117basic_" +
    "string_viewIcNS2_11char_traitsIcEEEENS2_15source_locationE",
    "_ZN7bedrock13ErrnoToStatusEiNSt3__117basic_string_viewIcNS0_" +
    "11char_traitsIcEEEE",
    "_ZN7bedrock13StatusToErrnoERKN4absl12lts_202608176StatusE",
    "_ZN7bedrock18GetErrnoFromStatusERKN4absl12lts_202608176StatusE",
]

def _label(name):
    return str(Label("//bedrock/proof:" + name))

def planted(name, check, src, old, new, library = None):
    """A mistake that the proof has to find.

    `old` is replaced by `new` in the file `src`, and then the check of that
    text has to fail: `check` is as crux names it, "a == b" for EXPECT_EQ(a, b),
    "a" for EXPECT_TRUE(a) and "!a" for EXPECT_FALSE(a). An `old` that is not in
    the file plants nothing, and the test is red.

    `library` is the cc_library of a .cc. A header has none: the test must
    include it, by the path that is `src` in its package, and before any other
    header that includes it. Nor has the test itself, for code that is in it.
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

def _run(name, source, defines, deps, stubs, plants, keep, entry, options):
    cc_library(
        name = name + "_lib",
        srcs = [source],
        local_defines = ["BEDROCK_PROOF"] + defines,
        deps = [_label("proved_test")] + deps,
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    bitcode(
        name = name + "_bc",
        dep = ":" + name + "_lib",
        overrides = [
            _label("stubs"),
            _label("heap_stubs"),
            _label("proved_test_stubs"),
        ] + stubs,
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
        rewrite = "",
        asserts = True,
        strategy = "always-merge"):
    """The body of `test`, "Suite.Name" in the file `source`, for every value.

    Tests: `NAME_proof_test`; `NAME_sometimes_I_test`, green only if some value
    makes the I-th of `sometimes`, the texts of the body's SOMETIMES, true;
    `NAME_plant_X_canary_test`, green only if crux finds the mistake X of
    `plants` (`planted`), so that a check that cannot fail is seen; and
    `NAME_replaced_names_test`: the stubs replace what is written down, and
    nothing else.

    `deps` are the test's. A function that the kernel or a library answers, or
    that crux cannot run, needs a stand-in: `stubs` are libraries that define
    such functions again, and are linked over `deps`, and `replaced` are the
    symbols they define. `last` are those that replace a function of the stubs
    of every proof (stubs_replaced_names.txt). `not_inlined` are those of
    `replaced` that their own file calls (bitcode.bzl). `rewrite` is
    crux_module's. Without `asserts` the code is a release's, with NDEBUG.
    `strategy` is crux_run's: "split-dfs" for coroutines, whose next step is
    what a pointer to a function says, which must be one function on each path.
    """
    if not sometimes:
        fail("%s: no `sometimes`: nothing says that a check is reached" % name)
    if not plants:
        fail("%s: no `plants`: nothing says that a check can fail" % name)
    for function in not_inlined:
        # clang ignores a misspelt one; replaced_names_test checks `replaced`.
        if function not in replaced:
            fail("%s: %s is in not_inlined, not in replaced" % (name, function))
    entry = "proof_" + test.replace(".", "_")
    options = struct(
        last = last,
        not_inlined = not_inlined,
        rewrite = rewrite,
        asserts = asserts,
        strategy = strategy,
    )

    _run(name, source, [], deps, stubs, [], None, entry, options)
    verdict_test(name + "_proof_test", name, ["merged" if strategy == "always-merge" else "valid"])

    replaced_names(name + "_replaced", ":" + name + "_bc")
    stubs_list = _label("stubs_replaced_names.txt")
    cc_test(
        name = name + "_replaced_names_test",
        size = "small",
        timeout = "short",
        data = [":" + name + "_replaced.txt", stubs_list],
        env = {
            "BESIDE": " ".join(replaced),
            "REPLACED": "$(rootpath :%s_replaced.txt)" % name,
            "STUBS": "$(rootpath %s)" % stubs_list,
        },
        deps = [_label("replaced_names_test_lib")],
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )

    vacuity = name + "_sometimes"
    _run(vacuity, source, ["VACUITY"], deps, stubs, [], None, entry, options)
    for i, condition in enumerate(sometimes):
        verdict_test(
            "%s_%d_test" % (vacuity, i),
            vacuity,
            ["found", "'sometimes %s'" % condition],
        )

    for plant in plants:
        run = "%s_plant_%s" % (name, plant.name)
        plant_source(
            name = run + "_plant",
            src = plant.src,
            substitutions = {plant.old: plant.new},
        )
        if plant.src == source:
            _run(run, ":" + run + "_plant", [], deps, stubs, [], None, entry, options)
            verdict_test(run + "_canary_test", run, ["found", "'%s'" % plant.check])
            continue
        if not plant.library and not plant.src.endswith(".h"):
            fail("%s: a .cc that is not the test needs its library" % plant.name)
        cc_library(
            name = run + "_plant_lib",
            srcs = [":" + run + "_plant"] if plant.library else [],
            textual_hdrs = [] if plant.library else [":" + run + "_plant"],
            deps = [plant.library] if plant.library else [],
            target_compatible_with = HOST_ONLY_COMPATIBLE,
        )
        planted_source = source
        if not plant.library:
            # The test, including the planted header for the real one.
            plant_source(
                name = run + "_test",
                src = source,
                substitutions = {
                    _include(plant.src): _include(":" + run + "_plant.cc"),
                },
            )
            planted_source = ":" + run + "_test"
        lib = [":" + run + "_plant_lib"]
        _run(
            run,
            planted_source,
            [],
            deps + ([] if plant.library else lib),
            stubs,
            lib if plant.library else [],
            None,
            entry,
            options,
        )
        verdict_test(run + "_canary_test", run, ["found", "'%s'" % plant.check])
