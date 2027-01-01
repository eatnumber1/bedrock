# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Whether two versions of a library do the same (README.md)."""

load("@rules_cc//cc:defs.bzl", "cc_library")
load("//bedrock/proof:bitcode.bzl", "NOT_BUILT_NATIVELY", "bitcode")
load("//bedrock/proof:crux.bzl", "TARGETS", "Z3")
load("//bedrock/proof:crux_proven.bzl", "CruxProvenInfo", "crux_proven")
load("//bedrock/proof:proved_test.bzl", "planted_copy")
load("//tools:remote_cpus.bzl", "remote_cpus")
load("//tools:run_program.bzl", "run_program")

# What clang gives before it optimizes: optimized, two versions would differ
# more than their sources do. The names are what a specification uses.
_FLAGS = [
    "-Xclang",
    "-disable-llvm-passes",
    "-fno-discard-value-names",
    "-fno-strict-aliasing",
    "-g0",
    # `bazel coverage` would have clang add its counters to both, and
    # `--config=ubsan` its checks. The sanitizers' configurations also turn on
    # those of libc++.
    "-fno-profile-instr-generate",
    "-fno-coverage-mapping",
    "-fno-sanitize=all",
    "-U_LIBCPP_HARDENING_MODE",
]

# chosen: what mutants_main and equivalence_main start, and what they need for
# zlib, twice. The proof of one function has one thread.
_THREADS = 4
_MEMORY_MB = 8000

def _label(name):
    return str(Label(name))

def _proven_file_impl(ctx):
    return [DefaultInfo(
        files = depset([ctx.attr.proven[CruxProvenInfo].file]),
    )]

# So that no other file is taken for one of crux_proven.
_proven_file = rule(
    implementation = _proven_file_impl,
    attrs = {
        "proven": attr.label(mandatory = True, providers = [CruxProvenInfo]),
    },
)

def assembly_stand_ins(name, srcs, hdrs, constants, proofs):
    """C that does what texts in assembly do (README.md), for `program_text`.

    `srcs` have both of each text, and `NAME_code` is the native code of them
    and of `constants`, the same texts where clang knows an operand: a test
    compares it with the bytes in `hdrs`, which the `proofs` run. Each of these
    is a `proof` that `proves` a text and links `NAME_code`, so it is about the
    same C. A text with more than one proof needs all of them here.
    """
    cc_library(
        name = name,
        srcs = srcs,
        tags = NOT_BUILT_NATIVELY,
    )

    # However the rest is built.
    cc_library(
        name = name + "_code",
        srcs = srcs + constants,
        hdrs = hdrs,
        copts = [
            "-O2",
            "-fomit-frame-pointer",
            "-fno-profile-instr-generate",
            "-fno-coverage-mapping",
            "-fno-sanitize=all",
        ],
    )
    crux_proven(
        name = name + "_proven",
        testonly = True,
        runs = [proof + "_proves" for proof in proofs],
        target_compatible_with = TARGETS,
    )

def program_text(name, dep, flags = [], assembly = [], stand_ins = None):
    """The whole of `dep`, a C or C++ library, as text for the comparison.

    `assembly` are its sources in assembly, by their names without an ending.
    They are left out, so the report lists what they define with the functions
    that are not part of the programs: whether they do the same is for people
    to say, or for a comparison of the files.

    `stand_ins` is an assembly_stand_ins, which is linked to `dep`. The text
    then says which of them are proven. If `dep` has a function of the same
    name, they do not link, so the proof is of what is called.
    """
    proven = []
    if stand_ins:
        cc_library(
            name = name + "_linked",
            testonly = True,
            tags = NOT_BUILT_NATIVELY,
            deps = [dep, stand_ins],
        )
        dep = ":" + name + "_linked"
        _proven_file(
            name = name + "_proven",
            testonly = True,
            proven = stand_ins + "_proven",
            target_compatible_with = TARGETS,
        )
        proven = [":" + name + "_proven"]
    bitcode(
        name = name + "_bc",
        testonly = True,
        dep = dep,
        asserts = False,
        left_out = assembly,
        flags = _FLAGS + flags,
        target_compatible_with = TARGETS,
    )
    native.filegroup(
        name = name + "_objects",
        testonly = True,
        srcs = [":" + name + "_bc"],
        output_group = "objects",
        target_compatible_with = TARGETS,
    )
    dis = _label("@llvm_release//:bin/llvm-dis")
    run_program(
        name = name,
        testonly = True,
        srcs = [":" + name + "_bc", ":" + name + "_objects"] + proven,
        outs = [name + ".ll"],
        arguments = ["--proven=$(execpath %s)" % file for file in proven] + [
            "$(execpath %s)" % dis,
            "$(execpath :%s_bc)" % name,
            "$(execpath :%s.ll)" % name,
            "$(execpaths :%s_objects)" % name,
        ],
        program = _label("//bedrock/equivalence:text_main"),
        target_compatible_with = TARGETS,
        tools = [dis, _label("@llvm_release//:llvm-dis")],
    )

