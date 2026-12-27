// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/run_qemu_disks.h"

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/run_qemu_host.h"
#include "test/qemu/run_qemu_options.h"

namespace dcfs {
namespace {

// Every disk is cache=unsafe: QEMU acknowledges the guest's flushes without an
// fdatasync on the host. A raw image's contents are the same either way (QEMU
// keeps no write cache of its own for raw, so a killed QEMU leaves every write
// in the image); only a crash of the host itself would differ, and no test
// crashes the host. The host's fdatasyncs made a disk-heavy test wait on the
// executor's disk: 491 s of guest wall for 104 s of host CPU on 2026-12-16, and
// 36 s for 35 with this.
constexpr std::string_view kRaw = ",format=raw,if=none,cache=unsafe";
constexpr std::string_view kSystemdDrive = "sysd";

struct DiskSpec {
  std::string device;
  std::string fstype;
  std::string size;
  std::string mkfs_options;
};

// The specs by the index of their device's letter ('a' is 0).
using DiskSpecs = absl::btree_map<int, DiskSpec>;

struct SpecsByBus {
  DiskSpecs blocks;  // vd<letter>
  DiskSpecs scsis;   // sd<letter>, which are numbered apart
};

absl::Status AddSpec(std::string_view text, SpecsByBus &specs) {
  constexpr size_t kFields = 4;
  constexpr size_t kNameLength = 3;
  std::vector<std::string> fields =
      absl::StrSplit(text, absl::MaxSplits(':', kFields - 1));
  if (fields.size() + 1 < kFields) {
    return InvalidArgumentErrorBuilder()
           << "'" << text
           << "' is not a disk (<device>:<fstype>:<size>[:<mkfs options>])";
  }
  fields.resize(kFields);
  DiskSpec spec = {.device = fields[0],
                   .fstype = fields[1],
                   .size = fields[2],
                   .mkfs_options = fields[kFields - 1]};
  if (!spec.mkfs_options.empty() && spec.fstype != "ext4") {
    return InvalidArgumentErrorBuilder()
           << "mkfs options are only supported for ext4 ('" << text << "')";
  }
  bool block = absl::StartsWith(spec.device, "vd");
  if (spec.device.size() != kNameLength || spec.device.back() < 'a' ||
      spec.device.back() > 'z' ||
      (!block && !absl::StartsWith(spec.device, "sd"))) {
    return InvalidArgumentErrorBuilder()
           << "'" << spec.device
           << "' is not a disk name (vd<letter> or sd<letter>)";
  }
  int index = spec.device.back() - 'a';
  std::string device = spec.device;
  if (!(block ? specs.blocks : specs.scsis).emplace(index, spec).second) {
    return InvalidArgumentErrorBuilder() << "two disks are '" << device << "'";
  }
  return absl::OkStatus();
}

// The disks of --ram-disks as the guest's word for them, with the sizes in
// bytes: this is the one place that reads such a size, and the guest parses
// none.
absl::StatusOr<std::string> RamDisksWord(const SpecsByBus &specs,
                                         const std::string &log) {
  if (!specs.scsis.empty()) {
    return InvalidArgumentErrorBuilder()
           << "SCSI disks cannot be RAM disks (--ram-disks)";
  }
  std::string list;
  for (const auto &[index, spec] : specs.blocks) {
    if (!spec.mkfs_options.empty()) {
      return InvalidArgumentErrorBuilder()
             << "mkfs options are not supported for --ram-disks disks";
    }
    ASSIGN_OR_RETURN(int64_t bytes, ParseDiskSize(spec.size));
    absl::StrAppend(&list, list.empty() ? "" : ",", spec.device, ":",
                    spec.fstype, ":", bytes);
  }
  if (list.empty()) return list;
  RETURN_IF_ERROR(AppendText(absl::StrCat("run-qemu.sh: RAM disks: ", list,
                                          " (bytes; no image on the host)\n"),
                             log));
  return absl::StrCat(" dcfs_ramdisks=", list);
}

// The value of the last dcfs_xfs_mkfs= word of --cmdline (a comma list,
// xfs_mkfs_options.bzl): the features that xfsprogs 7.0 made by default and
// 6.13 (trixie) does not.
absl::StatusOr<std::string> XfsOptions(std::string_view cmdline) {
  constexpr std::string_view kWord = "dcfs_xfs_mkfs=";
  size_t at = cmdline.rfind(kWord);
  if (at != std::string_view::npos) {
    std::string_view rest = cmdline.substr(at + kWord.size());
    rest = rest.substr(0, rest.find(' '));
    if (!rest.empty()) return std::string(rest);
  }
  return InvalidArgumentErrorBuilder()
         << "an xfs disk needs --cmdline dcfs_xfs_mkfs=...";
}

absl::Status MakeSparse(const std::string &path, int64_t bytes) {
  RETURN_IF_ERROR(WriteStringToFile(path, ""));
  return BackingTruncate(path, bytes);
}

// The images and the arguments that attach them.
class DiskMaker {
 public:
  DiskMaker(const RunQemuHost &host, const RunQemuOptions &options,
            const std::string &directory, const std::string &log)
      : host_(host), options_(options), directory_(directory), log_(log) {}

