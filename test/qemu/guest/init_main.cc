// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// PID 1 inside the guest, QEMU's and UML's, for both kinds of guest test:
//
//   - a unit test (qemu_cc_test.bzl): the initramfs has /test/run (the test),
//     /test/args (its arguments, separated by spaces), and maybe /test/data
//     (TEST_SRCDIR) and /test/disk0 (`<device>:<fstype>` of its first disk,
//     which TEST_TMPDIR is then on). Prints DCFS-TEST-EXIT=<status>.
//   - an e2e test (qemu_test.bzl): the dcfs_test= word of the kernel's command
//     line names a script of /tests, or by an absolute path a program of the
//     test's image. Prints ALL-TESTS-PASSED or TEST-FAILED.
//
// All output goes to the console, where the runner looks for the verdict. The
// guest ends by `reboot -f`, not poweroff: the microvm machine has nothing that
// powers it off, and run_qemu's -no-reboot makes QEMU quit on a reboot.

#include <cerrno>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/cost_line.h"
#include "test/qemu/environment.h"
#include "test/qemu/guest/init_programs.h"
#include "test/qemu/guest/init_ram_disks.h"
#include "test/qemu/guest/init_report.h"
#include "test/qemu/guest/init_snapshot.h"
#include "test/qemu/guest/init_systemd.h"
#include "test/qemu/guest/init_tools.h"
#include "test/qemu/guest/mem_sampler.h"
#include "test/qemu/null_terminated_span.h"
#include "test/qemu/snapshot_run.h"

namespace dcfs {
namespace {

// The links to the SCSI disks by LUN.
constexpr std::string_view kScsiLinks = "/dev/dcfs-scsi";
// The cgroup that the test's processes are in, whose CPU and I/O are the
// test's cost, and the files of the daemons' own counts (cost_report.cc).
constexpr std::string_view kCgroups = "/sys/fs/cgroup";
constexpr std::string_view kCostCgroup = "/sys/fs/cgroup/dcfs";
constexpr std::string_view kCounters = "/tmp/cost-counters";
constexpr std::string_view kProfiles = "/cov";
constexpr std::string_view kNewRoot = "/newroot";
constexpr std::string_view kTestDisk = "/tmp/test_tmpdir";
constexpr std::string_view kTestData = "/test/data";
constexpr std::string_view kTestOutputs = "/tmp/test_undeclared_outputs";

bool Exists(std::string_view path) {
  return BackingFstatat(DirFd::kCwd, path).ok();
}

// `fstype` of `source` on the directory `path`, made if need be.
absl::Status Mount(const std::string &source, std::string_view path,
                   const std::string &fstype) {
  RETURN_IF_ERROR(MakeDirectories(path));
  return BackingMount(source.c_str(), path, fstype.c_str(), 0, nullptr);
}

absl::Status Bind(const std::string &path, const std::string &target) {
  RETURN_IF_ERROR(MakeDirectories(target));
  return BackingMount(path.c_str(), target, nullptr, MS_BIND, nullptr);
}

// The kernel names SCSI disks in the order in which their probes finish, not by
// LUN. run_qemu's sd<letter> is the LUN ('a' is 0), so
// /dev/dcfs-scsi/sd<letter> is a link to that LUN's disk.
void LinkScsiDisks() {
  absl::StatusOr<std::vector<std::string>> disks = ListDirectory("/sys/block");
  if (!disks.ok()) {
    LogIfFailed(disks, "the links to the SCSI disks");
    return;
  }
  for (const std::string &disk : *disks) {
    if (!absl::StartsWith(disk, "sd")) continue;
    absl::StatusOr<std::string> device =
        syscalls::readlink(absl::StrCat("/sys/block/", disk, "/device"));
    if (!device.ok()) {
      LogIfFailed(device, "the link to a SCSI disk");
      continue;
    }
    std::optional<int> lun = ScsiLunOf(*device);
    if (!lun.has_value()) continue;
    LogIfFailed(MakeDirectories(kScsiLinks), "the links to the SCSI disks");
    LogIfFailed(
        BackingSymlinkat(absl::StrCat("/dev/", disk), DirFd::kCwd,
                         absl::StrFormat("%s/sd%c", kScsiLinks, 'a' + *lun)),
        "the link to a SCSI disk");
  }
}

// Makes the cgroup of the test's cost, and the program that joins it.
absl::Status MakeCostCgroup() {
  RETURN_IF_ERROR(Mount("none", kCgroups, "cgroup2"));
  RETURN_IF_ERROR(WriteStringToFile(
      absl::StrCat(kCgroups, "/cgroup.subtree_control"), "+io\n"));
  RETURN_IF_ERROR(MakeDirectories(kCostCgroup));
  RETURN_IF_ERROR(MakeDirectories(kCounters));
  return BackingSymlinkat("cost_report", DirFd::kCwd, "/bin/cost_exec");
}

// The first process: the steps of a guest's life, in their order.
class GuestInit {
 public:
  explicit GuestInit(Environment environment)
      : tools_("/bin", std::move(environment)) {}