def _run(
        name,
        program,
        programs,
        spec,
        arguments,
        options = [],
        threads = _THREADS,
        data = []):
    run_program(
        name = name,
        testonly = True,
        srcs = programs + [spec] + data,
        outs = [name + ".txt"],
        arguments = options + [
            "$(execpath %s)" % Z3,
        ] + [
            "$(execpath %s)" % file
            for file in programs + [spec]
        ] + arguments + ["$(execpath :%s.txt)" % name],
        exec_properties = remote_cpus(threads, _MEMORY_MB),
        program = program,
        target_compatible_with = TARGETS,
        tools = [Z3, _label("@z3_prebuilt//:all")],
    )

def _report_test_impl(ctx):
    program = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.symlink(
        output = program,
        target_file = ctx.executable._judge,
        is_executable = True,
    )
    return [DefaultInfo(
        executable = program,
        runfiles = ctx.runfiles(files = ctx.files.data).merge(
            ctx.attr._judge[DefaultInfo].default_runfiles,
        ),
    )]

_report_test = rule(
    implementation = _report_test_impl,
    test = True,
    attrs = {
        "data": attr.label_list(allow_files = True),
        "_judge": attr.label(
            default = "//bedrock/equivalence:report_main",
            executable = True,
            cfg = "target",
        ),
    },
)

def _judge(name, kind, names, data = [], visibility = None):
    _report_test(
        name = name,
        size = "small",
        timeout = "short",
        # Bazel splits what has no quotes at its spaces.
        args = [kind, "$(rootpath :%s_report.txt)" % name] +
               ["'%s'" % named for named in names],
        data = [":%s_report.txt" % name] + data,
        tags = ["slow-build"],
        target_compatible_with = TARGETS,
        visibility = visibility,
    )

def _cut(name, program, spec, claim, options):
    """What the proof comes to, NAME_cut.ll and NAME_cut.txt (cut.h).

    Bazel runs the proof again only if one of these changes.
    """
    run_program(
        name = name + "_cut",
        testonly = True,
        srcs = [program, spec],
        outs = [name + "_cut.ll", name + "_cut.txt"],
        arguments = options + [
            "$(execpath %s)" % program,
            "$(execpath %s)" % spec,
            "$(execpath :%s_cut.ll)" % name,
            "$(execpath :%s_cut.txt)" % name,
        ] + ([claim] if claim else []),
        program = _label("//bedrock/equivalence:cut_main"),
        target_compatible_with = TARGETS,
    )
    return [":%s_cut.ll" % name], ":%s_cut.txt" % name

def _proof(
        name,
        programs,
        spec,
        only = None,
        until = None,
        judge = "same",
        names = [],
        data = [],
        guarantees = []):
    options = ["--only=" + only] if only else []
    if until:
        options.append("--until=" + until)
    if len(programs) == 1:
        program, spec = _over_guarantees(name, programs[0], spec, guarantees)

        # Without it, the line which says that a guarantee is proven is refused.
        over = ["--over_guarantees"] if guarantees else []
        programs, spec = _cut(name, program, spec, only, over)
        options = ["--cut"] + over + options
    _run(
        name + "_report",
        _label("//bedrock/equivalence:equivalence_main"),
        programs,
        spec,
        [],
        options,
        1 if only else _THREADS,
    )
    _judge(name, judge, names, data)

