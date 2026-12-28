// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// run_qemu [OPTION...] KERNEL INITRAMFS [SCRIPT] [DISK...]: boots a guest in
// QEMU and prints its verdict; exits 0 iff it passed. README.md, "The runner",
// has the options.
#include <sys/resource.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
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
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "absl/time/time.h"
#include "absl/types/optional_ref.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "re2/re2.h"
#include "test/qemu/environment.h"
#include "test/qemu/environment_of_this_process.h"
#include "test/qemu/run_qemu_disks.h"
#include "test/qemu/run_qemu_guest.h"
#include "test/qemu/run_qemu_host.h"
#include "test/qemu/run_qemu_options.h"
#include "test/qemu/run_qemu_report.h"
#include "test/qemu/run_qemu_snapshot.h"
#include "test/qemu/snapshot_choice/snapshot_choice.h"
#include "test/qemu/tsc_meter.h"

namespace dcfs {
namespace {

constexpr std::string_view kCutMarker = "DCFS-POWER-CUT-NOW";
constexpr std::string_view kSkipsDiffer =
    "FAIL (skipped checks differ from expected_skips";

// How a boot ended.
struct BootEnd {
  int status = 1;     // the exit status of a run of this one boot
  bool hung = false;  // its time limit is all that stopped it
  // Why a boot that a power cut was to end is hung.
  std::string watchdog;
};

absl::StatusOr<int> ParseNumber(std::string_view name, std::string_view text) {
  int number = 0;
  if (!absl::SimpleAtoi(text, &number)) {
    return InvalidArgumentErrorBuilder()
           << name << "='" << text << "' is not a number";
  }
  return number;
}

// The CPU time of the children that this process has waited for.
struct CpuTime {
  absl::Duration user;
  absl::Duration system;
};
CpuTime ChildrensCpuTime() {
  // NOLINTNEXTLINE(misc-include-cleaner): <sys/resource.h> declares it
  struct rusage usage = {};
  getrusage(RUSAGE_CHILDREN, &usage);
  return {.user = absl::DurationFromTimeval(usage.ru_utime),
          .system = absl::DurationFromTimeval(usage.ru_stime)};
}

// One boot of a guest, from its options to its verdict.
class Boot {
 public:
  Boot(RunQemuHost host, RunQemuOptions options, int64_t limit_seconds)
      : host_(std::move(host)),
        options_(std::move(options)),
        limit_seconds_(limit_seconds) {}

  absl::StatusOr<BootEnd> Run();
  // Boots the guest of --save-snapshot and writes that file, instead of Run.
  absl::Status Save();

 private:
  absl::Status Prepare();
  absl::StatusOr<std::string> WhyNoSnapshot() const;
  absl::Status ChooseStart();
  absl::Status ReadRamDisksKnob();
  absl::Status JoinInitramfs();
  absl::Status LogTools();
  absl::Status LogQemu();
  absl::Status SetLimit();
  absl::Status ReadCpus();
  absl::StatusOr<std::string> KnobWords();
  absl::StatusOr<std::string> CommandLine(const GuestDisks &disks);
  absl::StatusOr<std::vector<std::string>> QemuArguments();
  absl::StatusOr<std::vector<std::string>> Wrapper();
  absl::Status RunQemu();
  absl::Status CollectCoverage();
  absl::Status ReportTime();

  absl::StatusOr<BootEnd> Judge();
  absl::StatusOr<BootEnd> JudgeTests();
  absl::StatusOr<BootEnd> JudgeCut();
  absl::StatusOr<std::optional<BootEnd>> JudgeKernel();
  absl::StatusOr<std::optional<BootEnd>> JudgeInvariants(
      std::string_view found, std::string_view verdict);
  absl::StatusOr<std::optional<BootEnd>> JudgeCutsConsole();
  absl::StatusOr<bool> FlightCheckFails();
  absl::StatusOr<BootEnd> Passed(std::string_view text);
  absl::StatusOr<BootEnd> Failed();
  absl::StatusOr<BootEnd> Ends(std::string_view text, BootEnd end = {});
  std::string Fail(std::string_view why) const {
    return absl::StrCat("FAIL (", why, "; see ", log_, ")");
  }
  std::string State() const { return absl::StrCat(directory_, "/pressure"); }
  std::string TimedOut() const {
    return absl::StrCat(directory_, "/timed-out");
  }
  absl::Status Log(std::string_view line) const {
    return AppendText(absl::StrCat("run-qemu.sh: ", line, "\n"), log_);
  }