  absl::Status Make(const SpecsByBus &specs);
  GuestDisks TakeDisks() { return std::move(disks_); }

 private:
  // The directory of the images that --keep-disks keeps for the next boot.
  const std::string &Kept() const {
    return options_.keep_disks.empty() ? directory_ : options_.keep_disks;
  }
  // Whether the image at `path` is an earlier boot's, to be used as it is.
  bool HasKept(const std::string &path) const {
    return !options_.keep_disks.empty() && FileSize(path).ok();
  }
  void Attach(std::string_view id, std::string_view file,
              std::string_view device);
  void AttachRaw(std::string_view id, std::string_view file,
                 std::string_view more = {}) {
    Attach(id, absl::StrCat(file, kRaw),
           absl::StrCat("virtio-blk-device,drive=", id, more));
  }
  // The letter of the next virtio-blk disk, whose number it takes.
  std::string NextLetter() { return {static_cast<char>('a' + next_++)}; }

  absl::Status MakeImage(const std::string &image, const DiskSpec &spec);
  absl::StatusOr<std::vector<std::string>> MkfsCommand(
      const std::string &image, const DiskSpec &spec) const;
  absl::Status MakeBlocks(const DiskSpecs &specs);
  absl::Status MakeScsis(const DiskSpecs &specs);
  absl::Status MakeRootfs();
  absl::Status MakeSystemd();
  absl::Status MakeCoverage();