def equivalence_test(name, before, now, spec, todo):
    """Passes if the two program_texts are proven to do the same by `spec`.

    The report is NAME_report.txt. It also has what the proof takes for granted,
    which `todo` lists, as that of a property_test does.
    """
    _proof(
        name,
        [before, now],
        spec,
        judge = "property",
        names = ["$(rootpath %s)" % todo],
        data = [todo],
    )

# Those of guarantees.h that are proven, and the one that is disproved.
_CLAIMS = ["KeepsItsGuarantee", "ChangesNoMore", "SetsWhatItChanges"]
_DISPROVED = "NeverAnswers"

# What guarantees_here (//bedrock/proof:guarantees.bzl) makes of what crux proves.
_OF_CRUX = ["_list", "_crux.txt", "_replaced.txt"]

def _prove_property(name, program, spec, todo, claim, guarantees):
    _proof(
        name,
        [program],
        spec,
        only = claim,
        judge = "property",
        names = ["$(rootpath %s)" % todo],
        data = [todo],
        guarantees = guarantees,
    )

def _disprove(name, program, spec, check, claim, guarantees):
    _proof(
        name,
        [program],
        spec,
        only = claim,
        until = check,
        judge = "disproved" if claim else "all_disproved",
        names = [claim, check] if claim else [check],
        guarantees = guarantees,
    )

def _claims_text(name, dep):
    """NAME.ll, the program_text of `dep` where the claims have plain names."""
    program_text(name = name + "_text", dep = dep)
    run_program(
        name = name,
        testonly = True,
        srcs = [":" + name + "_text.ll"],
        outs = [name + ".ll"],
        arguments = [
            "claims",
            "$(execpath :%s_text.ll)" % name,
            "$(execpath :%s.ll)" % name,
        ],
        program = _label("//bedrock/equivalence:guarantees_main"),
        target_compatible_with = TARGETS,
    )

def guarantee_proof(name, dep, specs, todos, guarantees = []):
    """Proves the Guarantee (bedrock/guarantee.h) of one function.

    `dep` is a library with a ClaimsOf of it (bedrock/proof/guaranteed.h) and
    the invariants of its loops. Each claim has a property_test,
    NAME_CLAIM_test, with the specification and the file of what is left to
    prove that `specs` and `todos` have for it: {CLAIM: FILE}, where a claim has
    the plain name of its function, such as KeepsItsGuarantee. `specs` also has
    one for NeverAnswers, of which NAME_NeverAnswers_test asks a case against
    it: a call that the guarantee allows, and that comes back. That file needs
    the line `from_entry NeverAnswers`. Callers are then proven over its
    stand-in: `guarantees` of a property_test. The guarantees_here() of the
    library that has the Guarantee names it in `proved_apart`
    (bedrock/proof/guarantees.bzl). `guarantees` are those of what the function
    calls.
    """
    _claims_text(name, dep)
    for claim in _CLAIMS:
        _prove_property(
            name = "%s_%s_test" % (name, claim),
            claim = claim,
            program = ":" + name + ".ll",
            guarantees = guarantees,
            spec = specs[claim],
            todo = todos[claim],
        )
    _disprove(
        name = "%s_%s_test" % (name, _DISPROVED),
        check = "the results differ",
        claim = _DISPROVED,
        program = ":" + name + ".ll",
        spec = specs[_DISPROVED],
        guarantees = guarantees,
    )

def _proofs_of(guarantees):
    """What guarantees_main reads of each guarantee_proof of `guarantees`."""
    files = []
    for guarantee in guarantees:
        files.append(guarantee + ".ll")
        for claim in _CLAIMS + [_DISPROVED]:
            files += [
                "%s_%s_test_cut.txt" % (guarantee, claim),
                "%s_%s_test_report.txt" % (guarantee, claim),
            ]
    return files

