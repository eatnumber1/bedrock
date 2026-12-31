# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""qemu_cc_test(name, srcs, deps, ...): a dcfs unit test that runs inside a
QEMU guest, root, on the project's own kernel.

PROJECT DECISION: dcfs requires root (real open_by_handle_at,
FS_IOC_GETFSUUID, etc.), so there is no host-side test execution -- every
test, including plain unit tests, boots a minimal kernel
(//test/env:kernel) under the Debian QEMU
(//test/env:qemu_system, step 4.4; see test/qemu/README.md
for the boot-time budget this depends on) and runs as root inside it. This
is the replacement for a plain cc_test.

Builds:
  - `<name>_bin`: a testonly cc_binary from `srcs`/`deps`, statically
    linked (see the fully_static_link note below).
  - `<name>.cpio.gz`: a per-test initramfs (make_guest_image.cc) with
    busybox, guest/init, the test binary at /test/run, any `data` files
    under /test/data/ (relative paths preserved), a /test/args file
    holding `args` (space-joined; guest/init runs `/test/run $(cat
    /test/args)`), and -- if `disks` is given -- a /test/disk0 marker so
    guest/init mounts the first disk at /tmp/test_tmpdir instead of
    tmpfs.
  - `<name>`: a host_sh_test (host_sh.bzl) running run_qemu
    --unit, which passes iff the serial log's last DCFS-TEST-EXIT= line is =0.

fully_static_link: normal builds link `<name>_bin` fully statically (no
dynamic loader in the initramfs). glibc cannot be fully statically linked
with ASan (or UBSan's runtime, which has the same problem in practice), so
under `--config=asan`/`--config=ubsan` (detected via the sanitizer
config_settings below, set by --//tools/build_settings:sanitizer=... in .bazelrc)
the binary is linked dynamically instead, and make_guest_image copies its
shared libraries and the ELF interpreter from the toolchain's glibc sysroot
(step 7.1b: the host's libraries are not used) into the initramfs at their
sysroot paths, so the dynamic loader finds them with no rpath surgery.
"""

load("@rules_cc//cc:defs.bzl", "cc_binary")
load("//test/qemu:coverage.bzl", "coverage_args", "coverage_data")
load("//test/qemu:device_limit.bzl", "KNOWN_OVER_LIMIT")
load("//test/qemu:guest_daemon.bzl", "guest_daemon")
load("//test/qemu:guest_limits.bzl", "enforce_guest_idle", "guest_timeout")
load("//test/qemu:guest_snapshot.bzl", "UNIT_MEM", "unit_images")
load("//test/qemu:guest_trial.bzl", "guest_trial", "guest_trial_original")
load("//test/qemu:host_sh.bzl", "host_sh_test")
load("//test/qemu:kernel_variants.bzl", plan_kernel_series = "kernel_series")
load("//test/qemu:labels.bzl", "own", "own_location", "own_rootpath")
load("//test/qemu:modules.bzl", "modules_cpio", "test_modules")
load("//test/qemu:optimized.bzl", "optimized_binary")
load(
    "//test/qemu:qemu_test.bzl",
    "GUEST_TEST_EXEC_PROPERTIES",
    "QEMU_OVERHEAD_MB",
    "expected_skips_select",
    "mem_args_for",
    "resolve_mem",
    "sanitizer_args",
    "uml_test_target",
)
load(
    "//test/qemu:refusals.bzl",
    "UML_DEFAULT_SEED",
    "block_size_refusal",
    "cc_kernel_failure_refusal",
    "cpus_refusal",
    "device_refusal",
    "expect_hang_refusal",
    "expected_skips_refusal",
    "guest_trial_refusal",
    "kernel_refusal",
    "needs_refusal",
    "power_cut_refusal",
    "qemu_cc_test_refusal",
    "shard_refusal",
    "time_travel_refusal",
    "time_travel_request_log_refusal",
    "time_travel_schedule_refusal",
    "uml_boots_refusal",
    "uml_ext_disk_refusal",
    "uml_refusal",
    "uml_sanitizers_refusal",
    "uml_seed_refusal",
    "virtio_devices",
)
load("//test/qemu:unit_initramfs.bzl", "unit_initramfs")
load("//test/qemu:unsanitized.bzl", "unsanitized")
load("//test/qemu:xfs_mkfs_options.bzl", "XFS_MKFS_WORD")

# Keep the full ASan quarantine and budget its resident shadow, not the huge
# virtual mapping. README.md "Sanitizer memory budget" derives these from
# pinned runtime help, current images and the additional dcfs process.
UNIT_ASAN_MEM = 640
UNIT_PROGRAM_ASAN_MEM = 960

def qemu_cc_test(
        name,
        srcs,
        deps = [],
        data = [],
        args = [],
        disks = [],
        size = None,
        timeout = None,
        tags = [],
        mem = None,
        asan_mem = None,
        modules = [],
        programs = {},
        tables = None,
        dmsetup = False,
        strace = False,
        cov_objects = [],
        env = {},
        flight_check = None,
        flight_recorder = None,
        kill_on = None,
        power_cut = [],
        kernel_failure = None,
        expect_hang = False,
        expect_dump = "",
        expect_bound = "",
        expect_deadlock = False,
        no_sampler_fusectl = False,
        cpus = 1,
        block_size = None,
        needs = [],
        rootfs = None,
        uml = False,
        uml_sanitizers = False,
        time_travel = False,
        optimized = False,
        time_travel_schedule = "",
        time_travel_request_log = False,
        uml_boots = 1,
        uml_seed = UML_DEFAULT_SEED,
        uml_expect = None,
        expected_skips = {},
        expected_skips_asan = {},
        expected_skips_msan = {},
        shard_count = None,
        kernel = "//test/env:kernel",
        kernel_series = None,
        uml_kernel = None,
        keep_qemu_reason = "",
        **kwargs):
    """Declares a dcfs unit test that boots the QEMU guest to run it.

    Args:
        name: the test target's name.
        srcs: cc_binary srcs for the test.
        deps: cc_binary deps for the test.
        data: source files installed under /test/data/ in the guest
            (TEST_SRCDIR), relative paths preserved (same-package labels
            only).
        args: command-line arguments for the test binary, written to
            /test/args (space-joined) and word-split by guest/init.
        disks: optional list of (device, fstype, size) tuples (fstype "raw":
            an unformatted disk that nothing mounts, for a UML guest; its
            image is a sparse file of the size), e.g.
            [("vdb", "ext4", "64M")]; the first one is mounted at
            /tmp/test_tmpdir (so TEST_TMPDIR is a real disk instead of
            tmpfs) by guest/init. See run_qemu for the device-letter
            convention (sd<letter> names a SCSI disk).
        size: required sh_test size, the test's tier (small, medium,
            large, enormous; see test/qemu/README.md "Test tiers").
        timeout: refused: the class is the test's entry in GUEST_LIMITS.
        tags: extra tags, in addition to the ones this macro always sets.
        mem: guest RAM in MiB for the plain build (default UNIT_MEM), also the
            basis of the Bazel resource tag.
        asan_mem: guest RAM in MiB for --config=asan/ubsan builds (default
            UNIT_PROGRAM_ASAN_MEM with `programs`, otherwise UNIT_ASAN_MEM, or
            mem if that is larger).
        modules: kernel modules the test needs beyond the defaults (fuse,
            and virtio_blk plus the filesystem modules of `disks`, and
            virtio_scsi and sd_mod for an sd<letter> disk); see qemu_test.bzl.
        programs: programs that the test runs, such as the daemon of the file
            system it tests: name to label. guest/init has each at
            /test/data/<name>, without its debug sections (guest_daemon.bzl;
            the target is <test>_<name>), its memory is in the MEM line, and
            `bazel coverage` counts it.
        tables: another repository's guest_tables (guest_tables.bzl).
        dmsetup: put /usr/sbin/dmsetup, libdevmapper and glibc in the guest,
            at their Debian paths, for a test that wraps a disk
            (test/qemu/guest/fault_disk.h; the target also needs
            modules = ["dm_flakey"]).
        strace: put /usr/bin/strace and glibc in the guest, at their Debian
            paths, for a test that traces a program.
        cov_objects: instrumented binaries of `data` that the test runs, so
            that `bazel coverage` reads their profiles too (the test binary
            always is, and `programs` are).
        env: environment variables of the test run on the host, so of
            run_qemu (e.g. DCFS_FORCE_TCG=1 to boot under TCG).
        flight_check: label of a host binary (the flight recorder's channel
            test, S1.1): the guest gets a virtio console whose file run_qemu
            passes to it after QEMU exits, and a failing check fails the run.
            The device takes one of the microvm's four virtio-mmio slots.
        flight_recorder: what the flight recorder that guest/init starts in a
            guest with the virtio console (flight_check) does: unset, it
            records (test/qemu/guest/flight_recorder.cc); "off", none is
            started (the channel tests, which send their own bytes through the
            port); "fail", it fails at once, to show that it does not change
            the verdict (the kernel command-line word dcfs_flight_recorder).
        kill_on: one word the guest prints on a line of its own (run_qemu
            --kill-on; Bazel splits args on spaces): QEMU is killed with
            SIGKILL when it is read, as in a power cut, and the run passes
            if QEMU died of the kill and no TEST line failed before it (a
            gtest EXPECT failure is not a TEST line, so the checks before
            the marker must be ASSERTs); the flight_check still runs on what
            the channel kept.
        power_cut: names of tests of the binary: instead of one boot,
            run_qemu --power-cut boots the guest twice for each, over the same
            disks. The first boot runs the test with the marker line
            DCFS-POWER-CUT-NOW in it, at which QEMU is killed, and the second
            its checks. The binary reads the kernel words dcfs_scenario (the
            name) and dcfs_boot (guest/power_cut_boots_test.cc). Refused with
            kill_on and uml.
        kernel_failure: "expected" for a test that reproduces a kernel bug, as
            qemu_test has it: an oops is tolerated if the guest says "would
            FAIL (kernel: ...)". Not with uml.
        expect_hang: the guest hangs on purpose (DCFS_EXPECT_HANG for
            pressure_probe --failed-status; set env TIMEOUT, over 20 s, to
            its limit): the run passes if the time limit passed (run_qemu's
            `timed-out`), the kernel's dump of the guest's tasks came after it,
            and the log as of the limit has the test's gtest line and no
            kernel failure or dcfs invariant violation. With `uml`, the same
            of the `<name>_uml` target, whose limit is that TIMEOUT too
            (uml_runner --limit --expect-hang; the dump comes through the
            guest's management console, uml_mconsole.h). Refused with kill_on,
            and with a TIMEOUT of 20 s or less (expect_hang_refusal): such a
            boot has no dump.
        expect_dump: with expect_hang, an RE2 pattern a line of the `<name>_uml`
            target's dump must match (uml_runner --expect-dump; the QEMU
            target's dump is not checked): what the test says the kernel
            names, e.g. the task that spins. No `$` (Bazel expands it), no
            single quote.
        expect_bound: with `uml`, an RE2 pattern for the `<name>_uml`
            target (uml_runner --expect-bound): the guest spins on purpose
            and the kernel's bound (third_party/linux/0008) fires: a
            "tt-bound:" line of its console must match. A guest not so
            declared fails when the bound fires. No `$`, no single quote.
        expect_deadlock: the guest deadlocks on purpose (DCFS_EXPECT_DEADLOCK):
            the run passes if the guest's detector (guest/deadlock.h) found the
            deadlock and said so before the guest ended, in the QEMU target
            (pressure_probe --failed-status) and in the UML one (uml_runner).
        no_sampler_fusectl: the guest's memory sampler never mounts fusectl
            (kernel word dcfs_no_sampler_fusectl=1, which the sampler reads);
            by default it mounts it at its start,
            so that every guest begins with the same fusectl state. For a test
            that needs no other holder of fusectl. The QEMU target's only.
        block_size: the logical and physical block size, in bytes, of the
            virtio-blk disks of `disks` (run_qemu $DCFS_BLOCK_SIZE), which a
            guest reads as the disk's direct I/O alignment; None leaves
            QEMU's 512. Refused unless every disk is btrfs, and with `uml`
            (block_size_refusal).
        cpus: the guest's vCPU count (run_qemu --cpus; the test's
            `cpu:N` tag reserves as many host CPUs). The flight recorder's
            per-CPU page test needs two.
        needs: same as qemu_test's: "smp" tags the test `no-remote-exec` and
            `needs-smp` and requires cpus of at least 2.
        rootfs: optional label of an ext4 image (//test/qemu:sqlite_rootfs):
            run_qemu attaches a copy of it as the disk after `disks` and
            names it on the kernel command line as dcfs_rootfs=/dev/vd<letter>
            (guest/init does not mount it in --unit mode; the test does, as
            sqlite_guest_test.cc does).
        uml: also declare `<name>_uml`, the same test binary in the same
            initramfs on the User-Mode Linux kernel (uml_runner.cc). The
            runner refuses a test whose rows in test_needs.txt name a need
            that uml_provides.txt lacks, and one run with a DCFS_FORCE_CPUS,
            DCFS_MEM or DCFS_WALFRAMES knob set. Both runners pass decimal
            DCFS_SEED as workload_seed=. UML honours DCFS_NOISY=1 as a
            kernel word and keeps its single CPU. Refused with cpus above
            1, flight_check, kill_on, env or flight_recorder
            (uml_refusal); not built under a sanitizer (but see
            uml_sanitizers) or coverage (so `cov_objects` has nothing to
            carry). `modules` are checked, not
            refused: each is a module_<name> row of test_needs.txt, which the
            runner holds to uml_provides.txt.
        uml_sanitizers: same as qemu_test's.
        time_travel: a UML-only test: declares `<name>_uml` and no QEMU
            target, and runs the guest with the UML kernel's `time-travel`
            (uml_runner --time-travel, which refuses a test with a real_time
            row). The test binary gets the argument `--time-travel` so that
            it fails, and does not skip, when the guest lacks the word.
            Needs `uml = True` (time_travel_refusal). "ext" instead of True
            runs the guest with `time-travel=ext:` and its disks (up to
            five with the rootfs image, named vda, vdb, ... in order; one
            unformatted vda when there are none) served in virtual time by
            uml_time_travel_host.
        optimized: the guest runs the test binary built with `-c opt` (the
            release's code), whatever the invocation (optimized.bzl).
        time_travel_schedule: with time_travel = "ext", the order the
            guest's disk requests complete in, as `order N before M` rules
            (";" between rules): request N, counted from boot from 0 across
            all disks, completes before request M. Each schedule is its own
            target (time_travel_schedule_refusal). A `cut` rule
            (request_schedule.h, PowerCut) needs uml_boots = 2: the first
            boot is cut, and the second starts from the images it left, with
            no schedule and the kernel word dcfs_after_cut (cut_boot.h), and
            needs a uml_seed (a cut boot's logs are not compared). A string,
            with no quote (the runner quotes it).
        time_travel_request_log: with time_travel = "ext", the host prints
            one `TT-REQ` line per disk request to the test's standard error
            (`--test_output=all`; test/qemu/README.md, "The request log").
            Default off (time_travel_request_log_refusal).
        uml_boots: how many times the UML guest is booted (more than one
            needs time_travel = "ext"): the `TT-LOG` lines it prints must be
            the same bytes in every boot (uml_boots_refusal).
        uml_seed: the seed of a time_travel = "ext" guest's randomness (the
            kernel's `dcfs_seed=`, hexadecimal): every boot of a target and
            every target of the same seed gets the same random bytes. None
            leaves the host's in, and the runner then fails a target whose
            `uml_boots` boots agree (uml_seed_refusal): None, and any seed but
            the default, need time_travel = "ext", and None needs uml_boots
            of 2 or more.
        uml_expect: same as qemu_test's: the label of a file of expected
            numbers, which uml_runner holds boot 1 to.
        expected_skips: the checks that may skip, each with its reason (a
            string that must not be empty): a guest check's name, or a gtest
            test's `Suite.Test` as gtest prints it. run_qemu
            --expected-skips, always passed; a run whose skipped checks are
            not exactly these fails.
        expected_skips_asan: more expected skips under the ASan build only.
        expected_skips_msan: more expected skips under the MSan build only.
        shard_count: run the test as that many Bazel shards, in guests of
            their own at once. run_qemu touches TEST_SHARD_STATUS_FILE
            and gives the guest GTEST_TOTAL_SHARDS and GTEST_SHARD_INDEX,
            so gtest runs its share of the cases; a shard with none passes,
            and its verdict and COST line name the shard. Expected skips are
            compared for the cases the shard ran. An integer of 2 or more;
            not with uml = True (shard_refusal). None
            (the default): one run of every case.
        kernel_series: None: a test on the default kernel gets its variants
            on the others (kernel_variants.bzl). Otherwise the reason it
            has none (a native oracle, a harness self-test that starts no
            dcfs, a test about one kernel, a test that declares its own).
        kernel: label of the guest kernel (//test/env:kernel, the default,
            or //test/env:kernel_no_nfs for a test that needs a guest with
            no NFS client). With uml = True a custom QEMU kernel requires
            an explicit UML kernel (kernel_refusal).
        uml_kernel: optional UML kernel label for a test that requires a
            specific build. The UML target has no series twin in this case.
        keep_qemu_reason: reason to keep QEMU under an opted-in guest idle
            policy, for example a check of a real kernel device.
        **kwargs: forwarded to the underlying cc_binary (e.g. extra
            copts).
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
    trial = guest_trial(name, uml, time_travel, True, kernel, variants)
    if trial:
        uml = trial.uml
        time_travel = "ext" if uml else False
        if not uml:
            if uml_expect or expect_bound or expect_dump:
                refusal = guest_trial_refusal(
                    name,
                    "QEMU cannot check the UML expectations",
                )
                fail(refusal)
            uml_sanitizers = False

    refusal = qemu_cc_test_refusal(name, size, timeout)
    if refusal:
        fail(refusal)
    refusal = expected_skips_refusal("qemu_cc_test", name, expected_skips, expected_skips_asan)
    if refusal:
        fail(refusal)
    refusal = cpus_refusal("qemu_cc_test", name, cpus)
    if refusal:
        fail(refusal)
    refusal = shard_refusal(name, shard_count, uml)
    if refusal:
        fail(refusal)
    refusal = kernel_refusal(name, kernel, uml and not uml_kernel)
    if refusal:
        fail(refusal)
    refusal = uml_sanitizers_refusal(name, uml, uml_sanitizers)
    if refusal:
        fail(refusal)

    refusal = time_travel_refusal(name, uml, time_travel)
    if refusal:
        fail(refusal)
    refusal = time_travel_schedule_refusal(
        name,
        time_travel,
        time_travel_schedule,
        boots = uml_boots,
        seed = uml_seed,
    )
    if refusal:
        fail(refusal)
    refusal = time_travel_request_log_refusal(name, time_travel, time_travel_request_log)
    if refusal:
        fail(refusal)
    refusal = uml_boots_refusal(name, time_travel, uml_boots)
    if refusal:
        fail(refusal)
    refusal = uml_seed_refusal(name, time_travel, uml_seed, uml_boots)
    if refusal:
        fail(refusal)
    if time_travel:
        args = args + ["--time-travel"]
    refusal = needs_refusal("qemu_cc_test", name, needs, cpus)
    if refusal:
        fail(refusal)

    # The virtio-mmio slots are the QEMU guest's, and a time-travel test has
    # none: its disks are bounded by kUmlExtMaxDisks (uml_verdict.h).
    if not time_travel:
        refusal = device_refusal(
            "//%s:%s" % (native.package_name(), name),
            virtio_devices(disks, False, rootfs, None, flight_check),
            KNOWN_OVER_LIMIT,
        )
        if refusal:
            fail(refusal)
    bin_name = name + "_bin"
    dep_labels = [native.package_relative_label(dep) for dep in deps]

    # //tools:wrap_manifest reads the linked binary of each test that wraps a
    # symbol (F1546); a package's own `visibility` stays what it gave.
    kwargs.setdefault("visibility", [own("//tools:__pkg__")])
    initramfs_out = name + ".cpio.gz"

    cc_binary(
        name = bin_name,
        testonly = 1,
        srcs = srcs,
        deps = [
            dep
            for dep in deps
            if not str(dep).endswith("gtest_main")
        ] + [
            label
            for label in [
                own("//bedrock/testonly:own_filter"),
                own("//bedrock/testonly:own_filter_main"),
            ]
            if Label(label) not in dep_labels
        ],
        linkstatic = True,
        features = select({
            own("//tools/build_settings:asan_build"): [],
            own("//tools/build_settings:ubsan_build"): [],
            own("//tools/build_settings:msan_build"): [],
            own("//tools/build_settings:tsan_build"): [],
            "//conditions:default": ["fully_static_link"],
        }),
        **kwargs
    )

    guest_bin = ":" + bin_name
    if optimized:
        # Built for the test that names it, not by `bazel test //...` in a
        # build the test does not run in (its binary's compatibility is the
        # test's).
        optimized_binary(
            name = name + "_opt",
            testonly = 1,
            binary = ":" + bin_name,
            tags = ["manual"],
            target_compatible_with = kwargs.get("target_compatible_with", []),
        )
        guest_bin = ":" + name + "_opt"

    program_files = {}
    for program, label in programs.items():
        # The guest's copy has no debug sections (guest_daemon.bzl).
        guest_daemon(
            name = "%s_%s" % (name, program),
            testonly = 1,
            binary = label,
        )
        program_files["test/data/" + program] = ":%s_%s" % (name, program)

    # The guest that is saved has the default kernel, UNIT_MEM, one CPU and no
    # device but the disk that it resumes by.
    resumes = (kernel == "//test/env:kernel" and mem in (None, UNIT_MEM) and
               cpus == 1 and not disks and not rootfs and not flight_check and
               not kill_on and not power_cut and not time_travel)
    test_archive = name + "_test.cpio.gz"
    unit_initramfs(
        name = name + "_initramfs",
        out = initramfs_out,
        test = guest_bin,
        args = args,
        disks = disks,
        data = data,
        program_files = program_files,
        dmsetup = dmsetup,
        strace = strace,
        test_out = test_archive if resumes else None,
    )

    # A disk-spec with mke2fs options has spaces: Bazel shell-tokenizes `args`.
    disk_args = ["'" + ":".join(d) + "'" if len(d) > 3 else ":".join(d) for d in disks]

    # The test kernel is our own build (//test/env:kernel), every driver built
    # in: the archive of the modules this test declares holds no file
    # (modules.bzl), and names them for the needs check.
    modules_archive = modules_cpio(test_modules(disks, modules, rootfs != None))

    # Step 4.4: the Debian QEMU and qboot ROM, passed explicitly --
    # run_qemu does no host lookup of its own.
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

    sanitizer_default = UNIT_PROGRAM_ASAN_MEM if programs else UNIT_ASAN_MEM
    mem, asan_mem = resolve_mem(mem, asan_mem, UNIT_MEM, sanitizer_default)

    # The flight recorder's channel check (S1.1): a host binary run_qemu
    # calls twice, for the QEMU arguments and for the check after QEMU exits.
    flight_data = []
    flight_args = []
    if flight_check:
        # It runs beside the guest (unsanitized.bzl).
        unsanitized(
            name = name + "_flight_check",
            testonly = 1,
            files = flight_check,
        )
        flight_data = [":" + name + "_flight_check"]
        flight_location = "$(location " + flight_data[0] + ")"
        flight_args = ["--flight-check", flight_location]
    if flight_recorder:
        flight_args = flight_args + [
            "--cmdline",
            "dcfs_flight_recorder=" + flight_recorder,
        ]
    cpus_args = ["--cpus", str(cpus)] if cpus > 1 else []
    if no_sampler_fusectl:
        flight_args = flight_args + ["--cmdline", "dcfs_no_sampler_fusectl=1"]
    refusal = block_size_refusal("qemu_cc_test", name, block_size, disks, uml, False)
    if refusal:
        fail(refusal)
    block_env = {"DCFS_BLOCK_SIZE": str(block_size)} if block_size else {}
    cpu_tag = "cpu:%d" % cpus
    smp_tags = []
    if "smp" in needs:
        smp_tags = ["needs-smp"]
        if "no-remote-exec" not in tags:
            smp_tags.append("no-remote-exec")
    kill_args = []
    if kill_on:
        kill_args = ["--kill-on", kill_on]
    refusal = power_cut_refusal(name, power_cut, kill_on, uml)
    if refusal:
        fail(refusal)
    if power_cut:
        kill_args = ["--power-cut", ",".join(power_cut)]
    refusal = cc_kernel_failure_refusal(name, kernel_failure, uml)
    if refusal:
        fail(refusal)
    if kernel_failure:
        kill_args = kill_args + ["--expect-kernel-failure", "unit"]
    if expect_hang:
        refusal = expect_hang_refusal(name, kill_on, env)
        if refusal:
            fail(refusal)
    hang_env = {"DCFS_EXPECT_HANG": "1"} if expect_hang else {}
    deadlock_env = {"DCFS_EXPECT_DEADLOCK": "1"} if expect_deadlock else {}
    rootfs_data = []
    rootfs_args = []
    if rootfs:
        rootfs_data = [rootfs]
        rootfs_args = ["--rootfs", "$(location " + rootfs + ")"]
    disk_data = flight_data + rootfs_data

    # The test, then its variants on the other kernels (kernel_variants.bzl):
    # the same binary and image, another kernel.
    # A time-travel test is UML's alone: it has no QEMU target.
    targets = [] if time_travel else [{
        "name": name,
        "kernel": kernel,
        "tags": series["tags"],
        "target_compatible_with": [],
        "base": None,
    }] + [dict(variant, base = name) for variant in variants]
    if trial and targets:
        targets = [dict(
            targets[0],
            name = trial.name,
            tags = tags + ["manual"],
        )]

    # The one variable of a hung guest's `env` the runner honours, as its
    # --limit.
    uml_env = {
        k: v
        for k, v in env.items()
        if not (expect_hang and k == "TIMEOUT")
    }
    idle_policy = tables and getattr(tables, "refuse_idle_qemu", False)
    for target in targets:
        if idle_policy and not guest_trial_original(target["name"]):
            uml_problem = (
                uml_refusal(
                    name,
                    cpus,
                    flight_check,
                    kill_on,
                    uml_env,
                    flight_recorder,
                ) or
                kernel_refusal(name, target["kernel"], True) or
                shard_refusal(name, shard_count, True) or
                power_cut_refusal(name, power_cut, kill_on, True) or
                block_size_refusal(
                    "qemu_cc_test",
                    name,
                    block_size,
                    disks,
                    True,
                    False,
                ) or
                cc_kernel_failure_refusal(name, kernel_failure, True) or
                uml_ext_disk_refusal(name, disks, rootfs)
            )
            enforce_guest_idle(
                target["name"],
                tables,
                shard_count == None,
                time_travel,
                uml_problem,
                keep_qemu_reason,
            )
        images = unit_images(
            ":" + initramfs_out,
            ":" + test_archive,
            resumes and target["name"] == name,
        )
        host_sh_test(
            name = target["name"],
            exec_properties = GUEST_TEST_EXEC_PROPERTIES,
            srcs = [own("//test/qemu:run_qemu_of_a_test")],
            data = [own(target["kernel"]), modules_archive] + qemu_data +
                   disk_data + images.data +
                   coverage_data(
                       [":" + bin_name] + program_files.values() + cov_objects,
                   ),
            args = [
                "--unit",
            ] + expected_skips_select(expected_skips, expected_skips_asan, expected_skips_msan) + qemu_args + coverage_args([":" + bin_name] + program_files.values() + cov_objects) + mem_args_for(mem, asan_mem) + sanitizer_args() + flight_args + kill_args + rootfs_args + cpus_args + images.options + [
                "--modules",
                "$(location " + modules_archive + ")",
                own_location(target["kernel"]),
            ] + images.initramfs + disk_args,
            # run_qemu --unit: -smp 1, or --cpus N, and the allowance above.
            tags = [
                cpu_tag,
                "resources:memory:%d" % (mem + QEMU_OVERHEAD_MB),
            ] + smp_tags + target["tags"],
            env = dict(
                env,
                DCFS_PRESSURE_PROBE = own_rootpath("//test/qemu:pressure_probe_of_a_test"),
                **dict(block_env, **dict(hang_env, **deadlock_env))
            ),
            size = size,
            timeout = "eternal" if trial else guest_timeout(
                target["name"],
                target["base"],
                tables,
            ),
            shard_count = shard_count,
            target_compatible_with = target["target_compatible_with"],
        )

    if uml:
        refusal = uml_refusal(
            name,
            cpus,
            flight_check,
            kill_on,
            uml_env,
            flight_recorder,
        )
        if refusal:
            fail(refusal)
        uml_test_target(
            name,
            ":" + initramfs_out,
            size,
            mem,
            asan_mem,
            disks,
            tags,
            kernel_series = kernel_series,
            uml_kernel = uml_kernel,
            rootfs = rootfs,
            sanitizers = uml_sanitizers,
            tables = tables,
            time_travel = time_travel,
            boots = uml_boots,
            seed = uml_seed,
            schedule = time_travel_schedule,
            request_log = time_travel_request_log,
            expect = uml_expect,
            cov_objects = [":" + bin_name] + program_files.values() + cov_objects,
            modules = modules_archive,
            expected_skips = expected_skips,
            expected_skips_asan = expected_skips_asan,
            expected_skips_msan = expected_skips_msan,
            expect_hang = expect_hang,
            expect_dump = expect_dump,
            expect_bound = expect_bound,
            limit = env.get("TIMEOUT") if expect_hang else None,
            env = deadlock_env,
            trial = trial,
        )
