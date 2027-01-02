# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Running crux-llvm (a prebuilt test tool, fetched with a hash) on bitcode.

Two actions, each one program (run_program.bzl), so that the verdict is a
build output Bazel caches by its inputs: `crux_module` turns the linked bitcode
into the module crux-llvm reads (crux_module.h), and `crux_run` runs the tool on
it (crux_run.h). The verdict is read, and judged, by verdict_main.cc.
"""

load("//tools:run_program.bzl", "run_program")

CRUX = str(Label("@crux_llvm//:crux-llvm-0.12-ubuntu-24.04-X64"))
Z3 = str(Label("@z3_prebuilt//:z3-4.15.2-x64-glibc-2.39/bin/z3"))

# What crux-llvm 0.12 runs on: its release has a Linux x86-64 binary only.
TARGETS = select({
    str(Label("@platforms//cpu:x86_64")): [],
    "//conditions:default": [str(Label("@platforms//:incompatible"))],
})

# crux's flags: -x (no counterexample executables, which cannot be built in
# the sandbox), --path-sat (drop paths no input takes), --path-strategy
# (crux_run says which), --lax-pointers (allow an order comparison of two
# pointers), --skip-report (no HTML report: nobody reads it, what failed is in
# the text, and with many goals under many assumptions it takes gigabytes and
# most of the time), --no-unsat-cores (no list of the facts that proved a goal:
# nobody reads it, and asked for it, Z3 cannot end a search that takes long and
# start afresh, crux_run.cc), and its own clocks set so far off that they never
# decide: a run ends by its verdict or by the limit of crux_run, which makes the
# run red.
_FLAGS = [
    "-x",
    "--path-sat",
    "--skip-report",
    "--no-unsat-cores",
    "--timeout=1000000",
    "--goal-timeout=1000000",
]

# When a run gets a second try beside it, with another random seed
# (crux_run.h, SecondTry). Of 70,176 runs in dcfs's day before 2026-12-28 02:55
# UTC, 31 took longer than this and six of them reached the limit: a second try
# is rare, and has the time of a slow run.
_SECOND_TRY_AFTER = 300

# A `rewrite`. The C library's syscall takes any arguments, which crux-llvm 0.12
# cannot read in a function of ours: its call for setgroups (116 on x86-64,
# <sys/syscall.h>) is one of a function with those of that call.
SETGROUPS_REWRITE = [(
    "call i64 \\(i64, \\.\\.\\.\\) @syscall\\(i64 noundef 116, ",
    "call i64 @proof_setgroups(",
)]

def _tool(label):
    return str(Label(label))

def _path(label):
    return "$(execpath " + label + ")"

def crux_module(
        name,
        bc,
        extract = True,
        rewrite = [],
        ready = False,
        library = None,
        unused_stand_ins = False):
    """The module crux-llvm reads, from the bitcode `bc`.

    Unless `extract` is false: for bitcode that has only what is needed already
    (bitcode.bzl, only_needed). `rewrite` is a list of (pattern, replacement),
    for the first match in each line of the module's text, before the rest is
    rewritten (crux_module.h): a call of what crux-llvm cannot read becomes one
    of a stand-in. Integers of less than a byte are widened
    (narrow_integers.h). With `ready` it does none of this: for a module that is
    made for crux-llvm in another way. `library` is bitcode of which what `bc`
    needs is linked with it. In every module a function copies the structs it is
    given by value (by_value.h), each line number of the source is the same
    (ForgetLines), the types of accesses are gone (ForgetAccessTypes), the
    numbers of names count from 1 (stable_names.h), and what LLVM 23 writes is
    made what crux-llvm 0.12 reads;
    last, the record that it refuses is hidden (guid_list.h).

    Each stand-in in the module takes the place of its function (stand_ins.h).
    One of a function that the module does not use is an error, unless
    `unused_stand_ins`.
    """
    if library and extract:
        fail("%s: a module with a library is not cut" % name)
    if ready and (extract or rewrite):
        fail("%s: a module that is ready is not cut or rewritten" % name)
    tools = {
        "as": _tool("@llvm_release//:bin/llvm-as"),
        "dis": _tool("@llvm_release//:bin/llvm-dis"),
    }
    if extract:
        tools["extract"] = _tool("@llvm_release//:bin/llvm-extract")
    if library:
        tools["link"] = _tool("@llvm_release//:bin/llvm-link")
    files = {"input": bc}
    if library:
        files["library"] = library
    run_program(
        name = name,
        testonly = True,
        srcs = files.values(),
        outs = [name + ".bc"],
        arguments = [
            "--%s=%s" % (flag, _path(label))
            for flag, label in (tools | files).items()
        ] + (["--ready=true"] if ready else []) + (
            ["--unused_stand_ins=true"] if unused_stand_ins else []
        ) + [
            "--output=" + _path(":" + name + ".bc"),
        ] + [
            "%s=>%s" % (old, new)
            for old, new in rewrite
        ],
        program = _tool("//bedrock/proof:crux_module"),
        target_compatible_with = TARGETS,
        tools = tools.values() + [
            label.replace(":bin/", ":")
            for label in tools.values()
        ],
    )

def heap_name(config):
    """What the names of heap_canaries (proofs.bzl) of `config` start with."""
    if not config:
        return "heap"
    return config.split(":")[-1].split("/")[-1].replace(".", "_") + "_heap"

def _check_heap_canaries(name, config):
    if "/" in config:
        # Two of one name in two packages would share their canaries' names.
        fail("%s: %s is not of this package; fix: name a file of it" %
             (name, config))

    # The file's own canaries are made while there are none.
    own = heap_name(config)
    if name.startswith(own + "_"):
        return
    canaries = [
        "%s_%s_outside%s_canary_test" % (own, access, length)
        for access in ["read", "write"]
        for length in ["", "_any_length"]
    ]
    missing = [test for test in canaries if not native.existing_rule(test)]
    if missing:
        fail(("%s: nothing shows that crux with %s finds an access outside " +
              "an allocation (there is no %s); fix: above it in this " +
              "package, call heap_canaries(config = \"%s\")") %
             (name, config, ", ".join(missing), config))

CruxOutputInfo = provider(
    doc = "What crux-llvm wrote. Only crux_run gives it, so no file that " +
          "somebody wrote can be taken for it.",
    fields = {"file": "File, its text, then `exit N` and the clock"},
)

def _crux_impl(ctx):
    ctx.super()
    [text] = [out for out in ctx.outputs.outs if out.extension == "txt"]
    return [CruxOutputInfo(file = text)]

_crux = rule(
    implementation = _crux_impl,
    doc = "A run_program that says that its program is crux-llvm.",
    parent = run_program,
)

def crux_run(
        name,
        module,
        limit = 900,
        keep = None,
        strategy = "split-dfs",
        config = None,
        stop_at_first = False,
        entry = None,
        hash_consing = True,
        heap_limit = None,
        heap_options = [],
        tags = []):
    """The output of crux-llvm on `module`, then "exit N" and the clock.

    With `keep` (what a canary's verdict names: "memory" for the error of a read
    outside an allocation, "memory-store" for a write's) the output is cut to
    the lines the verdict reads (verdict.h): a run that prints its whole
    memory for each find wrote 36 MB, which every new run stores in the caches.

    `strategy` is crux's --path-strategy: split-dfs keeps paths apart (merged,
    the dispatch of the decoder's variant cannot be resolved); always-merge
    joins them, for a function whose every call has several answers.

    `config` is the label of a file of crux's settings, given in place of
    --lax-pointers, which would set the rules of memory back. It says for each
    rule what a proof with it no longer shows. Not lax-loads-and-stores: with
    it crux finds no read outside an allocation. The package must have the
    heap_canaries (proofs.bzl) of the file, above this.

    `stop_at_first` ends the run at the first goal that is disproved: a run
    that is to find something need not find it on every path, which costs
    seconds for each. `tags` are the action's.

    `entry` is the symbol of the function that crux runs, for main.

    With `hash_consing` crux sends Z3 an equal term once. Without it, 98% of the
    7.5 million terms of a proof of dcfs's were sent again, and Z3 keeps each:
    its run took 27.6 GB and 558 seconds, and with it 2.1 GB and 139
    (2027-01-02).

    `heap_limit`, "12g" say, is the most that crux's own heap may take, without
    Z3's memory; crux collects its garbage more often as it comes near. Without
    it a run takes what it can, up to twice what it needs, and the kernel ends
    it where the machine has less. A run that needs more than its limit is red,
    on any machine. It has no second try, which would take as much again beside
    the first. It runs a copy of crux-llvm (runtime_options.h): only for a run
    that needs it.
    """
    if config:
        _check_heap_canaries(name, config)
    flags = _FLAGS + ["--path-strategy=" + strategy]
    if config:
        flags.append("--config=" + _path(config))
    else:
        flags.append("--lax-pointers")
    if stop_at_first:
        flags.append("--fail-fast")
    if entry:
        flags.append("--entry-point=" + entry)
    if hash_consing:
        flags.append("--hash-consing")
    crux = CRUX + "/bin/crux-llvm"
    program = [_path(crux)]
    runtime = []
    if heap_limit:
        # As its launcher starts it (third_party/llvm/launcher.h).
        loader = CRUX + "/lib/ld-linux-x86-64.so.2"
        crux = _tool("//bedrock/proof:crux_with_runtime_options")
        program = [
            _path(loader),
            "--inhibit-cache",
            "--library-path",
            "%s/%s/lib" % (Label(CRUX).workspace_root, Label(CRUX).name),
            _path(crux),
        ]
        runtime = ["+RTS", "-M" + heap_limit] + heap_options + ["-RTS"]
    link = _tool("@llvm_release//:bin/llvm-link")

    # Not this tree's, as MODULE.bazel says at proof_runner.
    seeded = _tool("@proof_runner//bedrock/proof:seeded_z3")
    _crux(
        name = name,
        testonly = True,
        srcs = [module] + ([config] if config else []),
        outs = [name + ".txt", name + ".measure"],
        arguments = [
            "--programs=%s,%s" % (_path(link), _path(Z3)),
            "--limit=%ds" % limit,
        ] + ([] if heap_limit else [
            "--second_after=%ds" % _SECOND_TRY_AFTER,
            "--seeded_z3=" + _path(seeded),
            "--z3=" + _path(Z3),
        ]) + (["--keep=" + keep] if keep else []) + [
            "--output=" + _path(":" + name + ".txt"),
            "--measure=" + _path(":" + name + ".measure"),
            "--",
        ] + program + [
            "--solver=z3",
            "--no-compile",
        ] + flags + [_path(module)] + runtime,
        program = _tool("@proof_runner//bedrock/proof:crux_run"),
        tags = tags,
        target_compatible_with = TARGETS,
        tools = [
            crux,
            link,
            Z3,
            seeded,
            _tool("@crux_llvm//:all"),
            _tool("@llvm_release//:llvm-link"),
            _tool("@z3_prebuilt//:all"),
        ] + ([loader] if heap_limit else []),
    )

def reached_lines(name, bc, files, rewrite = [], ends = [], **run):
    """NAME.txt: which lines of the sources under `files` a proof runs.

    `bc` is the proof's bitcode with what it needs alone (bitcode.bzl,
    only_needed), compiled with -gline-tables-only among its `flags`, `rewrite`
    are crux_module's, and `run` is what crux_run is given for the proof. A line
    `reached FILE:LINE` or `missed FILE:LINE` is there for each line with code
    in the bitcode (reached_lines.h). It judges nothing: the proof's own run
    does. Only what a run that comes back ran is reached. `ends` are the symbols
    of functions of the proof whose returns end a run too, for a function that
    does not come back. Name only one after which the path stops: if a run goes
    on and an assumption excludes it then, its lines count all the same. It has
    to be noinline: where it is inlined, its runs are left out. The run of crux
    is another one, but code that only moved does not make it run again.
    """
    llvm_as = _tool("@llvm_release//:bin/llvm-as")
    llvm_dis = _tool("@llvm_release//:bin/llvm-dis")
    run_program(
        name = name + "_probed",
        testonly = True,
        srcs = [bc],
        outs = [name + "_probed.bc", name + "_lines.txt"],
        arguments = [
            "--as=" + _path(llvm_as),
            "--dis=" + _path(llvm_dis),
            "--ends=" + ",".join([run.get("entry") or "main"] + ends),
            "--files=" + files,
            "--input=" + _path(bc),
            "--lines=" + _path(":" + name + "_lines.txt"),
            "--output=" + _path(":" + name + "_probed.bc"),
        ],
        program = _tool("//bedrock/proof:probe_lines"),
        tags = ["manual"],
        target_compatible_with = TARGETS,
        tools = [llvm_as, llvm_dis] + [
            tool.replace(":bin/", ":")
            for tool in [llvm_as, llvm_dis]
        ],
    )
    crux_module(
        name + "_module",
        ":" + name + "_probed.bc",
        extract = False,
        rewrite = rewrite,
    )
    crux_run(name + "_crux", ":" + name + "_module", **run)
    run_program(
        name = name,
        testonly = True,
        srcs = [":" + name + "_crux.txt", ":" + name + "_lines.txt"],
        outs = [name + ".txt"],
        arguments = [
            "--crux=" + _path(":" + name + "_crux.txt"),
            "--lines=" + _path(":" + name + "_lines.txt"),
            "--output=" + _path(":" + name + ".txt"),
        ],
        program = _tool("//bedrock/proof:reached_lines_report"),
        tags = ["manual"],
        target_compatible_with = TARGETS,
    )

def reached_by_any(name, reports):
    """NAME.txt: `reached FILE:LINE` for each line that a proof of several runs.

    `reports` are the labels of their reached_lines, without the `.txt`.
    """
    texts = [report + ".txt" for report in reports]
    run_program(
        name = name,
        testonly = True,
        srcs = texts,
        outs = [name + ".txt"],
        arguments = [
            _path(text)
            for text in [":" + name + ".txt"] + texts
        ],
        program = _tool("//bedrock/proof:reached_by_any"),
        tags = ["manual"],
        target_compatible_with = TARGETS,
    )