def guarantees_proven_test(name, dep, guarantees, visibility = None):
    """Passes if `guarantees` prove those of the functions of `dep`.

    That is a library with the functions as they are linked, and a StandInFor of
    each (bedrock/proof/guaranteed.h), and `guarantees` are labels of
    guarantee_proofs. Each of the functions has to have one, of the same code of
    it and of its guarantee. NAME_report.txt has a line `left:` for each pair of
    what these leave to prove.
    """
    program_text(name = name + "_text", dep = dep)
    program = ":" + name + "_text.ll"
    proofs = _proofs_of(guarantees)
    run_program(
        name = name + "_report",
        testonly = True,
        srcs = [program] + proofs,
        outs = [name + "_report.txt"],
        arguments = [
            "proven",
            "$(execpath %s)" % program,
            "$(execpath :%s_report.txt)" % name,
        ] + ["$(execpath %s)" % file for file in proofs],
        program = _label("//bedrock/equivalence:guarantees_main"),
        target_compatible_with = TARGETS,
    )
    _judge(name, "same", [], visibility = visibility)

def library_proofs(name, functions, reports = [], crux = None):
    """NAME_report.txt: what is proven of each function of a library.

    README.md says what its lines mean ("What is proven of a library").
    `functions` is the LIBRARY_functions.txt of the lint. The guarantees of this
    library alone are proven by `reports`, those of guarantees_proven_tests, and
    by `crux`, the guarantees_run of //bedrock/proof:guarantees.bzl.
    """
    if crux:
        run_program(
            name = name + "_crux",
            testonly = True,
            srcs = [crux + end for end in _OF_CRUX],
            outs = [name + "_crux.txt"],
            arguments = ["crux"] + [
                "$(execpath %s%s)" % (crux, end)
                for end in _OF_CRUX
            ] + ["$(execpath :%s_crux.txt)" % name],
            program = _label("//bedrock/equivalence:guarantees_main"),
            target_compatible_with = TARGETS,
        )
        reports = reports + [":%s_crux.txt" % name]
    run_program(
        name = name + "_report",
        testonly = True,
        srcs = [functions] + reports,
        outs = [name + "_report.txt"],
        arguments = [
            "list",
            "$(execpath %s)" % functions,
            "$(execpath :%s_report.txt)" % name,
        ] + ["$(execpath %s)" % report for report in reports],
        program = _label("//bedrock/equivalence:guarantees_main"),
        target_compatible_with = TARGETS,
    )

def library_proofs_test(name, left = None, **kwargs):
    """Passes if `left` has the functions that library_proofs says aren't proven.

    Without it, if all are.
    """
    library_proofs(name, **kwargs)
    _judge(
        name,
        "list",
        ["$(rootpath %s)" % left] if left else [],
        data = [left] if left else [],
    )

def _over_guarantees(name, program, spec, guarantees):
    """The program and specification of a proof over stand-ins of guarantees.

    It is made only if each of `guarantees` is proven, of the same code.
    """
    if not guarantees:
        return program, spec
    proofs = _proofs_of(guarantees)
    run_program(
        name = name + "_over",
        testonly = True,
        srcs = [program, spec] + proofs,
        outs = [name + "_over.ll", name + "_over.txt"],
        arguments = [
            "use",
            "$(execpath %s)" % program,
            "$(execpath %s)" % spec,
            "$(execpath :%s_over.ll)" % name,
            "$(execpath :%s_over.txt)" % name,
        ] + ["$(execpath %s)" % file for file in proofs],
        program = _label("//bedrock/equivalence:guarantees_main"),
        target_compatible_with = TARGETS,
    )
    return ":%s_over.ll" % name, ":%s_over.txt" % name

def property_test(name, program, spec, todo, claim = None, guarantees = []):
    """Passes if what `spec` says is always true of a program_text is proven so.

    The report is NAME_report.txt. It also has what the proof takes for granted.
    With `claim`, a function of a `true` line, only that one is proven: a test
    for each has their proofs run on several machines.

    `todo` is a file of what is left to prove (README.md, "What is left to
    prove"): it has the pairs of the report, or the test fails.

    `guarantees` are labels of guarantee_proofs. The program has a StandInFor of
    the function of each (bedrock/proof/guaranteed.h), and is proven over the
    stand-in in place of the function. As each is built first, two functions
    can't rest on each other: Bazel refuses the cycle.
    """
    _prove_property(name, program, spec, todo, claim, guarantees)

