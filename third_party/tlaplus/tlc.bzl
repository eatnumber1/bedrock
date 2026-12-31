# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""tlc_test: run the TLC model checker on a TLA+ specification as a test.

TLC runs on the host, on the JDK pinned in MODULE.bazel, with the tla2tools.jar
pinned there too. It needs neither root nor a certain kernel.

TLC runs in a build action, and the test only judges what it printed. The
action's inputs are the model, its configuration, TLC and the JDK, and no
program of ours: a change of //bedrock or of the judge runs no model again.

A test expects TLC to find no error (the default), or, with `expect_violation`,
exactly that violation: a model that is given a mistake shows so that it can
find it. A test that expects a deadlock says `expect_deadlock` instead: TLC's
exit status 11 is accepted only there, not as an expected violation. Any other
outcome fails the test: a parse error, a different violation, or no violation
at all.
"""

load("@rules_java//java/common:java_common.bzl", "java_common")
load("//test/qemu:host_only.bzl", "HOST_ONLY_COMPATIBLE")
load("//tools:remote_cpus.bzl", "remote_cpus")
load(
    ":refusals.bzl",
    "tlc_inputs_refusal",
    "tlc_outcomes_refusal",
    "tlc_resources_refusal",
    "tlc_workers_refusal",
)

# The execution group of the action that runs TLC.
_EXEC_GROUP = "tlc"

# Resource classes, as (workers, -Xmx, memory in MB for Bazel). TLC's -workers
# and the JVM's -XX:ParallelGCThreads are both `workers`, and the action claims
# as many CPUs (TLC_RESOURCE_SETS). Measured on dircachefs's models: the CPU
# time per state rises with the workers, and -Xmx from 512m to 4g never slowed
# TLC. The memory is above the largest that was measured.
#   small:   under 100,000 distinct states; 1 worker.
#   default: more, but not in largest; 3 workers (a remote executor gives every
#            test 3 CPUs, whatever it asks).
#   largest: 6 to 10 million states, or what takes 2 workers more than 70 % of
#            its timeout; 4 workers, as many as a CI runner has CPUs.
TLC_CLASSES = {
    "small": (1, "512m", 700),
    "default": (3, "1g", 1300),
    "largest": (4, "3g", 3500),
}

# The seconds of a test's `timeout` (Bazel's test encyclopedia), which here
# bounds the action that runs TLC. run/TlcRun.java keeps it: Bazel gives an
# action no limit, and the execution requirement "timeout" does nothing.
_TIMEOUT_SECONDS = {
    "short": "60",
    "moderate": "300",
    "long": "900",
    "eternal": "3600",
}

# What an action takes of this machine when it runs here, by its class and its
# workers. Bazel takes a function that is no closure, so each pair has its own.
# An action that claims more CPUs than the machine has runs alone.
def _small_1(_os, _inputs):
    return {"cpu": 1, "memory": TLC_CLASSES["small"][2]}

def _small_3(_os, _inputs):
    return {"cpu": 3, "memory": TLC_CLASSES["small"][2]}

def _default_1(_os, _inputs):
    return {"cpu": 1, "memory": TLC_CLASSES["default"][2]}

def _default_3(_os, _inputs):
    return {"cpu": 3, "memory": TLC_CLASSES["default"][2]}

def _default_4(_os, _inputs):
    return {"cpu": 4, "memory": TLC_CLASSES["default"][2]}

def _default_16(_os, _inputs):
    return {"cpu": 16, "memory": TLC_CLASSES["default"][2]}

def _largest_1(_os, _inputs):
    return {"cpu": 1, "memory": TLC_CLASSES["largest"][2]}

def _largest_4(_os, _inputs):
    return {"cpu": 4, "memory": TLC_CLASSES["largest"][2]}

def _largest_16(_os, _inputs):
    return {"cpu": 16, "memory": TLC_CLASSES["largest"][2]}

TLC_RESOURCE_SETS = {
    ("small", 1): _small_1,
    ("small", 3): _small_3,
    ("default", 1): _default_1,
    ("default", 3): _default_3,
    ("default", 4): _default_4,
    ("default", 16): _default_16,
    ("largest", 1): _largest_1,
    ("largest", 4): _largest_4,
    ("largest", 16): _largest_16,
}

def tlc_command(java, patches, jar, spec, config, xmx, tlc_args):
    """Returns TLC's command line, with run/TlcRun.java's {root}, {tmp} and
    {workers} in it.

    Args:
      java: the path of the JDK's `java` below {root}.
      patches: the path below {root} of the classes that take the place of
        TLC's own.
      jar: the path of TLC's jar below {root}.
      spec: the basename of the root module.
      config: the basename of the configuration.
      xmx: the JVM's heap limit, as -Xmx takes it.
      tlc_args: the test's own arguments.
    """

    # -XX:ParallelGCThreads: as many as the workers, the test's resource class.
    # -fp, -seed: TLC draws both at random when it is told neither. The first
    # picks the hash by which it knows a state again, so which states could be
    # taken for one another would differ from run to run; fixed, a run repeats.
    # -cleanup drops the state files of earlier runs, and -metadir keeps this
    # one's apart from the modules.
    return [
        "{root}/" + java,
        "-XX:+UseParallelGC",
        "-XX:ParallelGCThreads={workers}",
        "-Xmx" + xmx,
        "-Xss4m",
        "-Djava.io.tmpdir={tmp}",
        "-cp",
        "{root}/" + patches + ":{root}/" + jar,
        "tlc2.TLC",
        "-workers",
        "{workers}",
        "-fp",
        "0",
        "-seed",
        "0",
        "-cleanup",
        "-metadir",
        "states",
        "-config",
        config,
    ] + tlc_args + [spec.removesuffix(".tla")]

def tlc_timeout(timeout, expect_violation):
    """Returns the timeout of a tlc_test that asks for `timeout`.

    TLC looks for a violation of a temporal property when it reports its
    progress, after 3 s and then once a minute, and at the end. What the first
    look misses, because the machine was slower, the second finds at 63 s. So
    "short" (60 s) gives a verdict by the machine's speed.

    Args:
      timeout: the timeout the target names.
      expect_violation: the text of the violation it expects, or "".

    Returns:
      "moderate" in place of "short" for a temporal property, else `timeout`.
    """
    if timeout == "short" and expect_violation.startswith("Temporal"):
        return "moderate"
    return timeout

def tlc_exec_properties(resources, workers):
    """Returns what a tlc_test asks an executor for.

    Args:
      resources: the class, a key of TLC_CLASSES; any other value asks for
        nothing (the rule fails analysis on it).
      workers: None, or the number that overrides the class's workers.

    Returns:
      The `exec_properties`, for the action that runs TLC alone: the test only
      reads a file.
    """
    if resources not in TLC_CLASSES:
        return {}
    class_workers, _, memory_mb = TLC_CLASSES[resources]
    cpus = workers or class_workers
    if cpus < 2:
        return {}
    return {
        _EXEC_GROUP + "." + key: value
        for key, value in remote_cpus(cpus, memory_mb).items()
    }

def _tlc_test_impl(ctx):
    refusal = tlc_outcomes_refusal(
        ctx.label.name,
        ctx.attr.expect_deadlock,
        ctx.attr.expect_violation,
    )
    if refusal:
        fail(refusal)
    refusal = tlc_resources_refusal(
        ctx.label.name,
        ctx.attr.resources,
        TLC_CLASSES,
    )
    if refusal:
        fail(refusal)
    inputs = [ctx.file.spec, ctx.file.config] + ctx.files.srcs
    refusal = tlc_inputs_refusal(ctx.label.name, [f.basename for f in inputs])
    if refusal:
        fail(refusal)
    class_workers, xmx, _ = TLC_CLASSES[ctx.attr.resources]
    workers = ctx.attr.workers or class_workers
    refusal = tlc_workers_refusal(
        ctx.label.name,
        ctx.attr.resources,
        workers,
        TLC_RESOURCE_SETS,
    )
    if refusal:
        fail(refusal)
    runtime = ctx.attr._jdk[java_common.JavaRuntimeInfo]
    output = ctx.actions.declare_file(ctx.label.name + ".tlc_output")
    ctx.actions.run(
        executable = runtime.java_executable_exec_path,
        arguments = [
            # It copies files and waits: a small JVM that starts at once.
            "-Xmx32m",
            "-XX:+UseSerialGC",
            "-XX:TieredStopAtLevel=1",
            "-cp",
            ctx.file._tlc_run.path,
            "TlcRun",
            "--output=" + output.path,
            "--workers=%d" % workers,
            "--seconds=" + _TIMEOUT_SECONDS[ctx.attr.timeout],
        ] + ["--input=" + f.path for f in inputs] + ["--"] + tlc_command(
            java = runtime.java_executable_exec_path,
            patches = ctx.file._patches.path,
            jar = ctx.file._jar.path,
            spec = ctx.file.spec.basename,
            config = ctx.file.config.basename,
            xmx = xmx,
            tlc_args = ctx.attr.tlc_args,
        ),
        inputs = depset(
            inputs + [ctx.file._jar, ctx.file._patches, ctx.file._tlc_run],
            transitive = [runtime.files],
        ),
        outputs = [output],
        resource_set = TLC_RESOURCE_SETS[(ctx.attr.resources, workers)],
        exec_group = _EXEC_GROUP,
        mnemonic = "Tlc",
        progress_message = "Checking the model of %{label}",
    )

    # The options file of tools/tlc_test_main.cc (`key=value` lines).
    options = ["tlc_output=" + output.short_path]
    options += ["expect_output=" + line for line in ctx.attr.expect_output]
    if ctx.attr.expect_violation:
        options.append("expect_violation=" + ctx.attr.expect_violation)
    if ctx.attr.expect_deadlock:
        options.append("expect_deadlock=true")
    if ctx.attr.expect_distinct_states:
        options.append(
            "expect_distinct_states=%d" % ctx.attr.expect_distinct_states,
        )
    if ctx.file.coverage:
        options.append("coverage=" + ctx.file.coverage.short_path)
    options_file = ctx.actions.declare_file(ctx.label.name + ".options")
    ctx.actions.write(options_file, "\n".join(options) + "\n")
    executable = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.symlink(
        output = executable,
        target_file = ctx.executable._runner,
        is_executable = True,
    )
    coverage = [ctx.file.coverage] if ctx.file.coverage else []
    runfiles = ctx.runfiles(
        files = [output, options_file] + coverage,
    ).merge(ctx.attr._runner[DefaultInfo].default_runfiles)
    return [
        DefaultInfo(executable = executable, runfiles = runfiles),
    ]

_tlc_test = rule(
    implementation = _tlc_test_impl,
    test = True,
    exec_groups = {_EXEC_GROUP: exec_group()},
    doc = "Runs TLC on `spec` with `config`; passes iff the outcome is the expected one.",
    attrs = {
        "spec": attr.label(
            allow_single_file = [".tla"],
            mandatory = True,
            doc = "The root module TLC checks.",
        ),
        "config": attr.label(
            allow_single_file = [".cfg"],
            mandatory = True,
            doc = "The TLC configuration (constants, invariants, properties).",
        ),
        "srcs": attr.label_list(
            allow_files = [".tla"],
            doc = "Other modules `spec` extends or instantiates. All modules " +
                  "are copied into one directory, so basenames must be unique.",
        ),
        "expect_violation": attr.string(
            doc = "Empty: TLC must find no error. Otherwise the exact text " +
                  "TLC prints for the expected violation, e.g. " +
                  "'Invariant CacheNeverWrong is violated'.",
        ),
        "expect_deadlock": attr.bool(
            doc = "TLC must report a deadlock (exit status 11, \"Error: " +
                  "Deadlock reached.\"): the one outcome of status 11. Not " +
                  "with expect_violation.",
        ),
        "tlc_args": attr.string_list(
            doc = "Extra TLC command-line arguments.",
        ),
        "expect_output": attr.string_list(
            doc = "Lines TLC must print, each as a whole line, whatever " +
                  "the outcome: a model's PrintT of a maximum or of a " +
                  "property it found violated (TLC 1.7.4 has no " +
                  "POSTCONDITION to check them at the end of a run).",
        ),
        "expect_distinct_states": attr.int(
            doc = "0 (the default): no check. Otherwise the run must end " +
                  "with exactly this many distinct states (the final " +
                  "\"N states generated, M distinct states found, 0 " +
                  "states left on queue\" line's M; N varies with the " +
                  "workers) and fails saying both numbers otherwise. " +
                  "Where a VIEW is checked at several worker counts, " +
                  "the same number is what makes them equivalent.",
        ),
        "coverage": attr.label(
            allow_single_file = True,
            doc = "A committed coverage report (lines `ACTION COUNT`, as " +
                  "TLC's -coverage prints them, `#` comments): pass " +
                  "`tlc_args = [\"-coverage\", \"1\"]` too. The test " +
                  "then fails if an action the report lists with a count " +
                  "above 0 is taken by no step, or is missing, in this run.",
        ),
        "resources": attr.string(
            mandatory = True,
            doc = "The resource class, a key of TLC_CLASSES: sets TLC's " +
                  "-workers, the JVM's -XX:ParallelGCThreads and -Xmx. " +
                  "Any other value fails analysis.",
        ),
        "workers": attr.int(
            doc = "0 (the default): the class's workers. Otherwise TLC's " +
                  "-workers and the JVM's -XX:ParallelGCThreads. A VIEW " +
                  "that merges only equivalent states gives the same " +
                  "distinct-state count whatever the number.",
        ),
        "_jar": attr.label(
            default = "@tla2tools//file",
            allow_single_file = True,
        ),
        "_jdk": attr.label(
            default = "@remotejdk21_linux//:jdk",
            providers = [java_common.JavaRuntimeInfo],
        ),
        "_patches": attr.label(
            default = "//third_party/tlaplus:tlc_patches",
            allow_single_file = True,
            doc = "The classes that take the place of the pinned jar's.",
        ),
        "_tlc_run": attr.label(
            default = "//third_party/tlaplus:tlc_run",
            allow_single_file = True,
            doc = "The compiled run/TlcRun.java.",
        ),
        "_runner": attr.label(
            default = "//tools:tlc_test_tool",
            executable = True,
            cfg = "target",
        ),
    },
)

def tlc_test(name, resources, workers = None, tags = [], **kwargs):
    """Runs TLC on `spec` with `config`; see _tlc_test.

    Args:
      name: the target name.
      resources: a key of TLC_CLASSES (required, so that a target cannot
        run without declaring what it needs): sets the workers, -Xmx and
        the CPUs and memory Bazel schedules the action that runs TLC by. An
        unknown class fails the build when the target is analyzed.
      workers: overrides the class's workers (and the CPUs) where the number
        of workers is what an experiment varies, and for the longest checks. A pair TLC_RESOURCE_SETS lacks fails the analysis.
      tags: more tags.
      srcs: (in kwargs) the other modules. TLC reads every module from one
        directory, so no two files of a test may share a basename.
      expect_deadlock: (in kwargs) TLC must report a deadlock. Not with
        expect_violation: the two are different outcomes.
      expect_violation: (in kwargs) the exact text TLC prints for the
        expected violation. Not with expect_deadlock.
      **kwargs: the rest of _tlc_test's and the test rules' attributes.

    The result does not depend on the build configuration, so the test is
    left out of the sanitizer and coverage builds (HOST_ONLY_COMPATIBLE).
    """
    if "timeout" in kwargs:
        kwargs["timeout"] = tlc_timeout(
            kwargs["timeout"],
            kwargs.get("expect_violation", ""),
        )
    extra = kwargs.pop("args", [])
    options = name + ".options"
    package = native.package_name()
    if package:
        options = package + "/" + options
    _tlc_test(
        name = name,
        exec_properties = tlc_exec_properties(resources, workers),
        target_compatible_with = HOST_ONLY_COMPATIBLE,
        resources = resources,
        workers = workers or 0,
        tags = tags,
        args = ["--tlc_test_options=" + options] + extra,
        **kwargs
    )

def _compile_classes(ctx, runtime, classpath, classes, mnemonic):
    """Compiles `ctx.file.src` against the jars `classpath`, with the pinned
    JDK, into the directory `classes`. Every lint is an error but `path`, which
    reports the pinned jar: tla2tools.jar's manifest names a
    CommunityModules.jar beside it, which is not in the sandbox."""
    ctx.actions.run(
        executable = runtime.java_home + "/bin/javac",
        arguments = [
            "-Xlint:all,-path",
            "-Werror",
            "-d",
            classes.path,
            "-cp",
            ":".join([jar.path for jar in classpath]),
            ctx.file.src.path,
        ],
        inputs = depset(
            [ctx.file.src] + classpath,
            transitive = [runtime.files],
        ),
        outputs = [classes],
        mnemonic = mnemonic + "Classes",
        progress_message = "Compiling %{label} against the pinned TLC",
    )

def _tlc_run_classes_impl(ctx):
    # A directory and no jar: a jar has the time it was made, and every model
    # would run again after each new build of it.
    classes = ctx.actions.declare_directory(ctx.label.name)
    _compile_classes(
        ctx,
        ctx.attr._jdk[java_common.JavaRuntimeInfo],
        [ctx.file._jar],
        classes,
        "TlcRun",
    )
    return [DefaultInfo(files = depset([classes]))]

tlc_run_classes = rule(
    implementation = _tlc_run_classes_impl,
    doc = "Compiles a class of tlc_test's action into a directory, with the " +
          "pinned JDK, against the pinned TLC jar.",
    attrs = {
        "src": attr.label(allow_single_file = [".java"], mandatory = True),
        "_jar": attr.label(
            default = "@tla2tools//file",
            allow_single_file = True,
        ),
        "_jdk": attr.label(
            default = "@remotejdk21_linux//:jdk",
            providers = [java_common.JavaRuntimeInfo],
        ),
    },
)