  RunQemuHost host_;
  RunQemuOptions options_;
  int64_t limit_seconds_;
  bool kvm_ = false;
  std::string mem_;
  int cpus_ = 1;
  bool resumes_ = false;  // from options_.snapshot, instead of a boot
  TscMeter tsc_;
  std::string directory_;
  std::string log_;
  std::string initramfs_;
  std::string command_line_;
  GuestDisks disks_;
  GuestEnd guest_;
  std::string start_;
  std::string end_;
  CpuTime cpu_;
  ConsoleLog console_{""};
};

// DCFS_RAM_DISKS=0 is the same test on image files, to compare the two or to
// see whether a RAM disk hides something.
absl::Status Boot::ReadRamDisksKnob() {
  std::string knob = host_.Get("DCFS_RAM_DISKS");
  if (knob.empty() || knob == "1") return absl::OkStatus();
  if (knob != "0") {
    return InvalidArgumentErrorBuilder()
           << "DCFS_RAM_DISKS='" << knob << "' is not 0 or 1";
  }
  if (!options_.ram_disks.empty()) {
    SayError("DCFS_RAM_DISKS=0: the disks are image files on the host");
    options_.ram_disks.clear();
  }
  return absl::OkStatus();
}

// The kernel unpacks archives that follow one another into one: the shared
// initramfs, the test's kernel needs and scripts, and the RAM disks' tools.
absl::Status Boot::JoinInitramfs() {
  initramfs_ = options_.initramfs;
  if (resumes_) return absl::OkStatus();
  std::vector<std::string> archives = options_.archives;
  if (!options_.test_archive.empty()) archives.push_back(options_.test_archive);
  if (!options_.ram_disks.empty()) archives.push_back(options_.ram_disks);
  if (archives.empty()) return absl::OkStatus();
  initramfs_ = absl::StrCat(directory_, "/initramfs-with-modules.cpio.gz");
  RETURN_IF_ERROR(WriteStringToFile(initramfs_, ""));
  RETURN_IF_ERROR(AppendFile(options_.initramfs, initramfs_));
  for (std::string_view archive : archives) {
    RETURN_IF_ERROR(AppendFile(archive, initramfs_));
  }
  return absl::OkStatus();
}

// The programs of the run and the digest of each file that the guest boots
// from, for who audits its log: two runs of one commit with other bytes here
// are not the same experiment. A file that cannot be read is "unavailable",
// never a digest.
absl::Status Boot::LogTools() {
  using Named = std::pair<std::string_view, std::string>;
  for (const auto &[name, path] : {Named{"mke2fs", options_.mke2fs},
                                   {"mke2fs.conf", options_.mke2fs_conf},
                                   {"mkfs.xfs", options_.mkfs_xfs},
                                   {"mkfs.btrfs", options_.mkfs_btrfs}}) {
    RETURN_IF_ERROR(Log(absl::StrCat(name, ": ", path)));
  }
  std::vector<Named> files = {{"kernel", options_.kernel},
                              {"initramfs-base", options_.initramfs}};
  for (const std::string &archive : options_.archives) {
    files.emplace_back("modules", archive);
  }
  if (!options_.test_archive.empty()) {
    files.emplace_back("test", options_.test_archive);
  }
  if (!options_.ram_disks.empty()) {
    files.emplace_back("ram-disks", options_.ram_disks);
  }
  if (resumes_) files.emplace_back("snapshot", options_.snapshot);
  files.emplace_back("initramfs", initramfs_);
  for (const auto &[name, path] : files) {
    std::string digest = "unavailable";
    if (absl::StatusOr<std::string> sum =
            host_.Ask({host_.Tool("sha256sum"), path});
        sum.ok()) {
      digest = sum->substr(0, sum->find(' '));
    }
    RETURN_IF_ERROR(Log(absl::StrCat("sha256 ", name, " ", digest, " ", path)));
  }
  return absl::OkStatus();
}

absl::Status Boot::LogQemu() {
  ASSIGN_OR_RETURN(std::string version,
                   host_.Ask({options_.qemu, "--version"}));
  RETURN_IF_ERROR(
      Log(absl::StrCat("qemu binary: ", options_.qemu, " (",
                       version.substr(0, version.find('\n')), ")")));
  return Log(absl::StrCat("qboot rom: ", options_.qboot));
}

// The guest's limit: what is left of that of a run of several boots, which
// they have between them (row F1500: a share each failed a slow boot while the
// test had time left), and an explicit TIMEOUT above all.
absl::Status Boot::SetLimit() {
  if (std::string deadline = host_.Get("DCFS_RUN_DEADLINE");
      !deadline.empty()) {
    ASSIGN_OR_RETURN(int until, ParseNumber("DCFS_RUN_DEADLINE", deadline));
    ASSIGN_OR_RETURN(int64_t now, host_.AskProbeNumber({"--epoch"}));
    limit_seconds_ = until - now;
  }
  // timeout(1) takes 0 for no limit.
  if (limit_seconds_ <= 0) limit_seconds_ = 1;
  std::string explicit_limit = host_.Get("TIMEOUT");
  if (!explicit_limit.empty()) {
    ASSIGN_OR_RETURN(limit_seconds_, ParseNumber("TIMEOUT", explicit_limit));
  }
  std::string bazels = host_.Get("TEST_TIMEOUT");
  Say(absl::StrCat("run-qemu.sh: guest timeout ", limit_seconds_,
                   " s (TEST_TIMEOUT ", bazels.empty() ? "unset" : bazels,
                   ", TIMEOUT ",
                   explicit_limit.empty() ? "unset" : explicit_limit, ")"));
  return absl::OkStatus();
}

// The guest's memory and vCPUs. Without --mem, the smallest class's (step 6.2:
// a peak of 35 MiB in use for the unit tests and of 102 MiB for the lightest
// e2e tests; README.md, "Guest memory"). DCFS_MEM and DCFS_FORCE_CPUS are for
// experiments, and DCFS_NOISY=1 gives every guest at least two vCPUs
// (README.md, "A noisy run").
absl::Status Boot::ReadCpus() {
  mem_ = host_.Get("DCFS_MEM");
  if (mem_.empty()) mem_ = options_.mem;
  if (mem_.empty()) mem_ = options_.unit ? "192" : "256";
  cpus_ = options_.unit ? 1 : 2;
  if (!options_.cpus.empty()) {
    ASSIGN_OR_RETURN(cpus_, ParseNumber("--cpus", options_.cpus));
  }
  std::string forced = host_.Get("DCFS_FORCE_CPUS");
  if (!forced.empty()) {
    ASSIGN_OR_RETURN(cpus_, ParseNumber("DCFS_FORCE_CPUS", forced));
  } else if (host_.Get("DCFS_NOISY") == "1" && cpus_ < 2) {
    cpus_ = 2;
  }
  return absl::OkStatus();
}

// The words of `bazel test`'s own switches: a shard's and --test_filter's,
// which the kernel hands to init and so to the guest's gtest, and those of
// --test_env, each in the test action's key, so that a result of one kind is
// never served for another.
absl::StatusOr<std::string> Boot::KnobWords() {
  ASSIGN_OR_RETURN(
      std::string words,
      host_.Ask(host_.Probe(
          {"--shard", absl::StrCat("unit=", options_.unit ? 1 : 0)})));
  std::string seed = host_.Get("DCFS_SEED");
  if (!absl::c_all_of(seed, absl::ascii_isdigit)) {
    return InvalidArgumentErrorBuilder()
           << "DCFS_SEED='" << seed << "' is not a number";
  }
  if (!seed.empty()) absl::StrAppend(&words, " dcfs_seed=", seed);
  if (host_.Get("DCFS_NOISY") == "1") absl::StrAppend(&words, " dcfs_noisy=1");
  if (host_.Get("DCFS_WALFRAMES") == "1") {
    absl::StrAppend(&words, " dcfs_walframes=1");
  }
  // Which of --runs_per_test this is. The kernel gives init a word that it does
  // not know as a variable.
  std::string run = host_.Get("TEST_RUN_NUMBER");
  if (!run.empty()) absl::StrAppend(&words, " TEST_RUN_NUMBER=", run);
  std::string numbers = host_.Get("PLANTED_NUMBERS");
  if (!numbers.empty()) absl::StrAppend(&words, " PLANTED_NUMBERS=", numbers);
  return words;
}

absl::StatusOr<std::string> Boot::CommandLine(const GuestDisks &disks) {
  ASSIGN_OR_RETURN(std::string knobs, KnobWords());
  return host_.Ask(host_.Probe(
      {"--boot-line",
       absl::StrCat("console=ttyS0 reboot=t panic=-1 loglevel=3 printk.time=1 "
                    "rdinit=/init dcfs_accel=",
                    kvm_ ? "kvm" : "tcg", options_.unit ? "" : " dcfs_test=",
                    options_.guest_script, disks.root_words, disks.ram_words,
                    disks.out_words, options_.cmdline.empty() ? "" : " ",
                    options_.cmdline, knobs, disks.coverage_words)}));
}

// Why this run boots although it is given a snapshot; empty if it can resume.
// A knob of the run or the machine decides, so the log says it.
absl::StatusOr<std::string> Boot::WhyNoSnapshot() const {
  std::string knob = host_.Get("DCFS_SNAPSHOT");
  if (!knob.empty() && knob != "0" && knob != "1") {
    return InvalidArgumentErrorBuilder()
           << "DCFS_SNAPSHOT='" << knob << "' is not 0 or 1";
  }
  std::string_view kernel_word = FirstKernelWord(options_.cmdline);
  std::string boot_files;  // the first archive that has one
  for (const std::string &archive : options_.archives) {
    ASSIGN_OR_RETURN(bool empty, IsEmptyArchive(archive));
    if (!empty && boot_files.empty()) boot_files = archive;
  }
  switch (WhyItBoots({.turned_off = knob == "0",
                      .kvm = kvm_,
                      .sets_memory = !host_.Get("DCFS_MEM").empty(),
                      .cpus = static_cast<uint32_t>(cpus_),
                      .has_disk = !disks_.arguments.empty(),
                      .has_boot_files = !boot_files.empty(),
                      .has_kernel_word = !kernel_word.empty()})) {
    case WhyBoot::kResumes:
      return "";
    case WhyBoot::kTurnedOff:
      return "DCFS_SNAPSHOT=0";
    case WhyBoot::kKvm:
      return "it is one of a TCG guest";
    case WhyBoot::kMemory:
      return "DCFS_MEM is set";
    case WhyBoot::kCpus:
      return absl::StrCat("the guest has ", cpus_, " CPUs");
    case WhyBoot::kDisk:
      return "the guest has a disk";
    case WhyBoot::kBootFiles:
      return absl::StrCat(boot_files, " has files for the boot");
    case WhyBoot::kKernelWord:
      return absl::StrCat("the kernel has to read ", kernel_word);
  }
}

absl::Status Boot::ChooseStart() {
  if (options_.snapshot.empty()) return absl::OkStatus();
  ASSIGN_OR_RETURN(std::string why, WhyNoSnapshot());
  resumes_ = why.empty();
  std::string line =
      resumes_ ? "the guest resumes from a snapshot"
               : absl::StrCat("the guest boots, without its snapshot: ", why);
  Say(absl::StrCat("run-qemu.sh: ", line));
  return Log(line);
}

absl::Status Boot::Prepare() {
  ASSIGN_OR_RETURN(tsc_, TscMeter::Start());
  RETURN_IF_ERROR(CheckRunQemuOptions(options_));
  directory_ = host_.Get("TEST_TMPDIR");
  std::string outputs = host_.Get("TEST_UNDECLARED_OUTPUTS_DIR");
  log_ = absl::StrCat(
      outputs.empty() ? directory_ : outputs, "/",
      options_.log_name.empty() ? "serial.log" : options_.log_name);
  // What the probe reads.
  host_.Set("WORKDIR", directory_);
  host_.Set("LOG", log_);
  host_.Set("KERNEL_FAIL_RE", kKernelFailure);
  host_.Set("MKE2FS_CONFIG", options_.mke2fs_conf);
  RETURN_IF_ERROR(ReadRamDisksKnob());
  ASSIGN_OR_RETURN(disks_, MakeGuestDisks(host_, options_, directory_, log_));

  std::string device = host_.Get("DCFS_KVM_DEVICE");
  if (device.empty()) device = "/dev/kvm";
  // A guest of KVM has the CPU of its machine, so only one of TCG can go on
  // elsewhere.
  kvm_ = host_.Get("DCFS_FORCE_TCG").empty() &&
         options_.save_snapshot.empty() &&
         BackingFaccessat(DirFd::kCwd, device, W_OK, 0).ok();
  if (!kvm_) {
    constexpr std::string_view kTcg =
        "using tcg (no usable /dev/kvm, or DCFS_FORCE_TCG set)";
    Say(absl::StrCat("run-qemu.sh: ", kTcg));
    RETURN_IF_ERROR(Log(kTcg));
  }
  RETURN_IF_ERROR(SetLimit());
  RETURN_IF_ERROR(ReadCpus());
  RETURN_IF_ERROR(ChooseStart());
  RETURN_IF_ERROR(JoinInitramfs());
  RETURN_IF_ERROR(LogTools());
  ASSIGN_OR_RETURN(command_line_, CommandLine(disks_));
  return LogQemu();
}

// QEMU's microvm (README.md, "The machine"): direct kernel boot, virtio-mmio
// disks, and none of the PC's legacy devices but these.
// rtc=on: without it the kernel's reads of the wall clock (arch/x86/kernel/
// rtc.c) spin for about 5 s of the boot. acpi=off: the kernel is told of its
// virtio-mmio devices by words that QEMU adds to its command line.
// pit and pic: a TCG guest has no kvmclock to calibrate its timers by, and
// without the two its boot never ends; a KVM guest needs neither.
absl::StatusOr<std::vector<std::string>> Boot::QemuArguments() {
  std::string_view timers = kvm_ ? "off" : "on";
  // Under TCG, one possible CPU more than the guest has (row F1578): QEMU
  // 10.0.13 emits a LOCK-prefixed instruction (Linux's smp_mb) without the full
  // barrier it implies (tcg/tcg-op-ldst.c, do_nonatomic_op) unless CF_PARALLEL
  // is on, which it is only if max_cpus > 1 (accel/tcg/tcg-accel-ops-mttcg.c).
  std::string cpus =
      kvm_ ? absl::StrCat(cpus_) : absl::StrCat(cpus_, ",maxcpus=", cpus_ + 1);
  std::vector<std::string> arguments = {
      options_.qemu, "-M",
      absl::StrCat("microvm,x-option-roms=off,pit=", timers, ",pic=", timers,
                   ",rtc=on,isa-serial=on,acpi=off"),
      "-bios", options_.qboot, "-nodefaults", "-no-user-config", "-nographic",
      "-name", "guest,debug-threads=on", "-chardev",
      "stdio,id=con,mux=on,signal=off", "-serial", "chardev:con",
      // The monitor that pressure_probe --sysrq-at gives QEMU as its
      // descriptor 3, for QEMU's view of a hang (qemu_monitor.h).
      // SaveSnapshot has one that speaks QMP there.
      "-chardev", "socket,id=mon,fd=3", "-mon",
      options_.save_snapshot.empty() ? "chardev=mon"
                                     : "chardev=mon,mode=control",
      "-no-reboot", "-accel", kvm_ ? "kvm" : "tcg", "-cpu",
      kvm_ ? "host" : "max", "-m", mem_, "-smp", cpus, "-kernel",
      options_.kernel, "-initrd", initramfs_, "-append", command_line_};
  arguments.insert(arguments.end(), disks_.arguments.begin(),
                   disks_.arguments.end());
  if (resumes_) {
    std::string run_disk = absl::StrCat(directory_, "/snapshot-run.img");
    ASSIGN_OR_RETURN(uint32_t khz, tsc_.Khz());
    RETURN_IF_ERROR(
        WriteRunDisk(run_disk, command_line_, khz, options_.test_archive));
    for (std::string &word : ResumingArguments(options_.snapshot, run_disk)) {
      arguments.push_back(std::move(word));
    }
  }
  if (!options_.flight_check.empty()) {
    // The device whose port writes to a file as the bytes arrive, so that the
    // file survives QEMU's end however it comes.
    ASSIGN_OR_RETURN(std::string device,
                     host_.Ask({options_.flight_check, "--qemu-args", log_}));
    for (std::string_view word :
         absl::StrSplit(device, absl::ByAnyChar(" \n"), absl::SkipEmpty())) {
      arguments.emplace_back(word);
    }
  }
  return arguments;
}

// What runs QEMU. A normal boot of more than 20 s runs under `pressure_probe
// --sysrq-at`, which has the guest's kernel dump its tasks 10 s before the
// limit and kills QEMU itself, never in the dump; a shorter one has a timeout
// besides. A boot to be cut has no limit here: RunGuest keeps it.
absl::StatusOr<std::vector<std::string>> Boot::Wrapper() {
  std::vector<std::string> wrapper;
  bool cut = !options_.kill_on.empty();
  std::string limit = absl::StrCat(limit_seconds_);
  if (!cut) {
    ASSIGN_OR_RETURN(wrapper, host_.AskProbeWords({"--limit-wrapper", limit}));
    if (!wrapper.empty()) wrapper[0] = host_.Tool(wrapper[0]);
  }
  for (std::string &word : host_.Probe({"--sysrq-at", cut ? "0" : limit})) {
    wrapper.push_back(std::move(word));
  }
  std::string cpus = host_.Get("DCFS_CPU_SYSFS");
  if (cpus.empty()) cpus = "/sys/devices/system/cpu";
  ASSIGN_OR_RETURN(std::vector<std::string> taskset,
                   host_.AskProbeWords({"--taskset", cpus, log_}));
  wrapper.insert(wrapper.end(), taskset.begin(), taskset.end());
  return wrapper;
}

absl::Status Boot::RunQemu() {
  ASSIGN_OR_RETURN(std::vector<std::string> arguments, QemuArguments());
  RETURN_IF_ERROR(host_.Ask(host_.Probe({"--begin", State()})).status());
  ASSIGN_OR_RETURN(std::vector<std::string> argv, Wrapper());
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  std::optional<PowerCut> cut;
  if (!options_.kill_on.empty()) {
    cut = {.marker = options_.kill_on, .limit = absl::Seconds(limit_seconds_)};
  }
  RETURN_IF_ERROR(OkIfErrno(syscalls::unlink(TimedOut()), ENOENT));
  CpuTime before = ChildrensCpuTime();
  ASSIGN_OR_RETURN(start_, host_.Ask(host_.Probe({"--now"})));
  RETURN_IF_ERROR(Log(absl::StrCat("qemu start ", start_)));
  ASSIGN_OR_RETURN(guest_, RunGuest({.argv = std::move(argv),
                                     .variables = host_.Variables(),
                                     .log = log_,
                                     .cut = std::move(cut)}));
  // The status of coreutils' timeout for a command that it killed at the
  // limit, and that of a SIGTERM, which one that has become the command leaves.
  constexpr int kTimeoutStatus = 124;
  constexpr int kTerminatedStatus = 143;
  if (guest_.timed_out ||
      (options_.kill_on.empty() && (guest_.status == kTimeoutStatus ||
                                    guest_.status == kTerminatedStatus))) {
    RETURN_IF_ERROR(AppendText("", TimedOut()));
  }
  ASSIGN_OR_RETURN(end_, host_.Ask(host_.Probe({"--now"})));
  CpuTime after = ChildrensCpuTime();
  cpu_ = {.user = after.user - before.user,
          .system = after.system - before.system};
  RETURN_IF_ERROR(Log(absl::StrCat("qemu end ", end_)));
  // Its answer is for a shell; what this program needs is in the files that it
  // writes beside State().
  RETURN_IF_ERROR(
      host_.Ask(host_.Probe({"--end", State(), start_, end_, log_})).status());
  ASSIGN_OR_RETURN(std::string text, ReadFileToString(log_));
  console_ = ConsoleLog(std::move(text));
  return absl::OkStatus();
}

// The run's wall time beside the CPU that the host spent on it (the programs
// between QEMU's start and its end, not the mkfs before it or the profile tools
// after), so that a slow run can be told from a starved one by the gap.
absl::Status Boot::ReportTime() {
  double start = 0;
  double end = 0;
  if (!absl::SimpleAtod(start_, &start) || !absl::SimpleAtod(end_, &end)) {
    return InternalErrorBuilder()
           << "no times: '" << start_ << "' and '" << end_ << "'";
  }
  ASSIGN_OR_RETURN(std::string notes,
                   ReadFileToString(absl::StrCat(State(), ".notes")));
  double user = absl::ToDoubleSeconds(cpu_.user);
  double system = absl::ToDoubleSeconds(cpu_.system);
  Say(
      absl::StrFormat("run-qemu.sh: time: guest wall %.1f s, host CPU %.1f s "
                      "(user %.1f, system %.1f), %s",
                      end - start, user + system, user, system,
                      notes.substr(0, notes.find('\n'))));
  return absl::OkStatus();
}

// Turns the profiles that the guest left on its disk into this test's lcov
// file in COVERAGE_DIR. The test fails rather than report less coverage. A
// guest that dies writes no profile: that is no failure, just no coverage.
absl::Status Boot::CollectCoverage() {
  if (disks_.coverage_image.empty()) return absl::OkStatus();
  std::string target = host_.Get("TEST_TARGET");
  RE2 lost("LLVM Profile Error", LogPattern());
  if (absl::optional_ref<const std::string> line = console_.First(lost);
      line.has_value()) {
    SayError(absl::StrCat("ERROR: ", target.empty() ? "this run" : target,
                          " lost a coverage profile: ", *line));
    return DataLossErrorBuilder() << "a coverage profile is lost";
  }
  std::string_view log_name = options_.log_name;
  absl::ConsumeSuffix(&log_name, ".log");
  std::string outputs = host_.Get("TEST_UNDECLARED_OUTPUTS_DIR");
  std::vector<std::string> command = {
      options_.cov_collect,
      "--disk",
      disks_.coverage_image,
      "--llvm-profdata",
      options_.cov_profdata,
      "--llvm-cov",
      options_.cov_llvm_cov,
      "--coverage-dir",
      host_.Get("COVERAGE_DIR"),
      "--name",
      absl::StrCat("qemu-", target.empty() ? "test" : target,
                   log_name.empty() ? "" : "-", log_name),
      "--lcov-copy",
      outputs.empty() ? directory_ : outputs};
  command.insert(command.end(), options_.cov_objects.begin(),
                 options_.cov_objects.end());
  ASSIGN_OR_RETURN(int status, host_.Run(command));
  if (status == 0) return absl::OkStatus();
  return DataLossErrorBuilder()
         << "ERROR: the profiles could not be turned into lcov; the test fails "
            "rather than report less coverage";
}

// Prints the verdict `text`, with the host's pressure (pressure_probe
// --verdict says how).
absl::StatusOr<BootEnd> Boot::Ends(std::string_view text, BootEnd end) {
  ASSIGN_OR_RETURN(
      std::string verdict,
      host_.Ask(host_.Probe({"--verdict", State(), std::string(text)})));
  Say(absl::StrCat("== RESULT: ", verdict, " =="));
  return end;
}

// The verdict of a run that passed, unless its skips differ. Of several boots
// (--log-name) the whole run is compared, not each.
absl::StatusOr<BootEnd> Boot::Passed(std::string_view text) {
  if (options_.log_name.empty()) {
    ASSIGN_OR_RETURN(
        int differ,
        host_.Run(host_.Probe(
            {"--skips",
             absl::StrCat("--expected-skips=", options_.expected_skips),
             log_})));
    if (differ != 0) {
      return Ends(absl::StrCat(kSkipsDiffer, "; see ", log_, ")"));
    }
  }
  return Ends(text, {.status = 0});
}

// The verdict of a run that did not pass. A guest that its time limit killed
// before it printed a test's failure is HANG-SUSPECTED and not FAIL: the limit
// guards against a hang and tests no correctness.
absl::StatusOr<BootEnd> Boot::Failed() {
  std::string text = absl::StrCat("FAIL (see ", log_, ")");
  BootEnd end;
  if (FileSize(TimedOut()).ok() && !HasTestFailure(console_)) {
    SayError(absl::StrCat("the guest passed its time limit, ", limit_seconds_,
                          " s"));
    text = absl::StrCat("HANG-SUSPECTED (guest limit ", limit_seconds_,
                        " s; see ", log_, ")");
    end.hung = true;
  }
  RETURN_IF_ERROR(Ends(text).status());
  // 0 for a test that is meant to hang or to deadlock, and did.
  ASSIGN_OR_RETURN(std::string log, ReadFileToString(log_));
  ASSIGN_OR_RETURN(std::string status,
                   host_.Ask(host_.Probe({"--failed-status", State()}), log));
  ASSIGN_OR_RETURN(end.status, ParseNumber("--failed-status", status));
  return end;
}

// Whether the file that the flight recorder's channel wrote is not what the
// guest sent.
absl::StatusOr<bool> Boot::FlightCheckFails() {
  if (options_.flight_check.empty()) return false;
  absl::StatusOr<std::string> check =
      host_.Ask({options_.flight_check, "--check", log_});
  if (check.ok()) {
    if (!check->empty()) {
      RETURN_IF_ERROR(AppendText(absl::StrCat(*check, "\n"), log_));
    }
    return false;
  }
  RETURN_IF_ERROR(Log(check.status().ToString()));
  return true;
}

// The kernel's failure, but for one that --expect-kernel-failure tolerates: a
// guest script that reproduces a kernel's bug must have reported it itself, on
// a DISABLED_ check, and there must be no other. A fixed kernel logs nothing.
absl::StatusOr<std::optional<BootEnd>> Boot::JudgeKernel() {
  RE2 failure(kKernelFailure, LogPattern());
  absl::optional_ref<const std::string> first = console_.First(failure);
  if (!first.has_value()) return std::nullopt;
  if (!options_.expect_kernel_failure.empty()) {
    RE2 oops_only(kKernelOopsOnly, LogPattern());
    RE2 reported(R"(would FAIL \(kernel: )", LogPattern());
    if (!console_.FirstWithout(failure, oops_only).has_value() &&
        console_.First(reported).has_value()) {
      Say(
          absl::StrCat("run-qemu.sh: the guest's kernel oops is expected "
                       "(--expect-kernel-failure ",
                       options_.expect_kernel_failure, ")"));
      return std::nullopt;
    }
  }
  SayError(
      "ERROR: the guest kernel logged a failure (an oops, BUG, WARNING or "
      "panic); the first such line:");
  absl::FPrintF(stderr, "%s\n", *first);
  SayError(absl::StrCat("the lines around it are in ", log_,
                        " (KERNEL-OOPS: lines are the kernel log's)"));
  return Ends(Fail("kernel failure in the guest"));
}

// The testonly checking build of dcfs writes a violated invariant to the
// console before it aborts (dcfs/testonly/invariant_checker.h), which a guest
// script may never notice.
absl::StatusOr<std::optional<BootEnd>> Boot::JudgeInvariants(
    std::string_view found, std::string_view verdict) {
  RE2 violation("^DCFS-INVARIANT-VIOLATION ", LogPattern());
  absl::optional_ref<const std::string> first = console_.First(violation);
  if (!first.has_value()) return std::nullopt;
  SayError(found);
  absl::FPrintF(stderr, "%s\n", *first);
  return Ends(Fail(verdict));
}

// Boot 1 of a power cut has no verdict of its own, so it is held to the
// failures of any boot.
absl::StatusOr<std::optional<BootEnd>> Boot::JudgeCutsConsole() {
  RE2 failed_check("^TEST .* FAIL", LogPattern());
  if (absl::optional_ref<const std::string> first =
          console_.First(failed_check);
      first.has_value()) {
    SayError("a check failed before the cut; the first:");
    absl::FPrintF(stderr, "%s\n", *first);
    return Ends(Fail("a check failed before the cut"));
  }
  RE2 kernel(kKernelFailure, LogPattern());
  if (absl::optional_ref<const std::string> first = console_.First(kernel);
      first.has_value()) {
    SayError("the guest kernel logged a failure before the cut; the first:");
    absl::FPrintF(stderr, "%s\n", *first);
    return Ends(Fail("kernel failure before the cut"));
  }
  ASSIGN_OR_RETURN(
      std::optional<BootEnd> violated,
      JudgeInvariants(
          "dcfs found an invariant violated before the cut; the first:",
          "dcfs invariant violated before the cut"));
  if (violated.has_value()) return violated;
  RE2 no_memory(
      "^MEM-OOM:|System is deadlocked on memory|Out of memory and no killable",
      LogPattern());
  if (!console_.First(no_memory).has_value()) return std::nullopt;
  SayError("the guest ran out of memory before the cut");
  return Ends(Fail("guest out of memory before the cut"));
}

// The verdict of a boot that a power cut was to end: QEMU must have been
// running at the marker and have died of our SIGKILL, not of the time limit or
// by itself.
absl::StatusOr<BootEnd> Boot::JudgeCut() {
  if (!guest_.marker_read) {
    if (guest_.timed_out && !HasTestFailure(console_)) {
      SayError(
          absl::StrCat("the guest was killed by the time limit before "
                       "printing '",
                       options_.kill_on, "'"));
      BootEnd hung = {
          .hung = true,
          .watchdog = absl::StrCat("timed out after ", limit_seconds_,
                                   " s (watchdog), boot 1 of 2")};
      std::string text =
          absl::StrCat("HANG-SUSPECTED (", hung.watchdog, "; see ", log_, ")");
      return Ends(text, std::move(hung));
    }
    SayError(absl::StrCat("the guest never printed '", options_.kill_on, "'"));
    return Ends(absl::StrCat("FAIL (see ", log_, ")"));
  }
  ASSIGN_OR_RETURN(std::optional<BootEnd> failed, JudgeCutsConsole());
  if (failed.has_value()) return *std::move(failed);
  if (guest_.timed_out) {
    SayError(absl::StrCat("the time limit (", limit_seconds_,
                          " s) fired before the cut was read"));
    BootEnd hung = {.hung = true,
                    .watchdog = absl::StrCat("guest limit ", limit_seconds_,
                                             " s, before the cut was read")};
    std::string text =
        absl::StrCat("HANG-SUSPECTED (", hung.watchdog, "; see ", log_, ")");
    return Ends(text, std::move(hung));
  }
  // A QEMU that ends as the marker is read may still take the kill: only its
  // status says what ended it.
  constexpr int kKilledStatus = 137;
  if (!guest_.cut || guest_.status != kKilledStatus) {
    SayError(absl::StrCat("QEMU had ended on its own as its marker was read, ",
                          "with the status ", guest_.status,
                          ", so it was not cut"));
    return Ends(Fail("QEMU was not killed at the cut"));
  }
  ASSIGN_OR_RETURN(bool flight_fails, FlightCheckFails());
  if (flight_fails) return Ends(Fail("flight check"));
  Say(absl::StrCat("run-qemu.sh: QEMU killed at '", options_.kill_on, "'"));
  return Passed("PASS (killed at the cut)");
}

// The verdict of a normal boot: what fails it whatever its own checks said,
// then those.
absl::StatusOr<BootEnd> Boot::Judge() {
  CostReport cost = ReadCost(console_);
  for (std::string_view line : cost.lines) {
    Say(absl::StrCat("run-qemu.sh: cost: ", line));
  }
  // A guest that ran out of memory says so, whatever else failed: the fix is a
  // bigger `mem=`, not a search for the check that lost its process.
  constexpr int kOutOfMemory = 10;
  ASSIGN_OR_RETURN(int memory,
                   host_.Run(host_.Probe({"--boot-check", mem_, log_})));
  if (memory == kOutOfMemory) return Ends(Fail("guest out of memory"));
  if (memory != 0) return Failed();
  MemoryReport report = ReadMemory(console_, mem_);
  Say(absl::StrCat("run-qemu.sh: ", report.line));
  for (std::string_view warning : report.warnings) SayError(warning);
  ASSIGN_OR_RETURN(std::optional<BootEnd> failed, JudgeKernel());
  if (failed.has_value()) return *std::move(failed);
  ASSIGN_OR_RETURN(
      failed,
      JudgeInvariants(
          "ERROR: dcfs found an invariant violated; the first such line:",
          "dcfs invariant violated"));
  if (failed.has_value()) return *std::move(failed);
  if (cost.disks_not_measured) {
    SayError(
        "ERROR: disk counts not measured: the COST line has no disk counts "
        "(reads=?) for a test that names a disk: the counters found none "
        "(test/qemu/cost_report.cc)");
    return Ends(Fail("disk counts not measured"));
  }
  ASSIGN_OR_RETURN(bool flight_fails, FlightCheckFails());
  if (flight_fails) return Ends(Fail("flight check"));
  return JudgeTests();
}

// The verdict of the guest's own checks.
absl::StatusOr<BootEnd> Boot::JudgeTests() {
  if (!options_.unit) {
    bool passed = console_.LastWith("ALL-TESTS-PASSED").has_value() &&
                  !console_.LastWith("TEST-FAILED").has_value();
    return passed ? Passed("PASS") : Failed();
  }
  absl::optional_ref<const std::string> exit =
      console_.LastWith("DCFS-TEST-EXIT=");
  if (!exit.has_value() || !absl::StartsWith(*exit, "DCFS-TEST-EXIT=0")) {
    return Failed();
  }
  double start = 0;
  double end = 0;
  bool times = absl::SimpleAtod(start_, &start) && absl::SimpleAtod(end_, &end);
  return Passed(times ? absl::StrFormat("PASS (%.3fs)", end - start) : "PASS");
}

absl::StatusOr<BootEnd> Boot::Run() {
  RETURN_IF_ERROR(Prepare());
  RETURN_IF_ERROR(RunQemu());
  if (!options_.kill_on.empty()) return JudgeCut();
  RETURN_IF_ERROR(CollectCoverage());
  Say("");
  RETURN_IF_ERROR(ReportTime());
  return Judge();
}

absl::Status Boot::Save() {
  options_.AddWords(SnapshotWord());
  RETURN_IF_ERROR(Prepare());
  // The kernel can fail to measure the TSC on a busy machine, and gives it up
  // then. Told a rate it has nothing to measure. The one of the machine that
  // resumes the guest replaces it.
  ASSIGN_OR_RETURN(uint32_t khz, tsc_.Khz());
  absl::StrAppend(&command_line_, " tsc_early_khz=", khz);
  ASSIGN_OR_RETURN(std::vector<std::string> arguments, QemuArguments());
  // A guest that never comes to its read sends no event: its limit ends it.
  std::vector<std::string> argv = {host_.Tool("timeout"),
                                   absl::StrCat(limit_seconds_)};
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  for (std::string &word : SavingArguments()) argv.push_back(std::move(word));
  absl::Status saved = SaveSnapshot({.argv = std::move(argv),
                                     .variables = host_.Variables(),
                                     .log = log_,
                                     .snapshot = options_.save_snapshot});
  if (saved.ok()) return absl::OkStatus();
  if (absl::StatusOr<std::string> console = ReadFileToString(log_);
      console.ok()) {
    Say(*console);
  }
  return saved;
}

// A run: one boot, or several over one set of disk images.
class Runner {
 public:
  Runner(RunQemuHost host, RunQemuOptions options)
      : host_(std::move(host)), options_(std::move(options)) {}