def who_stores_test(name, program, spec, todo):
    """Passes if `spec` lists just who changes the members that it names.

    `program` is a program_text: all of it is read, as nothing else tells that
    nobody else does. `spec` has only `stores` and `keeps` lines. The report is
    NAME_report.txt, and `todo` is as of a property_test.
    """
    run_program(
        name = name + "_report",
        testonly = True,
        srcs = [program, spec],
        outs = [name + "_report.txt"],
        arguments = [
            "$(execpath %s)" % program,
            "$(execpath %s)" % spec,
            "$(execpath :%s_report.txt)" % name,
        ],
        program = _label("//bedrock/equivalence:who_stores_main"),
        target_compatible_with = TARGETS,
    )
    _judge(name, "property", ["$(rootpath %s)" % todo], [todo])

def property_canary_test(
        name,
        program,
        spec,
        check,
        claim = None,
        guarantees = []):
    """Passes if `claim` of `spec` is disproved of a program_text.

    Without `claim`, each `true` line of `spec` must be, by a case of its own.

    `claim` is a wrong one, or `program` has a mistake. The solver must have a
    case in which the claim fails by `check`, a part of the line that the report
    has of that: that the solver came to a limit does not pass, nor that the
    prover does not follow something, or that something else fails. But
    something may fail on other ways, or before on the same one: what is
    undefined there is left out, so the case is one without it. `guarantees` are
    as those of a property_test.
    """
    _disprove(name, program, spec, check, claim, guarantees)

def property_plants(
        name,
        source,
        spec,
        claim,
        plants,
        deps,
        of_guarantee = False,
        guarantees = []):
    """Tests that `claim`, a function that a property_test proves, can fail.

    For each of `plants` (`planted` of //bedrock/proof:proved_test.bzl), a
    mistake in a file that `source` includes, or in `source` itself, there is
    NAME_plant_X_canary_test. It passes if `claim` is then disproved by `check`
    (property_canary_test).

    `source` is the only file of the program, and `deps` are its deps. With
    `of_guarantee` the claim is one of a guarantee_proof. `guarantees` are those
    of the property_test.
    """
    if not plants:
        fail("%s: no `plants`: nothing says that a claim can fail" % name)
    for plant in plants:
        run = "%s_plant_%s" % (name, plant.name)
        copy = planted_copy(run, plant, source)
        if copy.last:
            fail("%s: only what the program includes, or itself" % run)
        cc_library(
            name = run + "_planted",
            srcs = [copy.source],
            tags = NOT_BUILT_NATIVELY,
            target_compatible_with = TARGETS,
            deps = deps + copy.deps,
        )
        text = _claims_text if of_guarantee else program_text
        text(run + "_text", ":" + run + "_planted")
        _proof(
            run + "_canary_test",
            [":" + run + "_text.ll"],
            spec,
            only = claim,
            until = plant.check,
            judge = "disproved",
            names = [claim, plant.check],
            guarantees = guarantees,
        )

def mutants_test(name, before, now, spec, function, each = 1, not_found = []):
    """Passes if small wrong changes of the new `function` are not proven.

    Without this, a proof may hold because the specification asks for nothing.
    It takes each `each`-th change, and `not_found` has the names of those that
    do the same as the function does.
    """
    _mutants(name, [before, now], spec, function, each, not_found)

def property_mutants_test(name, proof, function, each = 1, not_found = []):
    """Passes if a property_test fails for small wrong changes of `function`.

    `proof` is the label of that test. Its proof has to come to `function`, and
    what it has proven of the program as it is is not proven again. The rest is
    as for mutants_test.
    """
    report = proof + "_report.txt"
    _mutants(
        name,
        [proof + "_cut.ll"],
        proof + "_cut.txt",
        function,
        each,
        not_found,
        ["--proof=$(execpath %s)" % report],
        [report],
    )

def _mutants(
        name,
        programs,
        spec,
        function,
        each,
        not_found,
        options = [],
        data = []):
    _run(
        name + "_report",
        _label("//bedrock/equivalence:mutants_main"),
        programs,
        spec,
        [function, str(each)],
        options,
        data = data,
    )
    _judge(name, "mutants", not_found)