  // Returns only when the guest could not be ended.
  void Run();

 private:
  absl::Status MountSystem();
  absl::Status ResumeIfSnapshot();
  void SetUpKernel();
  void ExportSettings();
  bool TimeTravel() const;
  absl::Status StartSampler();

  absl::Status Prepare();
  // The test's exit status, or why it could not start.
  absl::StatusOr<int> RunTest(bool unit);
  int RunMeasured(const std::vector<std::string> &argv,
                  const ToolSetting &setting = {}) const;
  absl::StatusOr<int> RunUnitTest();
  absl::StatusOr<int> RunEndToEndTest();
  absl::StatusOr<int> RunInRoot(const std::string &test);
  absl::Status BecomeSystemd(const std::string &test);
  bool WriteOutputs() const;

  std::string Word(std::string_view name) const {
    return KernelWord(cmdline_, name);
  }
  void CountDisks();
  bool ReportCost() const;
  void ReportGuest();

  InitTools tools_;
  std::string cmdline_;
  TestPrograms programs_;
  std::string reclaim_base_;
  std::optional<MemorySampler> sampler_;
  std::string profile_disk_;  // dcfs_cov=
  std::string output_disk_;   // dcfs_out=
  // The disk of a Debian root file system. It is read for the programs that the
  // test runs, so it is not one of the test's disks; a unit test that has one
  // mounts it itself.
  std::string root_disk_;
  std::string disks_before_;  // the disks' counters when the test starts
};

// The boot that a snapshot is taken of ends here, and each guest that resumes
// from it goes on from here, with a command line and files of its own.
absl::Status GuestInit::ResumeIfSnapshot() {
  std::string device = Word(kSnapshotWord);
  if (device.empty()) return absl::OkStatus();
  ASSIGN_OR_RETURN(SnapshotRun run, AwaitSnapshotRun(device));
  RETURN_IF_ERROR(BecomeRun(run, device, tools_));
  std::string booted = std::exchange(cmdline_, "");
  ASSIGN_OR_RETURN(cmdline_, ReadFileToString("/proc/cmdline"));
  ExportNewWords(booted, cmdline_, tools_);
  Say("init: resumed from a snapshot");
  return absl::OkStatus();
}

absl::Status GuestInit::MountSystem() {
  for (std::string_view directory :
       {"/run", "/src", "/cache", "/mnt", "/dev"}) {
    RETURN_IF_ERROR(MakeDirectories(directory));
  }
  RETURN_IF_ERROR(Mount("proc", "/proc", "proc"));
  RETURN_IF_ERROR(Mount("sysfs", "/sys", "sysfs"));
  // The UML wrapper (uml_guest.cc) has mounted it already.
  RETURN_IF_ERROR(OkIfErrno(Mount("devtmpfs", "/dev", "devtmpfs"), EBUSY));
  RETURN_IF_ERROR(Mount("tmpfs", "/tmp", "tmpfs"));
  if (tools_.Run({"busybox", "--install", "-s", "/bin"}) != 0) {
    return InternalErrorBuilder() << "busybox --install failed";
  }
  ASSIGN_OR_RETURN(cmdline_, ReadFileToString("/proc/cmdline"));
  RETURN_IF_ERROR(ResumeIfSnapshot());
  ASSIGN_OR_RETURN(std::string programs, ReadFileToString("/programs"));
  ASSIGN_OR_RETURN(programs_, ParsePrograms(programs));
  return absl::OkStatus();
}

// The kernel does on its own what a timer or memory tells it to (writeback,
// reclaim), at another moment in every run; a test should depend on nothing but
// itself. quiet_kernel (guest/quiet_kernel_main.cc) removes those events before
// anything runs. A noisy run (DCFS_NOISY=1) leaves the kernel's defaults, to
// shake out the races that the quiet kernel hides.
void GuestInit::SetUpKernel() {
  if (Word("dcfs_noisy") == "1") {
    Say("init: noisy kernel (dcfs_noisy=1): the quiet-kernel sysctls are left "
        "at the kernel's defaults");
  } else {
    // A setting it could not make is a line on the console, and
    // quiet_kernel_test fails.
    static_cast<void>(tools_.Run({"quiet_kernel"}));
  }
  // The device nodes that devtmpfs did not make.
  static_cast<void>(tools_.Run({"mdev", "-s"}));
  LinkScsiDisks();
  // Prints `boot: kernel <release>`; the recorder itself runs only in a guest
  // with its console. One that fails changes no verdict.
  static_cast<void>(tools_.Run({"flight_recorder", "start"}));
}

void GuestInit::ExportSettings() {
  // kvm or tcg: a budget of time has to scale with the speed of emulation.
  tools_.Export("DCFS_ACCEL", Word("dcfs_accel"));
  // asan, ubsan, msan or tsan; empty for another build.
  tools_.Export("DCFS_SANITIZER", Word("dcfs_sanitizer"));
  // The guest has no symbolizer: a report names module and offset.
  tools_.ExportDefault("MSAN_OPTIONS",
                       "halt_on_error=1:exitcode=77:symbolize=0:print_stats=0");
  // At its start ThreadSanitizer makes an unlinked file in $TMPDIR, or without
  // that in $TEST_TMPDIR, and holds it open: no disk of a test may have it.
  tools_.Export("TMPDIR", "/tmp");
  tools_.ExportDefault("TSAN_OPTIONS", "halt_on_error=1:symbolize=0");
  // A leak check needs ptrace, which the guest does not have. handle_sigill:
  // libc++'s bounds checks (_LIBCPP_HARDENING_MODE) trap, and the sanitizer
  // then prints the stack of the trap. handle_ioctl: an ioctl(2) that the
  // kernel writes past its buffer is reported (off by default).
  tools_.ExportDefault("ASAN_OPTIONS",
                       "detect_leaks=0:handle_sigill=1:handle_ioctl=1");
  // An exit status that cannot be taken for the test's own.
  tools_.ExportDefault("UBSAN_OPTIONS",
                       "print_stacktrace=1:halt_on_error=1:handle_sigill=1");
  // The kernel gives its first process none, and the C library's own default
  // lacks /sbin, where mount(8) looks for its helpers.
  tools_.ExportDefault(
      "PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin");
  // There is no udev: libdevmapper makes the nodes of /dev/mapper itself.
  tools_.Export("DM_DISABLE_UDEV", "1");
  tools_.Export("COST_CGROUP", kCostCgroup);
  tools_.Export("COST_EXEC", "/bin/cost_exec");
  tools_.Export("DCFS_COUNTERS_DIR", kCounters);
  profile_disk_ = Word("dcfs_cov");
  output_disk_ = Word("dcfs_out");
  root_disk_ = Word("dcfs_rootfs");
  if (!profile_disk_.empty()) {
    tools_.Export("DCFS_COVERAGE", "1");
    // %m: a file for each program, which its processes merge into; %c: written
    // as it counts, so that a process killed at its exit has a whole one.
    tools_.Export("LLVM_PROFILE_FILE",
                  absl::StrCat(kProfiles, "/%m%c.profraw"));
  }
}

bool GuestInit::TimeTravel() const {
  return absl::c_any_of(absl::StrSplit(cmdline_, ' '), [](std::string_view word) {
    return absl::StartsWith(word, "time-travel");
  });
}

absl::Status GuestInit::StartSampler() {
  reclaim_base_ = ReclaimBase(tools_);
  tools_.Export("RECLAIM_BASE", reclaim_base_);
  // The clock of a time-travel guest jumps when the guest is idle, which a
  // sampler that wakes it ten times a second would prevent.
  std::vector<std::string> args = programs_.Names();
  args.insert(args.begin(), Word("dcfs_ramdisks").empty() ? "0" : "1");
  ASSIGN_OR_RETURN(
      sampler_, MemorySampler::Start(tools_, kMemoryLine, TimeTravel(), args));
  return absl::OkStatus();
}

void GuestInit::CountDisks() {
  disks_before_ = tools_
                      .Read({"cost_report", "counts", std::string(kCostCgroup),
                             profile_disk_, root_disk_})
                      .text;
}

bool GuestInit::ReportCost() const {
  return tools_.Run({"cost_report", "report", std::string(kCostCgroup),
                     profile_disk_, root_disk_, disks_before_}) == 0;
}

// What the runners read before the verdict.
void GuestInit::ReportGuest() {
  if (!profile_disk_.empty()) {
    DumpProfiles(tools_, programs_.Names(), std::string(kProfiles),
                 profile_disk_);
  }
  if (sampler_.has_value()) {
    for (const std::string &line :
         MemoryLines(tools_, sampler_->LastLine(), reclaim_base_)) {
      Say(line);
    }
  }
  SayKernelFailures(tools_);
}

int GuestInit::RunMeasured(const std::vector<std::string> &argv,
                           const ToolSetting &setting) const {
  bool time_travel = TimeTravel();
  GuestTimes before = ReadGuestTimes("/proc");
  int status = tools_.Run(argv, setting);
  Say(GuestTimesLine(before, ReadGuestTimes("/proc"), time_travel));
  return status;
}

absl::StatusOr<int> GuestInit::RunUnitTest() {
  RETURN_IF_ERROR(MakeDirectories(kTestDisk));
  absl::StatusOr<std::string> spec = ReadFileToString("/test/disk0");
  if (spec.ok() && !spec->empty()) {
    std::pair<std::string, std::string> disk = absl::StrSplit(
        absl::StripAsciiWhitespace(*spec), absl::MaxSplits(':', 1));
    std::string device =
        absl::StrCat(absl::StartsWith(disk.first, "sd") ? kScsiLinks : "/dev",
                     "/", disk.first);
    RETURN_IF_ERROR(Mount(device, kTestDisk, disk.second));
  }
  RETURN_IF_ERROR(MakeDirectories(kTestOutputs));
  tools_.Export("TEST_TMPDIR", kTestDisk);
  tools_.Export("TEST_SRCDIR", kTestData);
  tools_.Export("HOME", "/tmp");
  tools_.Export("TEST_UNDECLARED_OUTPUTS_DIR", kTestOutputs);
  ToolSetting setting;
  if (Exists(kTestData)) {
    setting.directory = kTestData;
    tools_.Export("PWD", kTestData);
  }
  std::vector<std::string> argv = {"cost_exec", "/test/run"};
  if (absl::StatusOr<std::string> args = ReadFileToString("/test/args");
      args.ok()) {
    for (std::string_view word :
         absl::StrSplit(*args, absl::ByAsciiWhitespace(), absl::SkipEmpty())) {
      argv.emplace_back(word);
    }
  }
  CountDisks();
  return RunMeasured(argv, setting);
}

absl::Status GuestInit::BecomeSystemd(const std::string &test) {
  std::string disk = Word("dcfs_systemd");
  std::string root(kNewRoot);
  // The kernel reads the partition table after it has found the disk.
  Say(absl::StrCat("init: waiting for ", disk, "; partitions so far:"));
  static_cast<void>(tools_.Run({"cat", "/proc/partitions"}));
  AwaitNode(tools_, disk);
  RETURN_IF_ERROR(Mount(disk, root, "ext4"));
  // The unit of the test runs this program again, as RunUnderSystemd.
  RETURN_IF_ERROR(ReplaceLink("/init", absl::StrCat("/bin/", kInitInImage)));
  TestPrograms programs = programs_;
  programs.programs.emplace_back(kInitInImage);
  RETURN_IF_ERROR(
      InstallPrograms(tools_, programs, root, !Word("dcfs_sanitizer").empty()));
  std::vector<std::string> arguments = programs_.Names();
  arguments.insert(arguments.begin(), test);
  RETURN_IF_ERROR(InstallSystemdTest(root, arguments));
  // The unit starts a sampler of its own: this one's /proc goes away.
  RETURN_IF_ERROR(WriteStringToFile(kSystemdReclaimBase,
                                    absl::StrCat(reclaim_base_, "\n")));
  if (sampler_.has_value()) sampler_->Stop();
  sampler_.reset();
  for (const std::string &mount : {"/proc", "/sys", "/dev"}) {
    std::string target = absl::StrCat(root, mount);
    RETURN_IF_ERROR(MakeDirectories(target));
    RETURN_IF_ERROR(
        BackingMount(mount.c_str(), target, nullptr, MS_MOVE, nullptr));
  }
  RETURN_IF_ERROR(BackingUmount2("/tmp", 0));
  // systemd 257 takes five mount events a second and then none until the second
  // is over; as it takes them again it can lose a job that waits, and the guest
  // stands until its time limit.
  tools_.Export("SYSTEMD_DEFAULT_MOUNT_RATE_LIMIT_BURST", "1000000");
  return tools_.Become({"switch_root", root, "/lib/systemd/systemd"});
}

// Runs the test in the Debian root file system of dcfs_rootfs=, which has the
// GNU userland and nfs-utils.
absl::StatusOr<int> GuestInit::RunInRoot(const std::string &test) {
  std::string root(kNewRoot);
  RETURN_IF_ERROR(Mount(root_disk_, root, "ext4"));
  // The binds are not recursive, so the cgroups have their own.
  std::vector<std::string> binds = {
      "/proc", "/sys", "/dev", std::string(kCgroups), std::string(kCounters)};
  if (!profile_disk_.empty()) binds.emplace_back(kProfiles);
  if (!output_disk_.empty()) {
    binds.emplace_back("/in");
    binds.emplace_back("/out");
  }
  for (const std::string &path : binds) {
    RETURN_IF_ERROR(Bind(path, absl::StrCat(root, path)));
  }
  RETURN_IF_ERROR(InstallPrograms(tools_, programs_, root,
                                  !Word("dcfs_sanitizer").empty()));
  tools_.Export("COST_EXEC", "/usr/local/bin/cost_exec");
  if (tools_.Run({"ip", "link", "set", "lo", "up"}) != 0) {
    return InternalErrorBuilder() << "the loopback device is not up";
  }
  std::vector<std::string> argv = {"chroot", root};
  if (absl::StartsWith(test, "/")) {
    argv.push_back(test);
  } else {
    argv.emplace_back("/bin/sh");
    argv.push_back(absl::StrCat("/tests/", test));
  }
  return RunMeasured(argv);
}

// What the script left in /out, as a tar on the disk of run_qemu --out-disk:
// the files that a build step takes from this guest.
bool GuestInit::WriteOutputs() const {
  if (output_disk_.empty()) return true;
  if (tools_.Run({"tar", "-c", "-C", "/out", "."}, {.output = output_disk_}) !=
      0) {
    Say(absl::StrCat("init: could not write the files of /out to ",
                     output_disk_));
    return false;
  }
  syscalls::sync();
  return true;
}

absl::StatusOr<int> GuestInit::RunEndToEndTest() {
  std::string test = Word("dcfs_test");
  if (test.empty()) {
    return InvalidArgumentErrorBuilder()
           << "no dcfs_test= on the kernel command line";
  }
  std::string script = absl::StrCat("/tests/", test);
  if (!absl::StartsWith(test, "/") && !Exists(script)) {
    return NotFoundErrorBuilder() << script << " not found";
  }
  if (std::string word = Word("dcfs_ramdisks"); !word.empty()) {
    ASSIGN_OR_RETURN(std::vector<RamDisk> disks, ParseRamDisks(word));
    RETURN_IF_ERROR(MakeRamDisks(tools_, disks, Word("dcfs_xfs_mkfs")));
  }
  // After the RAM disks: the I/O of the programs that made them is not the
  // test's.
  CountDisks();
  if (!Word("dcfs_systemd").empty()) return BecomeSystemd(test);
  ASSIGN_OR_RETURN(int status, root_disk_.empty() ? RunMeasured({"sh", script})
                                                 : RunInRoot(test));
  if (status == 0 && !WriteOutputs()) return 1;
  return status;
}

// What every guest has before its test: the system, the sampler that says how
// much memory the test took, and the cgroup its cost is read from.
absl::Status GuestInit::Prepare() {
  RETURN_IF_ERROR(MountSystem());
  SetUpKernel();
  ExportSettings();
  std::vector<std::string> directories = {"/tests"};
  if (!profile_disk_.empty()) directories.emplace_back(kProfiles);
  if (!output_disk_.empty()) {
    directories.emplace_back("/in");
    directories.emplace_back("/out");
  }
  for (const std::string &directory : directories) {
    RETURN_IF_ERROR(MakeDirectories(directory));
  }
  RETURN_IF_ERROR(StartSampler());
  return MakeCostCgroup();
}

absl::StatusOr<int> GuestInit::RunTest(bool unit) {
  return unit ? RunUnitTest() : RunEndToEndTest();
}

void GuestInit::Run() {
  absl::Status prepared = Prepare();
  // Not before: a guest that resumed has its test only now.
  bool unit = Exists("/test/run");
  absl::StatusOr<int> ran =
      prepared.ok() ? RunTest(unit) : absl::StatusOr<int>(prepared);
  int status = 1;
  if (ran.ok()) {
    if (ReportCost()) status = *ran;
    ReportGuest();
  } else {
    Say(absl::StrFormat("init: %v", ran.status()));
  }
  if (unit) {
    Say(absl::StrCat("DCFS-TEST-EXIT=", status));
  } else {
    Say(status == 0 ? "ALL-TESTS-PASSED" : "TEST-FAILED");
  }
  Finish(tools_);
}

}  // namespace
}  // namespace dcfs

int main(int argc, char *absl_nonnull *absl_nonnull argv,
         char *absl_nullable *absl_nonnull envp) {
  std::vector<std::string_view> variables;
  for (std::string_view entry : dcfs::NullTerminatedSpan(envp)) {
    variables.push_back(entry);
  }
  dcfs::Environment environment = dcfs::Environment::FromAssignments(variables);
  if (dcfs::syscalls::getpid() != 1) {
    std::span<char *absl_nonnull> words =
        dcfs::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
    absl::Status ran = dcfs::RunUnderSystemd(
        {words.begin(), words.end()}, std::move(environment),
        dcfs::kInstalledPrograms, dcfs::kMemoryLine);
    if (!ran.ok()) dcfs::Say(absl::StrFormat("init: %v", ran));
    return ran.ok() ? 0 : 1;
  }
  dcfs::GuestInit(std::move(environment)).Run();
  // The kernel panics when its first process ends, which ends the guest too.
  return 1;
}
