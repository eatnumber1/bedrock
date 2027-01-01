# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The timeout class of every guest test, from measurement.

russ, 2026-12-19: guest tests get size-based limits instead of the hour;
shown seven days of measurements he chose "Limit class, sizes kept": each
test keeps its `size` (its tier) and Bazel's separate `timeout` class is set
per test from the measurement, twice its worst passing run. This supersedes
his 2026-12-11 "One generous limit".

GUEST_LIMITS maps the label of a test to (class, runs, median s, max s, date,
build): the uncached runs of the gate's logs in the seven days to the date, the
median and the longest of their durations over the builds, and the build that
gave the longest (plain, from the gate's logs; asan, ubsan, msan, tsan or
coverage, from one run of the build on the date, with the timeout lifted so
that a slow test shows its time). A GitHub runner can be slower than both, up to
five times (2026-12-23), so an entry whose limit is under twice the longest run
of CI's jobs takes that run, its date and its build. Bazel's `timeout` is not
configurable, so one class serves every build and is sized from the slowest. A
test that a build does not run (incompatible, or large or enormous for coverage)
is sized from the builds that ran it. The class is the smallest whose limit, as
the guest has it (pressure_probe --guest-limit, which run_qemu and uml_runner
both use: Bazel's limit less the smaller of 60 s and a quarter of it: short 45
s, moderate 240 s, long 840 s, eternal 3540 s), is at least twice the longest
run. The rows of 2026-12-26 take the uncached runs of CI's jobs and of the
developer's machine together. The latter were up to twelve times as long, beside
other builds, so a test that had not run there has one class more than CI's runs
ask for. UNMEASURED is the tests with no usable measurement, which have the
class eternal: no observation, fewer than five uncached runs, or no twofold
headroom even at an hour. It is a list that only shrinks
(test/qemu/guest_limits_unmeasured.txt, which //tools:repo_shape_test keeps
equal to it): a test leaves it by getting an entry of GUEST_LIMITS.

A row may add (guest wall s, guest idle s) from one real-clock guest
sample as its seventh field. The observation is separate from the host
durations used to choose the timeout.

