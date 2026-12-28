// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/run_qemu_options.h"

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"

namespace dcfs {
namespace {

// Takes the value of the option at `at` and moves `at` onto it.
absl::StatusOr<std::string> TakeValue(std::span<const std::string> arguments,
                                      size_t &at) {
  if (at + 1 >= arguments.size()) {
    return InvalidArgumentErrorBuilder() << arguments[at] << " takes a value";
  }
  return arguments[++at];
}

absl::StatusOr<int> ParseBoots(std::string_view text) {
  int boots = 0;
  if (!absl::c_all_of(text, absl::ascii_isdigit) ||
      !absl::SimpleAtoi(text, &boots) || boots < 1) {
    return InvalidArgumentErrorBuilder()
           << "--boots takes a number of boots, 1 or more (got '" << text
           << "')";
  }
  return boots;
}

// Takes the options of the whole run out of `arguments`; returns the rest.
absl::StatusOr<std::vector<std::string>> TakeRunOptions(
    std::span<const std::string> arguments, RunQemuOptions &options) {
  std::vector<std::string> rest;
  for (size_t at = 0; at < arguments.size(); ++at) {
    std::string_view argument = arguments[at];
    if (argument == "--power-cut") {
      ASSIGN_OR_RETURN(std::string scenarios, TakeValue(arguments, at));
      options.power_cuts = absl::StrSplit(scenarios, ',', absl::SkipEmpty());
    } else if (argument == "--boots") {
      ASSIGN_OR_RETURN(std::string boots, TakeValue(arguments, at));
      ASSIGN_OR_RETURN(options.boots, ParseBoots(boots));
    } else if (absl::ConsumePrefix(&argument, "--expected-skips=")) {
      options.expected_skips = argument;
    } else {
      rest.push_back(arguments[at]);
    }
  }
  return rest;
}

// Reads the option at `at` into `options`; false if it is none.
absl::StatusOr<bool> TakeBootOption(std::span<const std::string> arguments,
                                    size_t &at, RunQemuOptions &options) {
  std::string_view name = arguments[at];
  if (name == "--unit") {
    options.unit = true;
    return true;
  }
  if (name == "--cmdline") {
    ASSIGN_OR_RETURN(std::string words, TakeValue(arguments, at));
    options.AddWords(words);
    return true;
  }
  if (name == "--modules" || name == "--scripts") {
    ASSIGN_OR_RETURN(options.archives.emplace_back(), TakeValue(arguments, at));
    return true;
  }
  if (name == "--cov-object") {
    ASSIGN_OR_RETURN(options.cov_objects.emplace_back(),
                     TakeValue(arguments, at));
    return true;
  }
  auto places = std::to_array<std::pair<std::string_view, std::string &>>(
      {{"--rootfs", options.rootfs},
       {"--systemd-image", options.systemd_image},
       {"--qemu-img", options.qemu_img},
       {"--out-disk", options.out_disk},
       {"--mem", options.mem},
       {"--cpus", options.cpus},
       {"--ram-disks", options.ram_disks},
       {"--expect-kernel-failure", options.expect_kernel_failure},
       {"--kill-on", options.kill_on},
       {"--keep-disks", options.keep_disks},
       {"--log-name", options.log_name},
       {"--flight-check", options.flight_check},
       {"--snapshot", options.snapshot},
       {"--save-snapshot", options.save_snapshot},
       {"--test-archive", options.test_archive},
       {"--cov-llvm-profdata", options.cov_profdata},
       {"--cov-llvm-cov", options.cov_llvm_cov},
       {"--cov-collect", options.cov_collect},
       {"--qemu", options.qemu},
       {"--qboot", options.qboot},
       {"--mke2fs", options.mke2fs},
       {"--mke2fs-conf", options.mke2fs_conf},
       {"--mkfs-xfs", options.mkfs_xfs},
       {"--mkfs-btrfs", options.mkfs_btrfs}});
  for (auto &[option, place] : places) {
    if (name != option) continue;
    ASSIGN_OR_RETURN(place, TakeValue(arguments, at));
    return true;
  }
  return false;
}

// The kernel, the initramfs, a script's name unless --unit, and the disks.
absl::Status TakeOperands(std::span<const std::string> operands,
                          RunQemuOptions &options) {
  constexpr size_t kImages = 2;
  size_t wanted = options.unit ? kImages : kImages + 1;
  if (operands.size() < wanted) {
    return InvalidArgumentErrorBuilder()
           << "want a kernel, an initramfs and, without --unit, the name of a "
              "guest script; got "
           << operands.size() << " operands";
  }
  options.kernel = operands[0];
  options.initramfs = operands[1];
  if (!options.unit) options.guest_script = operands[2];
  std::span<const std::string> disks = operands.subspan(wanted);
  options.disks.assign(disks.begin(), disks.end());
  return absl::OkStatus();
}

absl::Status CheckTools(const RunQemuOptions &options) {
  if (options.qemu.empty() || options.qboot.empty()) {
    return InvalidArgumentErrorBuilder()
           << "--qemu <qemu-system-x86_64> and --qboot <qboot.rom> are "
              "required "
              "(they must be the //test/env targets, not a host lookup)";
  }
  if (options.mke2fs.empty() || options.mke2fs_conf.empty() ||
      options.mkfs_xfs.empty() || options.mkfs_btrfs.empty()) {
    return InvalidArgumentErrorBuilder()
           << "--mke2fs, --mke2fs-conf, --mkfs-xfs and --mkfs-btrfs are "
              "required "
              "(the //test/env wrapper targets, not a host lookup)";
  }
  for (std::string_view tool : {options.mke2fs, options.mke2fs_conf,
                                options.mkfs_xfs, options.mkfs_btrfs}) {
    RETURN_IF_ERROR(RefuseHostPath(absl::StrCat("'", tool, "'"), tool,
                                   "a Bazel-built //third_party target"));
  }
  RETURN_IF_ERROR(
      RefuseHostPath(absl::StrCat("qemu binary '", options.qemu, "'"),
                     options.qemu, "a Bazel-built target"));
  return RefuseHostPath(absl::StrCat("qboot rom '", options.qboot, "'"),
                        options.qboot,
                        "the Bazel-built //test/env:qboot target");
}

// The guest that is saved is a unit test's, with no device but the disk of a
// run, and one that resumes can have no other.
absl::Status CheckSnapshot(const RunQemuOptions &options) {
  if (options.snapshot.empty() && options.save_snapshot.empty()) {
    return absl::OkStatus();
  }
  if (options.unit && options.disks.empty() && options.rootfs.empty() &&
      options.flight_check.empty() && options.kill_on.empty() &&
      options.power_cuts.empty()) {
    return absl::OkStatus();
  }
  return InvalidArgumentErrorBuilder()
         << "--snapshot and --save-snapshot are for --unit, with no disk, "
            "--rootfs, --flight-check, --kill-on or --power-cut";
}

}  // namespace

void RunQemuOptions::AddWords(std::string_view words) {
  absl::StrAppend(&cmdline, cmdline.empty() ? "" : " ", words);
}

absl::StatusOr<RunQemuOptions> ParseRunQemuOptions(
    std::span<const std::string> arguments) {
  RunQemuOptions options;
  ASSIGN_OR_RETURN(std::vector<std::string> rest,
                   TakeRunOptions(arguments, options));
  size_t at = 0;
  for (; at < rest.size(); ++at) {
    ASSIGN_OR_RETURN(bool taken, TakeBootOption(rest, at, options));
    if (!taken) break;
  }
  bool several = options.boots > 1 || !options.power_cuts.empty();
  if (several && !options.ram_disks.empty()) {
    return InvalidArgumentErrorBuilder()
           << "--ram-disks excludes --boots and --power-cut (the disks must "
              "outlive "
              "the guest)";
  }
  if (options.boots > 1 && !options.power_cuts.empty()) {
    return InvalidArgumentErrorBuilder()
           << "--boots and --power-cut exclude each other";
  }
  RETURN_IF_ERROR(TakeOperands(std::span(rest).subspan(at), options));
  return options;
}

absl::Status CheckRunQemuOptions(const RunQemuOptions &options) {
  RETURN_IF_ERROR(CheckTools(options));
  // The opt-in is deliberate: it names the guest script, which must be this
  // test's own, or says that the test is a program, which has none.
  if (!options.expect_kernel_failure.empty() &&
      options.expect_kernel_failure !=
          (options.unit ? "unit" : options.guest_script)) {
    return InvalidArgumentErrorBuilder()
           << "--expect-kernel-failure must name this test's guest script or, "
              "with --unit, be 'unit' (got '"
           << options.expect_kernel_failure << "', test '"
           << (options.unit ? "<unit>" : options.guest_script) << "')";
  }
  if (!options.ram_disks.empty() && (options.unit || !options.rootfs.empty() ||
                                     !options.systemd_image.empty())) {
    return InvalidArgumentErrorBuilder()
           << "--ram-disks is for an e2e test with neither --rootfs nor "
              "--systemd-image";
  }
  if (!options.out_disk.empty() &&
      (options.unit || !options.systemd_image.empty())) {
    return InvalidArgumentErrorBuilder()
           << "--out-disk is for a guest script that guest/init runs";
  }
  RETURN_IF_ERROR(CheckSnapshot(options));
  if (options.systemd_image.empty()) return absl::OkStatus();
  if (options.qemu_img.empty() || !options.rootfs.empty()) {
    return InvalidArgumentErrorBuilder()
           << "--systemd-image needs --qemu-img, and excludes --rootfs";
  }
  return RefuseHostPath(absl::StrCat("'", options.qemu_img, "'"),
                        options.qemu_img,
                        "the Bazel-built //test/env:qemu_img target");
}

absl::Status RefuseHostPath(std::string_view subject, std::string_view path,
                            std::string_view wanted) {
  for (std::string_view directory : {"/usr/", "/bin/", "/sbin/"}) {
    if (absl::StartsWith(path, directory)) {
      return InvalidArgumentErrorBuilder()
             << subject << " looks like a host path, not " << wanted;
    }
  }
  return absl::OkStatus();
}

}  // namespace dcfs
