# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""qemu_test(name, guest_script, disks): a guest that a script or a program of
its root file system tests.

Boots an initramfs (:initramfs, or the one that guest_initramfs made with the
caller's programs) and test kernel (//test/env:kernel, our own build) under the pinned,
Bazel-built //test/env:qemu_system (step 4.4), telling guest/init (via
the dcfs_test= kernel command-line parameter) to run the given guest_script,
found at /tests/<basename of guest_script>, in the archive of that script and
the scripts it needs that the guest gets after the initramfs (scripts_cpio). See
test/qemu/run_qemu_main.cc for the boot/verdict mechanics and
test/qemu/guest/init for the guest side.
"""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("//test/env:kernel.bzl", "KERNEL_RELEASE")
load("//test/qemu:coverage.bzl", "COVERAGE_BUILD", "coverage_args", "coverage_data", "e2e_coverage_objects")
load("//test/qemu:device_limit.bzl", "KNOWN_OVER_LIMIT")
load("//test/qemu:guest_limits.bzl", "enforce_guest_idle", "guest_timeout")
load("//test/qemu:guest_trial.bzl", "guest_trial", "guest_trial_original")
load(
    "//test/qemu:host_only.bzl",
    "HOST_ONLY_COMPATIBLE",
    "NOT_COVERAGE_COMPATIBLE",
    "PLAIN_ONLY_COMPATIBLE",
    "UML_COVERAGE_COMPATIBLE",
    "UML_SANITIZED_COVERAGE_COMPATIBLE",
)
load("//test/qemu:host_sh.bzl", "host_sh_test")
load("//test/qemu:kernel_variants.bzl", "PUSH", "uml_latest_plan", plan_kernel_series = "kernel_series")
load("//test/qemu:labels.bzl", "own", "own_location", "own_rootpath")
load("//test/qemu:modules.bzl", "modules_cpio", "test_modules")
load(
    "//test/qemu:refusals.bzl",
    "UML_DEFAULT_SEED",
    "block_size_refusal",
    "cpus_refusal",
    "device_refusal",
    "expected_skips_args",
    "expected_skips_refusal",
    "guest_trial_refusal",
    "kernel_refusal",
    "mem_refusal",
    "needs_refusal",
    "qemu_test_refusal",
    "qemu_test_targets",
    "sanitized_refusal",
    "scripts_cpio_name",
    "scripts_cpio_refusal",
    "time_travel_refusal",
    "time_travel_request_log_refusal",
    "time_travel_schedule_refusal",
    "uml_boots_refusal",
    "uml_ext_disk_refusal",
    "uml_only_refusal",
    "uml_qemu_test_refusal",
    "uml_sanitizers_refusal",
    "uml_shell_boots_refusal",
    "uml_time_travel_args",
    "virtio_devices",
)
load("//test/qemu:xfs_mkfs_options.bzl", "XFS_MKFS_OPTIONS", "XFS_MKFS_WORD")
load("//tools:run_program.bzl", "run_program")

# Grace period between SIGTERM and SIGKILL at a remote timeout (row F1540):
# BuildBuddy's TerminationGracePeriodPropertyName (server/util/platform/
# platform.go), capped by the executor at one minute. At 0, the default, it
# SIGKILLs the tree; with a period it SIGTERMs the process group first, and
# uml_time_travel_host writes its last messages to the test log. Per target,
# not .bazelrc, whose global default would change every remote action's cache
# key; it merges with .bazelrc's container-image default.
GUEST_TEST_EXEC_PROPERTIES = {"termination-grace-period": "20s"}

# Guest memory (step 6.2). Every guest has an allowance, in MiB, passed to
# run_qemu as --mem; the defaults below are for a test that is no bigger
# than the lightest. The measurements and the rule they follow (peak +
# max(50%, 128 MiB), the peak counting the kernel's own reservation) are in
# test/qemu/README.md "Guest memory"; every guest prints its own peak on a
# `MEM ...` line (guest/init), so a change that grows one shows up in the
# serial log, and a guest that runs out of memory fails with the OOM
# killer's lines (run_qemu).
#
# Sanitizer builds need more: the ASan runtime's libraries land in the
# initramfs (the current sizes are in README.md "Sanitizer memory budget"),
# dcfs's resident set grows several times over, and so does the benchmark
# and test binaries'. mem= is the plain build's allowance and asan_mem= the
# --config=asan and --config=ubsan builds' (picked by select() on
# //tools/build_settings:asan_build and :ubsan_build; the UBSan runtime is a smaller
# version of the same, so it shares ASan's number).
#
# The ASan initramfs has a floor of its own (step 26.37): the kernel unpacks
# the archives into a tmpfs that holds at most half of the RAM left once the
# compressed archives are taken out, so the unpacked size U and the compressed
# size G need 2 * U + G + the kernel's reservation before the guest has run a
# command (README.md, "Guest memory"). The runtime allowance must also cover
# retained freed allocations and their shadow after that boot-time peak.
#
# Plain `bazel coverage` has a floor of its own too (step 25.34): the
# instrumented binaries and their /cov profiles fill the same tmpfs, so
# mem_args_for adds `plain_cov_extra` (README.md, "Guest memory").
E2E_MEM = 256

# Current image growth plus a full process quarantine and its 1:8 resident
# shadow: README.md "Sanitizer memory budget". Runtime detection is unchanged.
E2E_ASAN_MEM = 704

# Step 26.14: guest vCPUs. One for every test that does not need more: with one
# vCPU the kernel's concurrent activity (flusher threads, kswapd, the daemon
# and the client running at once) cannot land at a different moment in each
# run. A test keeps two when two are measurably faster (more than about 15% of
# its duration, one run of each on the same kind of executor) or when its
# behaviour may differ on one. A test that needs the two vCPUs to run at the
# same time (the stress tests' fsstress -p, the flight recorder's per-CPU
# buffers, the benchmarks that measure the client and the daemon overlapping)
# says so with needs = ["smp"], which keeps it on this machine's KVM under
# --config=remote (README.md, "Under --config=remote").
E2E_CPUS = 1

# `size` also sets Bazel's default resource estimate (small assumes about 20
# MB), which is wrong for a QEMU guest, so each test declares its real needs
# as tags. Bazel's scheduling resources are a tag, which cannot depend on the build
# configuration, so a test declares its plain allowance plus the QEMU
# process's own overhead (QEMU_OVERHEAD_MB); an ASan run schedules as if it
# were a plain one. Use fewer test jobs for ASan runs (--local_test_jobs).
QEMU_OVERHEAD_MB = 100

# Row F1479: the image holds no test script; the scripts a test runs are an
# archive of their own, appended to the image (run_qemu --scripts), so that a
# change to one script is a change to the inputs of the tests that use it.
def scripts_cpio(script, helpers, rare_helpers):
    """Declares (once per package) the archive of a test's guest scripts.

    The action takes every guest script of the package (guest/*.sh) and works
    out the test's: its script, the scripts that one names and those name in
    turn (make_scripts_archive, test/qemu/guest_closure.h). Bazel keys a test on
    the archive's digest, so a change to a script the test does not need
    runs this action and no test. Beside the archive, `<name>.list` holds
    the file names the closure comprises.

    Args:
        script: the guest script's file name, e.g. "cancel.sh"; "" for a
            test whose program is a binary in its image.
        helpers: the rare helpers of the guest, name to label; the archive
            holds them as /bin/<name>, and the action fails unless they are
            the ones the scripts name.
        rare_helpers: the names of all rare helpers.

    Returns:
        The label of the archive.
    """
    name = scripts_cpio_name(script)

    # A guest with no script of its own gets the archive that
    # //test/qemu:rootfs_program_test has too: one that holds no script.
    here = native.package_relative_label(":" + name)
    if not script and here != Label("//test/qemu:" + name):
        return own("//test/qemu:%s.cpio.gz" % name)
    scripts = native.glob(["guest/*.sh"], allow_empty = True)
    arguments = [
        "--list=$(execpath %s.list)" % name,
        "--out=$(execpath %s.cpio.gz)" % name,
    ] + (["--script=" + script] if script else []) + [
        "--rare=" + h
        for h in rare_helpers
    ] + [
        "--helper=" + h
        for h in helpers
    ] + [
        "$(execpath %s)" % file
        for file in scripts + helpers.values()
    ]
    existing = native.existing_rule(name + "_cpio")
    refusal = scripts_cpio_refusal(
        script,
        " ".join(existing["arguments"]) if existing else None,
        " ".join(arguments),
    )
    if refusal:
        fail(refusal)
    if not existing:
        run_program(
            name = name + "_cpio",
            testonly = 1,
            srcs = scripts + helpers.values(),
            outs = [name + ".cpio.gz", name + ".list"],
            arguments = arguments,
            program = own("//test/qemu:make_scripts_archive"),
            visibility = ["//visibility:public"],
        )
    return ":" + name + ".cpio.gz"

# MiB a guest of the msan build has beyond the ASan allowance: the initramfs
# holds the instrumented binaries and their debug info (-g, never stripped), and
# the unpacked archive lives in RAM ("-m 704 MiB is probably too little").
# The largest floor measured is the LTP locks guest's, 1561 MiB with 960 + 704.
MSAN_EXTRA_MEM = 704

# MiB a coverage guest has beyond its build's allowance: the initramfs holds
# the instrumented binaries and the profiles are written to the guest's root
# (/cov), which is RAM. At 128 MiB over 256, readdir_boundary_test's /cov ran
# out of space (2026-12-22 sweep: root's shmem 154 MiB of 177 after the
# initramfs grew), so the plain build gets the sanitizer builds' 256.
def mem_args_for(mem, asan_mem, cov_extra = 256, plain_cov_extra = 256):
    """run_qemu's --mem flag for the build configuration (a select())."""
    sanitizer_args = ["--mem", str(asan_mem)]
    sanitizer_cov_args = ["--mem", str(asan_mem + cov_extra)]
    return select({
        own("//tools/build_settings:coverage_build"): ["--mem", str(mem + plain_cov_extra)],
        own("//tools/build_settings:coverage_asan_build"): sanitizer_cov_args,
        own("//tools/build_settings:coverage_ubsan_build"): sanitizer_cov_args,
        own("//tools/build_settings:asan_build"): sanitizer_args,
        own("//tools/build_settings:ubsan_build"): sanitizer_args,
        own("//tools/build_settings:msan_build"): ["--mem", str(asan_mem + MSAN_EXTRA_MEM)],
        own("//tools/build_settings:tsan_build"): ["--mem", str(asan_mem + MSAN_EXTRA_MEM)],
        "//conditions:default": ["--mem", str(mem)],
    })

def sanitizer_args():
    """run_qemu --cmdline dcfs_sanitizer=<asan|ubsan|msan|tsan> (a select()); guest/init exports it as DCFS_SANITIZER."""
    return select({
        own("//tools/build_settings:asan_build"): ["--cmdline", "dcfs_sanitizer=asan"],
        own("//tools/build_settings:ubsan_build"): ["--cmdline", "dcfs_sanitizer=ubsan"],
        own("//tools/build_settings:msan_build"): ["--cmdline", "dcfs_sanitizer=msan"],
        own("//tools/build_settings:tsan_build"): ["--cmdline", "dcfs_sanitizer=tsan"],
        "//conditions:default": [],
    })

def expected_skips_select(
        expected_skips,
        expected_skips_asan,
        expected_skips_msan = {}):
    """run_qemu --expected-skips=, with a sanitizer build's skips added."""
    return select({
        own("//tools/build_settings:asan_build"): expected_skips_args(
            dict(expected_skips, **expected_skips_asan),
        ),
        own("//tools/build_settings:msan_build"): expected_skips_args(
            dict(expected_skips, **expected_skips_msan),
        ),
        own("//tools/build_settings:tsan_build"): expected_skips_args(
            dict(expected_skips, **expected_skips_msan),
        ),
        "//conditions:default": expected_skips_args(expected_skips),
    })

def resolve_mem(mem, asan_mem, default, asan_default):
    """The (plain, sanitizer) allowances; neither is ever below the other's floor."""
    if mem == None:
        mem = default
    if asan_mem == None:
        asan_mem = max(asan_default, mem)
    refusal = mem_refusal(mem, asan_mem)
    if refusal:
        fail(refusal)
    return mem, asan_mem

_UML_MKFS_DATA = [
    own("//test/env:mke2fs"),
    own("//third_party/e2fsprogs:mke2fs.conf"),
    own("//test/env:mkfs_xfs"),
    own("//test/env:mkfs_btrfs"),
]

def _uml_compatibility(time_travel, sanitizers):
    """The builds a UML target runs in (see host_only.bzl)."""
    if sanitizers:
        if time_travel:
            return UML_SANITIZED_COVERAGE_COMPATIBLE
        return NOT_COVERAGE_COMPATIBLE
    if time_travel:
        return UML_COVERAGE_COMPATIBLE
    return HOST_ONLY_COMPATIBLE

def uml_runner_args(
        label,
        initramfs,
        mem,
        asan_mem,
        disks,
        scripts = None,
        e2e_script = None,
        rootfs = None,
        cmdline = "",
        time_travel = False,
        boots = 1,
        seed = UML_DEFAULT_SEED,
        schedule = "",
        request_log = False,
        sanitizers = False,
        expect = None,
        cov_objects = [],
        expected_skips = {},
        expected_skips_asan = {},
        expected_skips_msan = {},
        expect_hang = False,
        expect_dump = "",
        expect_bound = "",
        limit = None,
        needs = None,
        kernel = "//third_party/linux:uml_6_18"):
    """The uml_runner arguments of a guest: what a `_uml` cc_test's `args` and
    a tla_trace_test's `uml` guest (formal/trace.bzl) both pass it.

    The arguments are those of uml_test_target (its docstring says what each
    is), `label` being the --label whole (`//pkg:name`). Bazel's shell
    tokenizing of a cc_test's `args` is why a word with a space is quoted; a
    rule that has no such step strips the quotes (formal/trace.bzl).
    """
    disk_args = [
        "'" + ":".join(d) + "'" if len(d) > 3 else ":".join(d)
        for d in disks
    ]
    limit_args = ["--limit", str(limit)] if limit else []
    hang_args = ["--expect-hang"] if expect_hang else []
    if expect_bound:
        hang_args += ["--expect-bound", "'" + expect_bound + "'"]
    if expect_dump:
        hang_args += ["--expect-dump", "'" + expect_dump + "'"]
    e2e_args = ["--e2e", e2e_script] if e2e_script else []
    rootfs_args = ["--rootfs", "$(rootpath " + rootfs + ")"] if rootfs else []
    plain_append = ["--append", "'" + cmdline + "'"] if cmdline else []
    append_args = select({
        own("//tools/build_settings:asan_build"): [
            "--append",
            "'" + cmdline + " dcfs_sanitizer=asan'",
        ],
        own("//tools/build_settings:ubsan_build"): [
            "--append",
            "'" + cmdline + " dcfs_sanitizer=ubsan'",
        ],
        own("//tools/build_settings:msan_build"): [
            "--append",
            "'" + cmdline + " dcfs_sanitizer=msan'",
        ],
        own("//tools/build_settings:tsan_build"): [
            "--append",
            "'" + cmdline + " dcfs_sanitizer=tsan'",
        ],
        "//conditions:default": plain_append,
    }) if sanitizers and e2e_script else plain_append
    scripts_args = [
        "--scripts",
        "$(rootpath " + scripts + ")",
    ] if scripts else []
    expect_args = [
        "--expect",
        "$(rootpath " + expect + ")",
        "--build",
    ] + select({
        # Host side: the runner's own arguments: the rows differ by build and
        # the host's select() names it. The most specific condition wins.
        own("//tools/build_settings:coverage_asan_build"): ["coverage-asan"],
        own("//tools/build_settings:coverage_ubsan_build"): ["coverage-ubsan"],
        own("//tools/build_settings:asan_build"): ["asan"],
        own("//tools/build_settings:ubsan_build"): ["ubsan"],
        own("//tools/build_settings:msan_build"): ["msan"],
        own("//tools/build_settings:tsan_build"): ["tsan"],
        COVERAGE_BUILD: ["coverage"],
        own("//tools/build_settings:plain_build"): ["plain"],
        # Any other configuration has no rows: the run fails, naming it.
        "//conditions:default": ["unlisted"],
    }) if expect else []
    return [
        "--mke2fs",
        own_rootpath("//test/env:mke2fs"),
        "--mke2fs-conf",
        own_rootpath("//third_party/e2fsprogs:mke2fs.conf"),
        "--mkfs-xfs",
        own_rootpath("//test/env:mkfs_xfs"),
        "--mkfs-xfs-options",
        XFS_MKFS_OPTIONS,
        "--mkfs-btrfs",
        own_rootpath("//test/env:mkfs_btrfs"),
        "--guest-init",
        own_rootpath("//test/qemu:stripped/init"),
        "--guest-wrapper",
        own_rootpath("//test/qemu:copied_uml_guest"),
        "--label",
        label,
        "--needs",
        "$(rootpath %s)" % (needs or own("//test/qemu:test_needs.txt")),
        "--provides",
        own_rootpath("//test/qemu:uml_provides.txt"),
    ] + (
        [
            "--provides-ext",
            own_rootpath("//test/qemu:uml_ext_provides.txt"),
        ] if time_travel == "ext" else []
    ) + expected_skips_select(
        expected_skips,
        expected_skips_asan,
        expected_skips_msan,
    ) + uml_time_travel_args(
        time_travel,
        boots,
        own_rootpath("//test/qemu:uml_time_travel_host"),
        seed,
        schedule,
        request_log,
    ) + (
        expect_args + limit_args + hang_args + coverage_args(cov_objects) +
        e2e_args + rootfs_args + append_args + scripts_args
    ) + mem_args_for(
        mem,
        asan_mem,
    ) + [
        own_rootpath(kernel),
        "$(rootpath " + initramfs + ")",
    ] + disk_args

def uml_runner_data(
        initramfs,
        time_travel = False,
        expect = None,
        rootfs = None,
        scripts = None,
        modules = None,
        cov_objects = [],
        needs = None,
        kernel = "//third_party/linux:uml_6_18"):
    """The files uml_runner_args names: a `_uml` cc_test's `data`, a
    tla_trace_test's `uml_data`."""
    return _UML_MKFS_DATA + [
        own(kernel),
        initramfs,
        own("//test/qemu:stripped/init"),
        own("//test/qemu:copied_uml_guest"),
        needs or own("//test/qemu:test_needs.txt"),
        own("//test/qemu:uml_provides.txt"),
    ] + (
        [own("//test/qemu:uml_ext_provides.txt")] if time_travel == "ext" else []
    ) + ([expect] if expect else []) + ([rootfs] if rootfs else []) + (
        [scripts] if scripts else []
    ) + (
        [modules] if modules else []
    ) + (
        [own("//test/qemu:uml_time_travel_host")] if time_travel == "ext" else []
    ) + coverage_data(cov_objects)

def uml_test_target(
        label_name,
        initramfs,
        size,
        mem,
        asan_mem,
        disks,
        tags,
        kernel_series = "the caller chooses one UML kernel",
        uml_kernel = None,
        **kwargs):
    """Declares a UML guest and its latest twin when kernel_series permits."""
    kernel = uml_kernel or "//third_party/linux:uml_6_18"
    _uml_test_target(
        label_name,
        initramfs,
        size,
        mem,
        asan_mem,
        disks,
        tags,
        kernel = kernel,
        **kwargs
    )
    if not kernel_series and not uml_kernel and not kwargs.get("trial"):
        tables = kwargs.get("tables")
        twin = uml_latest_plan(
            "//%s:%s_uml" % (native.package_name(), label_name),
            tags,
            tables.push if tables else PUSH,
        )
        _uml_test_target(
            label_name,
            initramfs,
            size,
            mem,
            asan_mem,
            disks,
            twin["tags"],
            kernel = "//third_party/linux:uml_latest",
            latest = True,
            plain_only = twin["plain_only"],
            **kwargs
        )

def _uml_test_target(
        label_name,
        initramfs,
        size,
        mem,
        asan_mem,
        disks,
        tags,
        scripts = None,
        e2e_script = None,
        rootfs = None,
        cmdline = "",
        target_compatible_with = [],
        time_travel = False,
        boots = 1,
        seed = UML_DEFAULT_SEED,
        schedule = "",
        request_log = False,
        sanitizers = False,
        expect = None,
        env = {},
        cov_objects = [],
        modules = None,
        expected_skips = {},
        expected_skips_asan = {},
        expected_skips_msan = {},
        tables = None,
        expect_hang = False,
        expect_dump = "",
        expect_bound = "",
        limit = None,
        trial = None,
        kernel = "//third_party/linux:uml_6_18",
        latest = False,
        plain_only = False):
    """`<label_name>_uml`: the guest of `label_name` on the UML kernel.

    `env` is the environment of the runner on the host: uml_runner reads
    TESTBRIDGE_TEST_ONLY from it (F1560), and refuses the DCFS_* knobs it does
    not honour.

    The same initramfs and guest/init run as under QEMU; uml_runner.cc puts
    uml_guest over /init and /bin/reboot and makes the disks as ubd files.
    A shell-driven test (`e2e_script`: dcfs_test=<script> on the command
    line, the verdict ALL-TESTS-PASSED or TEST-FAILED) may have a `rootfs`
    image, which becomes the next disk after `disks`, and `cmdline` words.

    The guest's limit is uml_runner --limit, else the one rule of
    run_qemu's (pressure_probe --guest-limit: Bazel's TEST_TIMEOUT, from
    the timeout class of test/qemu/guest_limits.bzl, less a margin). A guest that reaches it
    is asked for the state and stack of every task through its management
    console (test/qemu/uml_mconsole.h) shortly before, and the run is
    HANG-SUSPECTED, as a QEMU guest's is (sysrq_dump.h).

    Args:
        label_name: the QEMU target's name. Its rows of test_needs.txt are
            those of the label the runner is given (--label): the QEMU
            target's, or, for a time-travel test, which has none, the
            `<label_name>_uml` target's own (tools/test_needs_test.cc).
        initramfs: the initramfs label the QEMU target boots.
        size: the test's tier.
        mem: guest RAM in MiB for the plain build.
        asan_mem: guest RAM for the sanitizer builds.
        disks: the disk tuples of the QEMU target.
        tags: the QEMU target's tags.
        tables: another repository's guest_tables (guest_tables.bzl).
        scripts: the label of the archive of a shell-driven test's guest
            scripts.
        e2e_script: the guest script's basename, for a shell-driven test, or
            the path of a program in its rootfs (qemu_test's guest_binary).
        rootfs: the label of the rootfs image, for a shell-driven test.
        cmdline: extra kernel command-line words, a shell-driven test's.
        target_compatible_with: more constraints of the target.
        time_travel: run the guest with the UML kernel's `time-travel`
            (uml_runner --time-travel), or with "ext" its `time-travel=ext:`
            and its disks served by uml_time_travel_host over vhost-user
            (refusals.bzl, uml_time_travel_args).
        boots: how many times the runner boots the guest; the TT-LOG lines of
            the boots must be the same bytes (more than one needs "ext").
        seed: the seed of an "ext" guest's randomness, or None for the
            host's (uml_time_travel_args).
        schedule: the `order N before M` rules of an "ext" guest's disk
            request completions, "" for none (time_travel_schedule_refusal).
        request_log: whether the host prints a TT-REQ line per disk request
            (time_travel_request_log_refusal).
        sanitizers: the target also runs in the ASan and UBSan builds: a shell
            test's kernel command line says which sanitizer its daemon has
            (for guest/strace_lib.sh, which a C++ test does not use).
        expect: the label of the file of expected numbers, or None
            (uml_expect_args): the runner checks boot 1's measurements
            against the rows of this build.
        env: the runner's environment variables (TESTBRIDGE_TEST_ONLY).
        cov_objects: the instrumented binaries the guest runs, whose profiles
            a `bazel coverage` run of a time-travel target turns into lcov
            (coverage_args, as for the QEMU target).
        modules: the label of the archive of the modules the test declares,
            which holds no file (modules.bzl): the UML guest has none to
            load, and the archive's name is how tools/test_needs_test.cc
            reads the modules the test needs.
        expected_skips: the checks that may skip, each with its reason: the
            QEMU target's, as it passes them (expected_skips_select). The
            runner's --expected-skips= is always passed, and a run whose
            skipped checks, over all its boots, are not exactly these fails.
        expected_skips_asan: more expected skips under the ASan build only.
        expected_skips_msan: more expected skips under the MSan build only.
        expect_hang: the guest hangs on purpose (uml_runner --expect-hang): the
            run passes if it hung as meant and its dump is whole. Needs a
            `limit` over 20 s.
        expect_dump: with expect_hang, an RE2 pattern (uml_runner
            --expect-dump) that a line of the dump must match, as the tt line
            of the time-travel kernel names a task that spins on calls. No `$`
            (Bazel expands it) and no single quote.
        expect_bound: an RE2 pattern (uml_runner --expect-bound): the guest
            spins on purpose and the kernel's bound (0008) fires in it: a
            "tt-bound:" line of the console must match. Without it a firing
            fails the run. No `$` and no single quote.
        limit: the guest's limit in seconds (uml_runner --limit), or None for
            Bazel's.
        trial: the alternate runner request, or None for a regular test.
        kernel: the UML kernel.
        latest: whether it is the twin on the newest kernel.
        plain_only: whether the sanitizer and coverage builds leave it out.
    """
    refusal = expected_skips_refusal(
        "uml_test_target",
        label_name,
        expected_skips,
        expected_skips_asan,
    )
    if refusal:
        fail(refusal)
    base = label_name + "_uml"
    name = base + "_latest" if latest else base
    cc_test(
        name = trial.name if trial else name,
        exec_properties = GUEST_TEST_EXEC_PROPERTIES,
        size = size,
        timeout = "eternal" if trial else guest_timeout(
            name,
            base = base if latest else None,
            tables = tables,
        ),
        env = env,
        deps = [own("//test/qemu:uml_runner_lib")],
        data = uml_runner_data(
            initramfs,
            time_travel = time_travel,
            expect = expect,
            rootfs = rootfs,
            scripts = scripts,
            modules = modules,
            cov_objects = cov_objects,
            needs = tables.needs if tables else None,
            kernel = kernel,
        ),
        args = uml_runner_args(
            trial.needs_label if trial else "//%s:%s%s" % (
                native.package_name(),
                label_name,
                "_uml" if time_travel else "",
            ),
            initramfs,
            mem,
            asan_mem,
            disks,
            scripts = scripts,
            e2e_script = e2e_script,
            rootfs = rootfs,
            cmdline = cmdline,
            time_travel = time_travel,
            boots = boots,
            seed = seed,
            schedule = schedule,
            request_log = request_log,
            sanitizers = sanitizers,
            expect = expect,
            cov_objects = cov_objects,
            expected_skips = expected_skips,
            expected_skips_asan = expected_skips_asan,
            expected_skips_msan = expected_skips_msan,
            expect_hang = expect_hang,
            expect_dump = expect_dump,
            expect_bound = expect_bound,
            limit = limit,
            needs = tables.needs if tables else None,
            kernel = kernel,
        ),
        # Sanitizer and coverage builds change the test binary and its guest,
        # not the UML kernel. A target runs in the sanitizer builds only when
        # its test says so (`sanitizers`: the guest is told which sanitizer
        # its daemon has, as run_qemu's --cmdline does). A time-travel
        # target is the only way of its behaviour, so it runs in `bazel
        # coverage` too and ships its profiles as a QEMU guest does
        # (coverage_args); one with a QEMU target leaves the coverage to
        # that.
        target_compatible_with = _uml_compatibility(
            time_travel,
            sanitizers,
        ) + target_compatible_with + (
            PLAIN_ONLY_COMPATIBLE if plain_only else []
        ),
        tags = [
            "cpu:1",
            "resources:memory:%d" % (mem + QEMU_OVERHEAD_MB),
        ] + tags + (["manual"] if trial else []),
    )

def qemu_test(
        name,
        guest_script = None,
        guest_binary = None,
        size = None,
        timeout = None,
        disks = [],
        rootfs = None,
        mem = None,
        asan_mem = None,
        modules = [],
        kernel_failure = None,
        initramfs = None,
        helpers = {},
        rare_helpers = [],
        cov_objects = [],
        tables = None,
        power_cut = [],
        cmdline = "",
        tags = [],
        uml_tags = [],
        cpus = E2E_CPUS,
        needs = [],
        block_size = None,
        env = {},
        systemd_image = None,
        boots = 1,
        ram_disks = False,
        target_compatible_with = [],
        expected_skips = {},
        expected_skips_asan = {},
        expected_skips_msan = {},
        uml = False,
        uml_only = False,
        time_travel = False,
        time_travel_schedule = "",
        time_travel_request_log = False,
        uml_boots = 1,
        uml_sanitizers = False,
        uml_expect = None,
        sanitized = False,
        kernel = "//test/env:kernel",
        kernel_series = None,
        uml_kernel = None,
        kernel_release = False,
        keep_qemu_reason = ""):
    """Declares a QEMU end-to-end test.

    Args:
        name: the test target's name.
        kernel: label of the guest kernel (//test/env:kernel, the default).
        kernel_series: None: a test on the default kernel gets its variants
            on the others (kernel_variants.bzl). Otherwise the reason it has
            none (a native oracle, a harness self-test that starts no dcfs, a
            test about one kernel, an expensive family the CI owner sizes).
        uml_kernel: optional UML kernel label for a test that requires a
            specific build. The UML target has no series twin in this case.
        kernel_release: whether the guest is told the release of the kernel
            its target boots, as the command line word dcfs_kernel_release=
            (test/env/kernel.bzl's KERNEL_RELEASES: the base test's on the
            default kernel, each variant's on its own), for a script that
            compares `uname -r` to it (boot.sh).
        guest_script: label of the guest/*.sh script to run inside the
            guest. The guest gets it, and the scripts it needs, as an archive
            appended to the image (scripts_cpio).
        guest_binary: instead of guest_script (exactly one is given), the
            absolute path of a program that the systemd_image or the rootfs
            holds (e.g. "/usr/local/bin/deployment_systemd", laid in by a
            derived image). The path is the dcfs_test= word: guest/init does
            not look for it in /tests, and runs it, not a script, from a
            systemd unit or in the rootfs. The test has no guest script, so
            its archive holds none.
        disks: list of (device, fstype, size) tuples, e.g.
            ("vdb", "ext4", "256M"). device is a /dev/vd<letter> name
            (a virtio-blk disk) or a /dev/sd<letter> one (a SCSI disk
            behind the guest's one virtio-scsi controller, which takes one
            virtio-mmio slot for all of them: README.md, "SCSI disks");
            an ext4 tuple may have a fourth element, mke2fs options
            (e.g. "-O casefold -E encoding=utf8", no colons);
            see run_qemu for how the letter maps to QEMU drive order.
        rootfs: optional label of a Debian rootfs ext4 image (normally
            "//third_party/debian:rootfs"). When given, run_qemu
            attaches it as an extra virtio-blk disk (the next /dev/vd<letter>
            after `disks`) and passes dcfs_rootfs=/dev/vd<letter> on the
            kernel command line; guest/init then mounts it, bind-mounts
            /proc, /sys and /dev over it, copies dcfs/fhtest/testutil and
            /tests in, and chroots into it to run the test with GNU
            userspace and nfs-utils available. See guest/init's
            dcfs_rootfs= branch and third_party/debian/README.md.
        target_compatible_with: sh_test's, for a test that cannot run in some
            build configurations (step 17.1: the xfstests shards are
            incompatible with --config=asan and --config=ubsan).
        cpus: the guest's vCPUs (run_qemu --cpus; step 26.14), also the
            basis of the Bazel `cpu:` tag; a positive integer. Default
            E2E_CPUS (1); pass 2 for a
            test that two make measurably faster or whose behaviour may
            differ on one.
        needs: what the test needs of its environment, from NEEDS in
            refusals.bzl (["smp"]): "smp" says the test needs two vCPUs
            running at the same time (race tests require KVM), so the macro
            tags it `no-remote-exec` and `needs-smp` and refuses cpus below 2.
        block_size: the logical and physical block size, in bytes, of the
            virtio-blk disks of `disks` (run_qemu $DCFS_BLOCK_SIZE), which a
            guest reads as the disk's direct I/O alignment; None leaves
            QEMU's 512. Refused unless every disk is btrfs, and with `uml`
            and `ram_disks` (block_size_refusal).
        env: more environment variables of the QEMU target's test action
            (noisy_kernel_test's DCFS_NOISY=1); not the `_uml` target's.
        mem: guest RAM in MiB for the plain build (run_qemu's --mem;
            default E2E_MEM), also the basis of the Bazel resource tag.
        asan_mem: guest RAM in MiB for --config=asan/ubsan builds (default:
            E2E_ASAN_MEM, or mem if that is larger). Not below `mem`, given
            or default (mem_refusal).
        modules: kernel modules this test needs beyond the defaults (fuse,
            and virtio_blk plus the filesystem modules of `disks` and
            `rootfs`), e.g. ["nfsd", "nfsv4"]; the guest loads them with
            their dependencies before the test runs (modules.bzl,
            third_party/linux/README.md).
        kernel_failure: None (the default: a kernel oops, BUG, WARNING or
            panic in the serial log fails the run) or "expected" (step 23.7):
            run_qemu --expect-kernel-failure <guest script>, for the one
            test whose guest script reproduces a kernel bug as a DISABLED_
            check (casefold_tune_oops_test). The oops is tolerated only
            if the guest reports it as "would FAIL (kernel: ...)"; the
            verdict follows its other checks.
        initramfs: the guest's image, one of guest_initramfs
            (guest_initramfs.bzl) with the caller's programs; None for
            :initramfs, which has none.
        helpers: more programs of /bin, name to label, that the guest's scripts
            run and few others do. They come in the archive of the scripts,
            so that the image and the other guests stay as they are.
        rare_helpers: the names of all programs that a guest gets as `helpers`:
            the build fails if the scripts name one that `helpers` lacks.
        cov_objects: instrumented binaries of the image and the root file
            system that the guest runs, for `bazel coverage`.
        tables: another repository's guest_tables (guest_tables.bzl).
        power_cut: list of scenario names (step 11.2): instead of one boot,
            run_qemu --power-cut boots the guest twice per scenario over
            the same disk images, killing QEMU at the cut the first time (a
            real power loss) and giving the second boot's verdict; the guest
            script reads dcfs_cut=kill, dcfs_scenario= and dcfs_boot= from
            its kernel command line (guest/fault_power.sh).
        expected_skips: the guest checks that may print "TEST <name> SKIP",
            each with the reason it is allowed (a string that must not be
            empty): run_qemu --expected-skips, always passed. A run whose
            skipped checks are not exactly these fails. A name is not empty,
            has no comma or white space and does not start with "?" (a
            reason that starts "may pass: " marks a may-pass name).
        expected_skips_asan: more expected skips under the ASan build only
            (a select(), as asan_mem is), a name not also in expected_skips.
        expected_skips_msan: the same for the MSan build.
        cmdline: extra words for the guest's kernel command line (run_qemu
            --cmdline), which the guest script reads from /proc/cmdline.
        systemd_image: optional label of a released Debian cloud image
            (normally "//third_party/debian_cloud:image", step 15.6) to boot
            with systemd as PID 1: run_qemu --systemd-image puts an
            overlay of it on a virtio disk and names its root partition as
            dcfs_systemd= on the kernel command line, and guest/init
            switches into it, with dcfs and the test installed, instead of
            running the guest script itself (the script runs from a oneshot
            unit). See third_party/debian_cloud/README.md. Not with
            `rootfs` (qemu_test_refusal).
        boots: how many times the guest boots over the same disks
            (run_qemu --boots; the guest script reads dcfs_boot= and
            dcfs_boots= from its kernel command line and reboots itself
            between the boots). Default 1; 1 or more, and more than one not
            with power_cut (qemu_test_refusal).
        ram_disks: back `disks` with the guest's RAM instead of image files on
            the host (step 26.17; run_qemu --ram-disks): guest/init makes
            each a loop device over a sparse tmpfs file, formats it with the
            same mkfs tools and names it /dev/<device>, before the
            guest script starts. For the tests whose subject is what
            device-mapper and the filesystem do (fault injection, freezes,
            ACE sequences, recovery), where the host disk adds only latency.
            The guest then needs RAM for what the disks hold (the touched
            blocks, and the page cache over them): set `mem` from a
            measurement. Not with power_cut or boots (the disks must outlive
            the guest), rootfs or systemd_image, and the disks carry no mkfs
            options, and no disk is named vda (the coverage disk's) or is
            a SCSI disk (sd<letter>). Adds the `loop` module.
        tags: extra sh_test tags, e.g. ["manual"] for a test that only runs
            when asked for by name (step 11.2b: stress_random_test).
        size: required sh_test size, the test's tier: "small" (run
            constantly), "medium" (presubmit), "large"/"enormous" (CI).
            See README.md's "Test tiers".
        timeout: refused: the class is the test's entry in GUEST_LIMITS.
        uml_only: the QEMU target is the row-bearer of test_needs.txt and is
            never run: it is incompatible with every platform, so naming it
            fails at once and a wildcard skips it. For a case that cannot
            finish in a QEMU guest (needs uml = True: the `_uml` target is
            what runs).
        uml: also declare `<name>_uml`, the same guest on the User-Mode Linux
            kernel (uml_runner.cc; test/qemu/README.md). What the runner does
            not carry is refused (uml_qemu_test_refusal): more than one vCPU,
            `needs`, kernel_failure, power_cut, boots, ram_disks,
            systemd_image, SCSI disks and a cmdline with a
            quote. Honoured: guest_script, size, tags, disks, rootfs, mem,
            asan_mem, cmdline, initramfs and target_compatible_with; `modules` are the guest's `module_<name>`
            rows of test_needs.txt, which the runner checks against
            uml_provides.txt.
        time_travel: a UML-only test: declares `<name>_uml` and no QEMU
            target, and runs the guest with the UML kernel's `time-travel`
            (uml_runner --time-travel, which refuses a test with a
            real_time row). Needs `uml = True` (time_travel_refusal). A test
            that waits on events, never on a time bound (test/qemu/README.md,
            "A UML guest with time travel").
        time_travel_schedule: with time_travel = "ext", the order the
            guest's disk requests complete in, as `order N before M` rules
            (N and M number the requests since boot from 0; separate rules
            with ";"): request N completes before request M, which waits for
            it. Each schedule is its own target and cache key. Refused with
            any other time_travel (time_travel_schedule_refusal).
        time_travel_request_log: with time_travel = "ext", the host prints
            one `TT-REQ` line per disk request to the test's standard
            error (read it with `--test_output=all`); see test/qemu/README.md,
            "The request log". Default off. Refused with any other
            time_travel (time_travel_request_log_refusal).
        uml_boots: with time_travel = "ext" and time_travel_request_log, how
            many times the UML guest is booted (the oracle of
            guest/stress.sh's determinism: one target, not a mode of every
            test). The boots' TT-REQ lines, less their boot numbers, must be
            the same bytes (uml_boots_refusal, uml_shell_boots_refusal).
        uml_expect: the label of a file of expected numbers (rows of
            `<set> | <step> | <metric> | <value>`, sets plain, cost and max;
            see the README), which the runner compares with boot 1's
            TT-LOG lines, request totals and COST-DAEMON counts (the boots
            must agree on the first two, not the last); a file with no cost
            rows fails the target. Needs
            time_travel_request_log and uml_boots of 2 or more (the runner
            refuses otherwise); see test/qemu/README.md, "Expected numbers".
        uml_sanitizers: the UML target runs in the sanitizer builds too
            (--config=asan, ubsan, msan and tsan; its guest gets
            dcfs_sanitizer=, as a QEMU guest does), which the other UML
            targets do not yet. Needs `uml = True` (uml_sanitizers_refusal).
        sanitized: the programs of `initramfs` are built under ASan and UBSan
            whatever --config the invocation has (its other binaries are not):
            the guest gets the ASan build's memory and dcfs_sanitizer=asan.
            Not with `uml` (sanitized_refusal).
        keep_qemu_reason: reason to keep QEMU under an opted-in guest idle
            policy, for example a check of a real kernel device.
    """
    series = plan_kernel_series(
        name,
        kernel,
        tags,
        kernel_series,
        native.package_name(),
        tables,
    )
    variants = series["variants"]
    trial = guest_trial(name, uml, time_travel, not uml_only, kernel, variants)
    if trial:
        uml = trial.uml
        time_travel = "ext" if uml else False
        if uml and env:
            refusal = guest_trial_refusal(
                name,
                "uml = True does not support env yet",
            )
            fail(refusal)
        if not uml:
            if uml_expect:
                refusal = guest_trial_refusal(
                    name,
                    "QEMU cannot check the UML expectations",
                )
                fail(refusal)
            uml_only = False
            uml_sanitizers = False

    refusal = sanitized_refusal(name, sanitized, uml)
    if refusal:
        fail(refusal)
    refusal = qemu_test_refusal(
        name,
        size,
        timeout,
        kernel_failure,
        systemd_image,
        rootfs,
        boots,
        power_cut,
        ram_disks,
        mem,
        disks,
        guest_script,
        guest_binary,
    )
    if refusal:
        fail(refusal)
    refusal = block_size_refusal("qemu_test", name, block_size, disks, uml, ram_disks)
    if refusal:
        fail(refusal)
    refusal = cpus_refusal("qemu_test", name, cpus)
    if refusal:
        fail(refusal)
    refusal = time_travel_refusal(name, uml, time_travel, "qemu_test")
    if refusal:
        fail(refusal)
    refusal = time_travel_schedule_refusal(name, time_travel, time_travel_schedule, "qemu_test")
    if refusal:
        fail(refusal)
    refusal = time_travel_request_log_refusal(name, time_travel, time_travel_request_log, "qemu_test")
    if refusal:
        fail(refusal)
    refusal = uml_boots_refusal(name, time_travel, uml_boots, "qemu_test")
    if refusal:
        fail(refusal)
    refusal = uml_shell_boots_refusal(name, uml_boots, time_travel_request_log)
    if refusal:
        fail(refusal)
    refusal = uml_sanitizers_refusal(name, uml, uml_sanitizers)
    if refusal:
        fail(refusal)
    refusal = needs_refusal("qemu_test", name, needs, cpus)
    if refusal:
        fail(refusal)
    refusal = device_refusal(
        "//%s:%s" % (native.package_name(), name),
        virtio_devices(disks, ram_disks, rootfs, systemd_image, None),
        KNOWN_OVER_LIMIT,
    )
    if refusal:
        fail(refusal)
    refusal = uml_only_refusal(name, uml_only, uml)
    if refusal:
        fail(refusal)
    if uml:
        refusal = uml_qemu_test_refusal(
            name,
            cpus,
            needs,
            kernel_failure,
            power_cut,
            boots,
            ram_disks,
            systemd_image,
            cmdline,
            disks,
        )
        if refusal:
            fail(refusal)

    # A disk-spec with mke2fs options has spaces: Bazel shell-tokenizes `args`.
    disk_args = ["'" + ":".join(d) + "'" if len(d) > 3 else ":".join(d) for d in disks]
    guest_script_basename = guest_script.split("/")[-1] if guest_script else ""

    # What run_qemu passes as dcfs_test=: the script's name, or the path
    # of the image's binary.
    test_word = guest_binary or guest_script_basename
    refusal = expected_skips_refusal("qemu_test", name, expected_skips, expected_skips_asan)
    if refusal:
        fail(refusal)

    kernel_failure_args = ["--expect-kernel-failure", test_word] if kernel_failure else []
    power_cut_args = ["--power-cut", ",".join(power_cut)] if power_cut else []
    power_cut_args += ["--cmdline", "'" + cmdline + "'"] if cmdline else []

    ram_disks_data = [own("//test/qemu:fstools_cpio")] if ram_disks else []
    ram_disks_args = ["--ram-disks", own_location("//test/qemu:fstools_cpio")] if ram_disks else []
    systemd_data = [systemd_image, own("//test/env:qemu_img")] if systemd_image else []
    systemd_args = [
        "--systemd-image",
        "$(location " + systemd_image + ")",
        "--qemu-img",
        own_location("//test/env:qemu_img"),
    ] if systemd_image else []
    boots_args = ["--boots", str(boots)] if boots > 1 else []

    rootfs_data = [rootfs] if rootfs else []
    rootfs_args = ["--rootfs", "$(location " + rootfs + ")"] if rootfs else []

    # The test kernel is our own build (//test/env:kernel), every driver built
    # in: the archive of the modules this test declares holds no file
    # (modules.bzl), and names them for the needs check.
    modules_archive = modules_cpio(test_modules(disks, modules + (["loop"] if ram_disks else []), rootfs != None or systemd_image != None))
    scripts_archive = scripts_cpio(
        guest_script_basename,
        helpers,
        rare_helpers,
    )

    # Step 4.4: the Debian QEMU and qboot ROM, passed explicitly --
    # run_qemu does no host lookup of its own. See run_qemu's usage
    # comment and test/qemu/README.md.
    qemu_data = [
        own("//test/env:qemu_system"),
        own("//test/env:qboot"),
        # R3 (L5): the pinned mkfs tools for the scratch disks.
        own("//test/env:mkfs_btrfs"),
        own("//test/env:mke2fs"),
        own("//third_party/e2fsprogs:mke2fs.conf"),
        own("//test/env:mkfs_xfs"),
        own("//test/qemu:pressure_probe_of_a_test"),
    ]
    qemu_args = [
        "--mke2fs",
        own_location("//test/env:mke2fs"),
        "--mke2fs-conf",
        own_location("//third_party/e2fsprogs:mke2fs.conf"),
        "--mkfs-xfs",
        own_location("//test/env:mkfs_xfs"),
        "--cmdline",
        XFS_MKFS_WORD,
        "--mkfs-btrfs",
        own_location("//test/env:mkfs_btrfs"),
        "--qemu",
        own_location("//test/env:qemu_system"),
        "--qboot",
        own_location("//test/env:qboot"),
    ]

    mem, asan_mem = resolve_mem(mem, asan_mem, E2E_MEM, E2E_ASAN_MEM)
    mem_args = mem_args_for(mem, asan_mem)
    sanitizer_cmdline = sanitizer_args()
    if sanitized:
        mem = asan_mem
        mem_args = ["--mem", str(asan_mem)]
        sanitizer_cmdline = ["--cmdline", "dcfs_sanitizer=asan"]
    resource_tags = ["cpu:%d" % cpus, "resources:memory:%d" % (mem + QEMU_OVERHEAD_MB)]

    # A test that needs two vCPUs running at the same time stays on KVM:
    # race tests require it (test/qemu/README.md, "Under --config=remote").
    # The marker tag needs-smp lets //tools:no_remote_exec_budgets_test check
    # that every test that declares the need carries the other tag.
    concurrency_tags = []
    if "smp" in needs:
        concurrency_tags = ["needs-smp"]
        if "no-remote-exec" not in tags:
            concurrency_tags.append("no-remote-exec")

    initramfs = initramfs or own("//test/qemu:initramfs")
    cov_objects = e2e_coverage_objects() + cov_objects
    block_size_env = {"DCFS_BLOCK_SIZE": str(block_size)} if block_size else {}
    targets = qemu_test_targets(uml, time_travel)
    if targets["uml"]:
        uml_test_target(
            name,
            initramfs,
            size,
            mem,
            asan_mem,
            disks,
            tags + uml_tags,
            kernel_series = kernel_series,
            uml_kernel = uml_kernel,
            tables = tables,
            scripts = scripts_archive,
            e2e_script = test_word,
            rootfs = rootfs,
            cmdline = cmdline,
            target_compatible_with = target_compatible_with,
            time_travel = time_travel,
            schedule = time_travel_schedule,
            request_log = time_travel_request_log,
            boots = uml_boots,
            sanitizers = uml_sanitizers,
            expect = uml_expect,
            cov_objects = cov_objects,
            modules = modules_archive,
            expected_skips = expected_skips,
            expected_skips_asan = expected_skips_asan,
            expected_skips_msan = expected_skips_msan,
            trial = trial,
        )
    if not targets["qemu"]:
        return

    # The test, then its variants on the other kernels (kernel_variants.bzl):
    # the same image and script, another kernel.
    kernel_targets = [{
        "name": name,
        "kernel": kernel,
        "tags": series["tags"],
        "target_compatible_with": [],
        "base": None,
        "release": KERNEL_RELEASE,
    }] + [dict(variant, base = name) for variant in variants]
    if trial:
        kernel_targets = [dict(
            kernel_targets[0],
            name = trial.name,
            tags = tags + ["manual"],
        )]
    idle_policy = not uml_only and tables and getattr(
        tables,
        "refuse_idle_qemu",
        False,
    )
    for target in kernel_targets:
        if idle_policy and not guest_trial_original(target["name"]):
            uml_problem = (
                uml_qemu_test_refusal(
                    name,
                    cpus,
                    needs,
                    kernel_failure,
                    power_cut,
                    boots,
                    ram_disks,
                    systemd_image,
                    cmdline,
                    [],  # Migration can rename the disks.
                ) or
                kernel_refusal(name, target["kernel"], True) or
                block_size_refusal(
                    "qemu_test",
                    name,
                    block_size,
                    disks,
                    True,
                    ram_disks,
                ) or
                sanitized_refusal(name, sanitized, True) or
                uml_ext_disk_refusal(name, disks, rootfs)
            )
            enforce_guest_idle(
                target["name"],
                tables,
                boots == 1,
                time_travel,
                uml_problem or env,
                keep_qemu_reason,
            )
        release_args = []
        if kernel_release:
            release_args = ["--cmdline", "dcfs_kernel_release=" + target["release"]]
        host_sh_test(
            name = target["name"],
            exec_properties = GUEST_TEST_EXEC_PROPERTIES,
            srcs = [own("//test/qemu:run_qemu_of_a_test")],
            data = [
                own(target["kernel"]),
                modules_archive,
                scripts_archive,
            ] + qemu_data + [
                initramfs,
            ] + ([guest_script] if guest_script else []) + rootfs_data + systemd_data + ram_disks_data + coverage_data(cov_objects),
            args = qemu_args + ["--cpus", str(cpus)] + coverage_args(cov_objects) + kernel_failure_args + power_cut_args + expected_skips_select(expected_skips, expected_skips_asan, expected_skips_msan) + boots_args + rootfs_args + systemd_args + ram_disks_args + mem_args + sanitizer_cmdline + release_args + [
                "--modules",
                "$(location " + modules_archive + ")",
                "--scripts",
                "$(location " + scripts_archive + ")",
                own_location(target["kernel"]),
                "$(location " + initramfs + ")",
                test_word,
            ] + disk_args,
            tags = [
                "e2e",
            ] + resource_tags + target["tags"] + concurrency_tags,
            env = dict({
                "DCFS_PRESSURE_PROBE": own_rootpath("//test/qemu:pressure_probe_of_a_test"),
            }, **dict(block_size_env, **env)),
            size = size,
            timeout = "eternal" if trial else guest_timeout(
                target["name"],
                target["base"],
                tables,
            ),
            # uml_only: no platform runs the QEMU target, so a by-name run
            # fails at once ("incompatible") and a wildcard skips it; the UML
            # guest below keeps the caller's constraints.
            target_compatible_with = (
                target_compatible_with + target["target_compatible_with"] +
                ([own("@platforms//:incompatible")] if uml_only else [])
            ),
        )