A healthy test that times out is raised here with its new observation, never
retried. A test in neither is refused at load (guest_limit_refusal).
"""

load("//test/qemu:refusals.bzl", "guest_idle_refusal", "guest_limit_refusal")

GUEST_LIMITS = {
    "//examples/no_daemon:filesystem_test_btrfs": ("short", 5, 4.08, 6.1, "2026-12-27", "plain"),
    "//examples/no_daemon:filesystem_test_btrfs_6_12": ("short", 5, 3.57, 6.0, "2026-12-27", "plain"),
    "//examples/no_daemon:filesystem_test_btrfs_latest": ("short", 5, 3.78, 5.4, "2026-12-27", "plain"),
    "//examples/no_daemon:filesystem_test_ext4": ("short", 5, 3.75, 5.7, "2026-12-27", "plain"),
    "//examples/no_daemon:filesystem_test_ext4_6_12": ("short", 5, 3.82, 5.9, "2026-12-27", "plain"),
    "//examples/no_daemon:filesystem_test_ext4_latest": ("short", 5, 3.5, 5.8, "2026-12-27", "plain"),
    "//examples/no_daemon:filesystem_test_xfs": ("short", 5, 3.77, 10.5, "2026-12-27", "plain"),
    "//examples/no_daemon:filesystem_test_xfs_6_12": ("short", 5, 3.46, 5.2, "2026-12-27", "plain"),
    "//examples/no_daemon:filesystem_test_xfs_latest": ("short", 5, 3.87, 5.6, "2026-12-27", "plain"),
    "//test/redundant_tests:planted_threads_test": ("short", 10, 5.9, 9.5, "2026-12-31", "asan"),
    "//test/bedrock:backing_adopt_test": ("short", 30, 3.5, 8.8, "2026-12-19", "asan"),
    "//test/bedrock:backing_fd_test": ("short", 30, 6.0, 9.2, "2026-12-19", "plain"),
    "//test/bedrock:backing_syscalls_hooks_test": ("short", 29, 4.2, 9.7, "2026-12-19", "asan"),
    "//test/bedrock:backing_syscalls_test": ("short", 100, 4.0, 11.7, "2026-12-19", "plain"),
    "//test/bedrock:fd_test": ("short", 99, 4.3, 21.2, "2026-12-19", "plain"),
    "//test/bedrock:files_test": ("moderate", 97, 5.9, 31.8, "2026-12-19", "plain"),
    "//test/bedrock:fusectl_test": ("short", 8, 4.2, 8.1, "2026-12-20", "plain"),
    "//test/bedrock:process_test": ("short", 98, 4.0, 12.2, "2026-12-19", "plain"),
    "//test/bedrock:syscalls_extra_test": ("short", 48, 3.95, 8.8, "2026-12-19", "plain"),
    "//test/bedrock:syscalls_process_test": ("short", 97, 3.6, 9.2, "2026-12-19", "plain"),
    "//test/bedrock:syscalls_test": ("short", 91, 5.0, 17.2, "2026-12-19", "plain"),
    "//test/bedrock:unforked_memory_test": ("short", 8, 1.6, 10.8, "2026-12-29", "msan"),
    "//test/bedrock:wrapper_calls_test": ("short", 33, 4.5, 9.1, "2026-12-19", "coverage"),
    "//test/qemu:cost_line_test": ("short", 90, 4.0, 11.2, "2026-12-19", "plain"),
    "//test/qemu:cpus_test": ("short", 99, 4.0, 10.7, "2026-12-19", "plain"),
    "//test/qemu:deadlock_hang_test": ("short", 20, 11.8, 16.6, "2026-12-20", "asan"),
    "//test/qemu:deadlock_hang_test_uml": ("short", 5, 11.4, 11.6, "2026-12-20", "plain"),
    "//test/qemu:deadlock_state_test": ("short", 20, 6.1, 11.7, "2026-12-20", "asan"),
    "//test/qemu:deadlock_state_test_uml": ("short", 5, 2.4, 4.4, "2026-12-20", "plain"),
    "//test/qemu:dirty_pin_test_uml": ("short", 16, 1.6, 3.4, "2026-12-19", "coverage"),
    "//test/qemu:drop_caches_reads_device_test": ("short", 3, 4.0, 4.6, "2026-12-22", "plain"),
    "//test/qemu:drop_caches_reads_device_test_uml": ("short", 3, 1.9, 2.0, "2026-12-22", "plain"),
    "//test/qemu:disk_counters_test": ("short", 102, 4.2, 12.3, "2026-12-19", "plain"),
    "//test/qemu:disk_counters_test_uml": ("short", 117, 1.4, 6.7, "2026-12-19", "plain"),
    "//test/qemu:environment_probe_test": ("short", 75, 4.1, 11.5, "2026-12-19", "plain"),
    "//test/qemu:environment_test": ("short", 78, 4.7, 13.9, "2026-12-19", "plain"),
    "//test/qemu:flight_channel_check_test": ("short", 100, 7.2, 21.2, "2026-12-19", "plain"),
    "//test/qemu:flight_channel_kill_test": ("short", 98, 3.55, 11.2, "2026-12-19", "plain"),
    "//test/qemu:flight_channel_test": ("short", 99, 4.2, 9.6, "2026-12-19", "plain"),
    "//test/qemu:flight_check_binaries_test": ("short", 100, 5.2, 14.2, "2026-12-19", "plain"),
    "//test/qemu:flight_pages_test": ("short", 99, 3.4, 9.2, "2026-12-19", "plain"),
    "//test/qemu:flight_probe_test": ("short", 99, 3.9, 10.4, "2026-12-19", "plain"),
    "//test/qemu:flight_reader_test": ("short", 99, 3.7, 8.7, "2026-12-19", "plain"),
    "//test/qemu:flight_recorder_failed_test": ("short", 99, 3.8, 19.3, "2026-12-19", "plain"),
    "//test/qemu:flight_recorder_kill_test": ("short", 98, 4.3, 14.3, "2026-12-19", "plain"),
    "//test/qemu:flight_recorder_test": ("short", 98, 3.2, 7.6, "2026-12-19", "plain"),
    "//test/qemu:perf_switch_events_test_uml": ("short", 1, 1.0, 1.0, "2026-12-27", "plain"),
    "//test/qemu:power_cut_boots_test": ("short", 5, 7.0, 10.5, "2026-12-27", "plain"),
    "//test/qemu:quiet_disks_test": ("short", 10, 4.3, 6.9, "2026-12-22", "plain"),
    "//test/qemu:kernel_oops_guest_test": ("short", 97, 4.7, 15.9, "2026-12-19", "plain"),
    "//test/qemu:mem_sampler_test": ("short", 96, 4.55, 12, "2026-12-19", "plain"),
    "//test/qemu:pressure_probe_test": ("long", 108, 4.9, 282.1, "2026-12-25", "plain"),
    # The two watchdogs on UML: median guest wall in five plain runs,
    # ASan and UBSan, and the longest Bazel action including startup.
    "//test/qemu:pressure_probe_test_tt_uml": ("moderate", 9, 2.9, 42.8, "2026-12-31", "tsan"),
    "//test/qemu:quiet_kernel_test": ("moderate", 165, 16.6, 44.6, "2026-12-19", "plain"),
    "//test/qemu:run_qemu_verdict_cc_test": ("long", 91, 31.8, 187.3, "2026-12-25", "plain"),
    "//test/qemu:run_qemu_verdict_cc_test_tt_uml": ("long", 9, 6.0, 220.1, "2026-12-31", "tsan"),
    "//test/qemu:sanitizer_trap_test": ("short", 5, 4.9, 7.2, "2026-12-28", "asan"),
    "//test/qemu:scsi_disks_test": ("short", 99, 4.3, 13.7, "2026-12-19", "plain"),
    "//test/qemu:shard_test": ("short", 86, 4.2, 18.5, "2026-12-19", "plain"),
    "//test/qemu:testutil_seedfile_test": ("moderate", 13, 32.5, 36.2, "2026-12-28", "tsan"),
    "//test/qemu:testutil_seedfile_test_latest": ("short", 1, 6.0, 6.0, "2026-12-24", "plain"),
    "//test/qemu:sysrq_hang_test": ("moderate", 22, 60.3, 61, "2026-12-19", "plain"),
    "//test/qemu:test_filter_test": ("short", 31, 4.2, 10.8, "2026-12-19", "plain"),
    "//test/qemu:test_filter_test_uml": ("short", 39, 1.2, 1.9, "2026-12-19", "plain"),
    "//test/qemu:time_travel_cross_disk_ruled_test_uml": ("short", 40, 1.6, 4.3, "2026-12-19", "plain"),
    "//test/qemu:time_travel_cross_disk_unruled_test_uml": ("short", 40, 1.2, 3.1, "2026-12-19", "coverage"),
    "//test/qemu:time_travel_cut_test_uml": ("short", 35, 2.3, 5.3, "2026-12-19", "coverage"),
    "//test/qemu:time_travel_determinism_test_uml": ("short", 42, 2.6, 7.5, "2026-12-19", "plain"),
    "//test/qemu:time_travel_disk_clock_test_uml": ("short", 43, 1.4, 3.1, "2026-12-19", "coverage"),
    "//test/qemu:time_travel_disks_test_uml": ("short", 42, 0.8, 2.7, "2026-12-19", "plain"),
    "//test/qemu:time_travel_image_test_uml": ("short", 42, 1.4, 3.2, "2026-12-19", "coverage"),
    "//test/qemu:time_travel_iowait_test_uml": ("moderate", 120, 7.5, 31.7, "2026-12-23", "plain"),
    "//test/qemu:time_travel_memory_test_uml": ("short", 25, 4.1, 8.9, "2026-12-19", "coverage"),
    "//test/qemu:time_travel_mounted_btrfs_test_uml": ("moderate", 14, 2.4, 26.3, "2026-12-26", "plain"),
    "//test/qemu:time_travel_mounted_xfs_test_uml": ("short", 42, 2.6, 12.2, "2026-12-19", "plain"),
    "//test/qemu:time_travel_random_test_uml": ("short", 42, 2.7, 10.6, "2026-12-19", "plain"),
    "//test/qemu:time_travel_schedule_read_first_test_uml": ("short", 41, 1.2, 3.1, "2026-12-19", "coverage"),
    "//test/qemu:time_travel_schedule_write_first_test_uml": ("short", 41, 1.2, 5.5, "2026-12-19", "coverage"),
    "//test/qemu:time_travel_unseeded_random_test_uml": ("short", 42, 2.7, 12.3, "2026-12-19", "plain"),
    "//test/qemu:waitexit_test": ("short", 92, 4.5, 10.9, "2026-12-19", "plain"),
    "//test/qemu:xfs_features_test": ("short", 45, 5.7, 11.3, "2026-12-19", "plain"),
    "//test/qemu:rootfs_program_test": ("short", 5, 4.0, 6.0, "2026-12-26", "plain"),
    "//test/qemu:rootfs_program_test_uml": ("short", 5, 1.0, 2.0, "2026-12-26", "plain"),
    "//test/qemu:kernel_facts_failslab_test": ("short", 5, 5, 5.3, "2026-12-21", "plain"),
    "//test/qemu:kernel_facts_guest_clocks_test": ("short", 1, 5, 5, "2026-12-24", "plain"),
    "//test/qemu:kernel_facts_guest_clocks_test_6_12": ("short", 1, 5, 5, "2026-12-24", "plain"),
    "//test/qemu:kernel_facts_guest_clocks_test_latest": ("short", 1, 5, 5, "2026-12-24", "plain"),
    "//test/qemu:kernel_facts_reclaim_test": ("moderate", 51, 42.3, 57.2, "2026-12-28", "tsan"),
    "//test/qemu:kernel_facts_reclaim_test_6_12": ("moderate", 10, 57.2, 62.3, "2026-12-28", "tsan"),
    "//test/qemu:kernel_facts_reclaim_test_latest": ("moderate", 10, 51.5, 59.2, "2026-12-28", "tsan"),
    "//test/qemu:noisy_kernel_test": ("moderate", 11, 1.6, 2.3, "2026-12-26", "asan"),
    "//test/qemu:sysrq_count_test_uml": ("moderate", 14, 60.1, 62.3, "2026-12-26", "coverage"),
    "//test/qemu:sysrq_hang_ext_test_uml": ("moderate", 14, 60.05, 61.7, "2026-12-26", "coverage"),
    "//test/qemu:sysrq_hang_test_uml": ("moderate", 11, 60, 60.2, "2026-12-26", "plain"),
    "//test/qemu:sysrq_spin_test": ("moderate", 35, 60.2, 61.1, "2026-12-26", "msan"),
    "//test/qemu:sysrq_spin_test_uml": ("moderate", 9, 60, 60.6, "2026-12-26", "plain"),
    "//test/qemu:tt_bound_test_uml": ("eternal", 14, 154, 656.9, "2026-12-26", "plain"),
    "//test/qemu:guest_test": ("moderate", 147, 6.0, 30.4, "2026-12-19", "plain"),
    "//tools/base:stress_phase_test": ("moderate", 90, 3.9, 24.9, "2026-12-19", "plain"),
}

# shrink-only list: see test/qemu/guest_limits_unmeasured.txt
UNMEASURED = [
    "//test/qemu:programs_rootfs_test",
    "//test/qemu:programs_test",
    "//test/qemu:ram_disks_test",
    "//test/qemu:expected_skips_fixture_cc_test",
    "//test/qemu:expected_skips_fixture_cc_test_uml",
    "//test/qemu:expected_skips_fixture_test",
    "//test/qemu:expected_skips_fixture_test_uml",
    "//test/qemu:memory_selection_test_unit_fixture_test",
    "//test/qemu:uml_expect_fixture_test_uml",
]

def guest_class(label, limits = GUEST_LIMITS):
    """The timeout class of a test that has one: its row's, or "eternal".

    Args:
        label: the test's label, "//package:name".
        limits: the measured table (GUEST_LIMITS; a unit test passes its own).

    Returns:
        "short", "moderate", "long" or "eternal".
    """
    return limits[label][0] if label in limits else "eternal"

def guest_timeout(name, base = None, tables = None):
    """The timeout class of the test `name` of the package being loaded.

    Args:
        name: the test's name.
        base: the test that `name` is a kernel variant of
            (kernel_variants.bzl): a variant with no row of its own has its
            base's class, as the same test on another kernel; a variant with
            one (measured on its kernel) has its own.
        tables: another repository's guest_tables (guest_tables.bzl), or None
            for this one's. A test of another repository that gives none has
            the class "eternal", as one with no measurement here has.

    Returns:
        The class; fails with the refusal for a test in neither table.
    """
    if tables == None:
        here = native.package_relative_label(":" + name).repo_name
        if here != Label("//test/qemu").repo_name:
            return "eternal"
    measured = tables.limits if tables else GUEST_LIMITS
    unmeasured = tables.unmeasured if tables else UNMEASURED
    label = "//%s:%s" % (native.package_name(), name)
    if base and label not in measured and label not in unmeasured:
        label = "//%s:%s" % (native.package_name(), base)
    refusal = guest_limit_refusal(label, measured, unmeasured)
    if refusal:
        fail(refusal)
    return guest_class(label, measured)

def enforce_guest_idle(
        name,
        tables,
        one_guest,
        time_travel,
        uml_problem,
        reason):
    """Applies the opt-in check to the QEMU target's exact measured row."""
    label = "//%s:%s" % (native.package_name(), name)
    enabled = tables != None and getattr(tables, "refuse_idle_qemu", False)
    row = tables.limits.get(label) if enabled else None
    refusal = guest_idle_refusal(
        label,
        row,
        enabled,
        one_guest,
        time_travel,
        uml_problem,
        reason,
    )
    if refusal:
        fail(refusal)