  // The exit status.
  absl::StatusOr<int> Run();

 private:
  // The boot with the options `options`; one that could not be made has failed,
  // having said why.
  BootEnd RunBoot(RunQemuOptions options) const;
  absl::Status SetDeadline();
  absl::StatusOr<bool> OutOfTime() const;
  absl::StatusOr<int> CompareSkips() const;
  absl::StatusOr<int> RunBoots();
  absl::StatusOr<std::string> RunScenario(const std::string &scenario);
  absl::StatusOr<int> RunPowerCuts();

  RunQemuHost host_;
  RunQemuOptions options_;
  int64_t limit_seconds_ = 0;
  // When the guests' time ends, if Bazel has a limit for the test.
  std::optional<int64_t> deadline_;
};

BootEnd Runner::RunBoot(RunQemuOptions options) const {
  absl::StatusOr<BootEnd> end =
      Boot(host_, std::move(options), limit_seconds_).Run();
  if (end.ok()) return *std::move(end);
  SayError(end.status().ToString());
  return {};
}

// The boots of one test have one limit between them.
absl::Status Runner::SetDeadline() {
  int seconds = 0;
  if (!absl::SimpleAtoi(host_.Get("TEST_TIMEOUT"), &seconds)) {
    host_.Set("DCFS_RUN_DEADLINE", "");
    return absl::OkStatus();
  }
  ASSIGN_OR_RETURN(int64_t now, host_.AskProbeNumber({"--epoch"}));
  deadline_ = now + limit_seconds_;
  host_.Set("DCFS_RUN_DEADLINE", absl::StrCat(*deadline_));
  return absl::OkStatus();
}

// Whether none of the time is left: no boot is started then. The test is a
// suspected hang and says so while it still can.
absl::StatusOr<bool> Runner::OutOfTime() const {
  if (!deadline_.has_value()) return false;
  ASSIGN_OR_RETURN(int64_t now, host_.AskProbeNumber({"--epoch"}));
  return *deadline_ <= now;
}

// Compares the skips over all the boots; the probe's status.
absl::StatusOr<int> Runner::CompareSkips() const {
  std::string logs = host_.Get("TEST_UNDECLARED_OUTPUTS_DIR");
  if (logs.empty()) logs = host_.Get("TEST_TMPDIR");
  return host_.Run(host_.Probe(
      {"--skips", absl::StrCat("--expected-skips=", options_.expected_skips),
       logs}));
}

// Each boot is a complete run, with the verdict of any boot.
absl::StatusOr<int> Runner::RunBoots() {
  RunQemuOptions options = options_;
  options.keep_disks = absl::StrCat(host_.Get("TEST_TMPDIR"), "/boots-disks");
  RemoveAll(options.keep_disks);
  RETURN_IF_ERROR(SetDeadline());
  for (int k = 1; k <= options_.boots; ++k) {
    std::string which = absl::StrCat("boot ", k, " of ", options_.boots);
    ASSIGN_OR_RETURN(bool out_of_time, OutOfTime());
    if (out_of_time) {
      Say(absl::StrCat("== RESULT: HANG-SUSPECTED (no time for ", which,
                       ") =="));
      return 1;
    }
    Say(absl::StrCat("run-qemu.sh: ", which));
    options.log_name = absl::StrCat("boot", k, ".log");
    options.cmdline =
        absl::StrCat("dcfs_boot=", k, " dcfs_boots=", options_.boots);
    if (!options_.cmdline.empty()) options.AddWords(options_.cmdline);
    BootEnd end = RunBoot(options);
    if (end.status != 0) {
      std::string_view verdict = end.hung ? "HANG-SUSPECTED" : "FAIL";
      Say(absl::StrCat("run-qemu.sh: ", which, ": ", verdict));
      Say(absl::StrCat("== RESULT: ", verdict, " (", which, ") =="));
      return 1;
    }
  }
  ASSIGN_OR_RETURN(int differ, CompareSkips());
  if (differ != 0) {
    Say(absl::StrCat("== RESULT: ", kSkipsDiffer, ") =="));
    return 1;
  }
  Say("== RESULT: PASS ==");
  return 0;
}

// The two boots of one power cut over the same disk images: the first is killed
// when the guest says so, and the second checks what it left. Returns what to
// say of it: PASS, HANG-SUSPECTED (...) or FAIL (...).
absl::StatusOr<std::string> Runner::RunScenario(const std::string &scenario) {
  constexpr std::string_view kNoTime = "HANG-SUSPECTED (no time left)";
  auto say = [&scenario](std::string_view what) {
    Say(absl::StrCat("run-qemu.sh: power cut '", scenario, "': ", what));
  };
  RunQemuOptions options = options_;
  options.keep_disks = absl::StrCat(host_.Get("TEST_TMPDIR"), "/cut-disks");
  RemoveAll(options.keep_disks);
  auto words = [&](int boot) {
    options.cmdline = absl::StrCat("dcfs_cut=kill dcfs_scenario=", scenario,
                                   " dcfs_boot=", boot);
    if (!options_.cmdline.empty()) options.AddWords(options_.cmdline);
    options.log_name = absl::StrCat("boot", boot, "-", scenario, ".log");
  };
  say("boot 1, killed at the cut");
  ASSIGN_OR_RETURN(bool out_of_time, OutOfTime());
  if (out_of_time) return std::string(kNoTime);
  words(1);
  options.kill_on = kCutMarker;
  BootEnd first = RunBoot(options);
  if (first.status != 0) {
    return first.watchdog.empty()
               ? std::string("FAIL (boot 1 never reached the cut)")
               : absl::StrCat("HANG-SUSPECTED (", first.watchdog, ")");
  }
  say("boot 2, the checks");
  ASSIGN_OR_RETURN(out_of_time, OutOfTime());
  if (out_of_time) return std::string(kNoTime);
  words(2);
  options.kill_on = options_.kill_on;
  BootEnd second = RunBoot(options);
  if (second.status == 0) return std::string("PASS");
  return absl::StrCat(second.hung ? "HANG-SUSPECTED" : "FAIL",
                      " (the checks after the cut)");
}

// FAIL if any scenario failed; HANG-SUSPECTED if limits were all that stopped
// the ones that did not pass.
absl::StatusOr<int> Runner::RunPowerCuts() {
  RETURN_IF_ERROR(SetDeadline());
  std::string verdict = "PASS";
  for (const std::string &scenario : options_.power_cuts) {
    ASSIGN_OR_RETURN(std::string result, RunScenario(scenario));
    Say(absl::StrCat("run-qemu.sh: power cut '", scenario, "': ", result));
    if (absl::StartsWith(result, "FAIL")) {
      verdict = "FAIL";
    } else if (result != "PASS" && verdict == "PASS") {
      verdict = "HANG-SUSPECTED";
    }
  }
  if (verdict == "PASS") {
    ASSIGN_OR_RETURN(int differ, CompareSkips());
    if (differ != 0) verdict = absl::StrCat(kSkipsDiffer, ")");
  }
  Say(absl::StrCat("== RESULT: ", verdict, " =="));
  return verdict == "PASS" ? 0 : 1;
}

absl::StatusOr<int> Runner::Run() {
  if (host_.Get("TEST_TMPDIR").empty()) {
    ASSIGN_OR_RETURN(std::string directory,
                     MakeTempDirectory("/tmp", "run-qemu-"));
    host_.Set("TEST_TMPDIR", directory);
  }
  ASSIGN_OR_RETURN(
      limit_seconds_,
      host_.AskProbeNumber({"--guest-limit", host_.Get("TEST_TIMEOUT")}));
  if (!options_.save_snapshot.empty()) {
    RETURN_IF_ERROR(Boot(host_, options_, limit_seconds_).Save());
    return 0;
  }
  if (options_.boots > 1) return RunBoots();
  if (!options_.power_cuts.empty()) return RunPowerCuts();
  return RunBoot(options_).status;
}

absl::StatusOr<int> Main(std::span<const std::string> arguments) {
  ASSIGN_OR_RETURN(Environment environment, EnvironmentOfThisProcess());
  ASSIGN_OR_RETURN(RunQemuHost host, RunQemuHost::Make(environment));
  ASSIGN_OR_RETURN(RunQemuOptions options, ParseRunQemuOptions(arguments));
  return Runner(std::move(host), std::move(options)).Run();
}

}  // namespace
}  // namespace dcfs

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      dcfs::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::StatusOr<int> status =
      dcfs::Main(std::vector<std::string>(arguments.begin(), arguments.end()));
  if (status.ok()) return *status;
  dcfs::SayError(status.status().ToString());
  return 1;
}