  const RunQemuHost &host_;
  const RunQemuOptions &options_;
  const std::string &directory_;
  const std::string &log_;
  int next_ = 0;
  GuestDisks disks_;
};

void DiskMaker::Attach(std::string_view id, std::string_view file,
                       std::string_view device) {
  disks_.arguments.insert(disks_.arguments.end(),
                          {"-drive", absl::StrCat("id=", id, ",file=", file),
                           "-device", std::string(device)});
}

// Each UUID, and ext4's directory hash seed, is derived, not random
// (pressure_probe --mkfs: a seed and the device's name), so listings and inode
// numbers repeat from run to run. Only ext4's seed orders a listing (Linux
// 6.18.68 fs/ext4/hash.c: ext4fs_dirhash); xfs hashes names with no seed
// (fs/xfs/libxfs/xfs_da_btree.c: xfs_da_hashname) and btrfs lists in creation
// order (fs/btrfs/inode.c: btrfs_real_readdir, BTRFS_DIR_INDEX_KEY): their
// UUIDs are pinned too.
absl::StatusOr<std::vector<std::string>> DiskMaker::MkfsCommand(
    const std::string &image, const DiskSpec &spec) const {
  std::vector<std::string> question = {"--mkfs", spec.fstype, image};
  std::string program;
  if (spec.fstype == "ext4") {
    program = options_.mke2fs;
    std::vector<std::string> words =
        absl::StrSplit(spec.mkfs_options, ' ', absl::SkipEmpty());
    question.insert(question.end(), words.begin(), words.end());
  } else if (spec.fstype == "btrfs") {
    program = options_.mkfs_btrfs;
  } else if (spec.fstype == "xfs") {
    program = options_.mkfs_xfs;
    ASSIGN_OR_RETURN(question.emplace_back(), XfsOptions(options_.cmdline));
  } else {
    return InvalidArgumentErrorBuilder()
           << "unknown fstype '" << spec.fstype << "'";
  }
  ASSIGN_OR_RETURN(std::vector<std::string> command,
                   host_.AskProbeWords(std::move(question)));
  command.insert(command.begin(), program);
  command.push_back(image);
  return command;
}

absl::Status DiskMaker::MakeImage(const std::string &image,
                                  const DiskSpec &spec) {
  if (HasKept(image)) {
    Say(absl::StrCat("run-qemu.sh: keeping ", image));
    return absl::OkStatus();
  }
  ASSIGN_OR_RETURN(int64_t bytes, ParseDiskSize(spec.size));
  RETURN_IF_ERROR(MakeSparse(image, bytes));
  ASSIGN_OR_RETURN(std::vector<std::string> command, MkfsCommand(image, spec));
  ASSIGN_OR_RETURN(int status, host_.Run(command));
  if (status == 0) return absl::OkStatus();
  return FailedPreconditionErrorBuilder()
         << command[0] << " of " << image << " failed with status " << status;
}

// The disks in the order of their letters, a small unformatted one for each
// letter that is skipped, so that the guest's kernel finds each at its name.
// event_idx stays on (QEMU's default) for every virtio device: a disk of a
// one-CPU TCG guest sometimes stopped completing I/O (row F1499), because TCG
// emitted the guest's LOCK ADD (its memory fence) as a plain add without
// CF_PARALLEL, which the possible second CPU of -smp (run_qemu_main.cc) turns
// on. guest/virtio_event_idx_test.cc reads what the guest negotiated.
absl::Status DiskMaker::MakeBlocks(const DiskSpecs &specs) {
  constexpr int64_t kFillerBytes = int64_t{1} << 20;
  std::string block_size = host_.Get("DCFS_BLOCK_SIZE");
  if (!block_size.empty()) {
    block_size = absl::StrCat(",logical_block_size=", block_size,
                              ",physical_block_size=", block_size);
  }
  for (const auto &[index, spec] : specs) {
    for (; next_ < index; ++next_) {
      std::string filler = absl::StrCat(Kept(), "/filler-", next_, ".img");
      if (!HasKept(filler)) RETURN_IF_ERROR(MakeSparse(filler, kFillerBytes));
      AttachRaw(absl::StrCat("filler", next_), filler);
    }
    std::string image = absl::StrCat(Kept(), "/", spec.device, ".img");
    RETURN_IF_ERROR(MakeImage(image, spec));
    AttachRaw(spec.device, image, block_size);
    ++next_;
  }
  return absl::OkStatus();
}

// The SCSI disks behind one virtio-scsi controller, with a LUN each, the
// letter's. Only the controller takes a virtio-mmio slot: the microvm has four
// usable, the fifth device's interrupt is the RTC's (README.md, "SCSI disks").
absl::Status DiskMaker::MakeScsis(const DiskSpecs &specs) {
  if (specs.empty()) return absl::OkStatus();
  disks_.arguments.insert(disks_.arguments.end(),
                          {"-device", "virtio-scsi-device,id=scsi0"});
  for (const auto &[lun, spec] : specs) {
    std::string image = absl::StrCat(Kept(), "/", spec.device, ".img");
    RETURN_IF_ERROR(MakeImage(image, spec));
    Attach(spec.device, absl::StrCat(image, kRaw),
           absl::StrCat("scsi-hd,drive=", spec.device,
                        ",bus=scsi0.0,scsi-id=0,lun=", lun));
  }
  return absl::OkStatus();
}

// A copy of the image, not the image itself, which is a build's output: the
// guest writes to it, and the next run needs it as it was.
absl::Status DiskMaker::MakeRootfs() {
  if (options_.rootfs.empty()) return absl::OkStatus();
  std::string image = absl::StrCat(directory_, "/rootfs.img");
  RETURN_IF_ERROR(WriteStringToFile(image, ""));
  RETURN_IF_ERROR(AppendFile(options_.rootfs, image));
  std::string device = absl::StrCat("vd", NextLetter());
  AttachRaw(device, image);
  disks_.root_words = absl::StrCat(" dcfs_rootfs=/dev/", device);
  return absl::OkStatus();
}

// A released Debian cloud image that the guest boots with systemd as PID 1. It
// is never written: the disk is a qcow2 overlay on it, among the images that
// --keep-disks keeps, and guest/init is told its first partition, the root.
absl::Status DiskMaker::MakeSystemd() {
  if (options_.systemd_image.empty()) return absl::OkStatus();
  std::string overlay = absl::StrCat(Kept(), "/systemd.qcow2");
  if (HasKept(overlay)) {
    Say(absl::StrCat("run-qemu.sh: keeping ", overlay));
  } else {
    // The overlay names its image by an absolute path: it is read from
    // wherever QEMU runs.
    std::string image = options_.systemd_image;
    if (!absl::StartsWith(image, "/")) {
      ASSIGN_OR_RETURN(std::string here, syscalls::getcwd());
      image = absl::StrCat(here, "/", image);
    }
    ASSIGN_OR_RETURN(
        int status, host_.Run({options_.qemu_img, "create", "-q", "-f", "qcow2",
                               "-b", image, "-F", "qcow2", overlay}));
    if (status != 0) {
      return FailedPreconditionErrorBuilder()
             << "qemu-img could not make an overlay on "
             << options_.systemd_image;
    }
  }
  Attach(kSystemdDrive, absl::StrCat(overlay, ",format=qcow2,if=none"),
         absl::StrCat("virtio-blk-device,drive=", kSystemdDrive));
  disks_.root_words = absl::StrCat(" dcfs_systemd=/dev/vd", NextLetter(), "1");
  return AppendText(
      absl::StrCat("run-qemu.sh: systemd image: ", options_.systemd_image,
                   " (overlay ", overlay, ")\n"),
      log_);
}

// The disk that the guest writes a tar of its coverage profiles to
// (guest/init_report.h, DumpProfiles): the serial console moves about 8 KB/s,
// too slow for profiles of a few MB. Only `bazel coverage` sets COVERAGE_DIR,
// and only then are the tools given (coverage.bzl).
absl::Status DiskMaker::MakeCoverage() {
  constexpr int64_t kBytes = int64_t{256} << 20;
  if (host_.Get("COVERAGE_DIR").empty() || options_.cov_objects.empty() ||
      options_.cov_profdata.empty() || options_.cov_llvm_cov.empty() ||
      options_.cov_script.empty() || options_.cov_collect.empty()) {
    return absl::OkStatus();
  }
  disks_.coverage_image = absl::StrCat(directory_, "/coverage.img");
  RETURN_IF_ERROR(MakeSparse(disks_.coverage_image, kBytes));
  AttachRaw("covdisk", disks_.coverage_image);
  disks_.coverage_words = absl::StrCat(" dcfs_cov=/dev/vd", NextLetter());
  return absl::OkStatus();
}

absl::Status DiskMaker::Make(const SpecsByBus &specs) {
  if (!options_.keep_disks.empty() && !FileSize(Kept()).ok()) {
    RETURN_IF_ERROR(MakeDirectory(Kept()));
  }
  if (options_.ram_disks.empty()) {
    RETURN_IF_ERROR(MakeBlocks(specs.blocks));
    RETURN_IF_ERROR(MakeScsis(specs.scsis));
  } else {
    ASSIGN_OR_RETURN(disks_.ram_words, RamDisksWord(specs, log_));
  }
  RETURN_IF_ERROR(MakeRootfs());
  RETURN_IF_ERROR(MakeSystemd());
  if (!options_.out_disk.empty()) {
    AttachRaw("outdisk", options_.out_disk);
    disks_.out_words = absl::StrCat(" dcfs_out=/dev/vd", NextLetter());
  }
  return MakeCoverage();
}

}  // namespace

absl::StatusOr<GuestDisks> MakeGuestDisks(const RunQemuHost &host,
                                          const RunQemuOptions &options,
                                          const std::string &directory,
                                          const std::string &log) {
  SpecsByBus specs;
  for (std::string_view disk : options.disks) {
    RETURN_IF_ERROR(AddSpec(disk, specs));
  }
  DiskMaker maker(host, options, directory, log);
  RETURN_IF_ERROR(maker.Make(specs));
  return maker.TakeDisks();
}

}  // namespace dcfs
