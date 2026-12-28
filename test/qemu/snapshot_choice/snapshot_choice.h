// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_SNAPSHOT_CHOICE_SNAPSHOT_CHOICE_H_
#define TEST_QEMU_SNAPSHOT_CHOICE_SNAPSHOT_CHOICE_H_

// Which guests may resume from a snapshot (/test/qemu/README.md, "Guests
// from a snapshot"): those whose machine is the saved one.
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace dcfs {

// What decides whether a run that is given a snapshot resumes from it.
struct SnapshotFacts {
  bool turned_off = false;   // DCFS_SNAPSHOT=0
  bool kvm = false;          // whose CPU is that of the machine
  bool sets_memory = false;  // DCFS_MEM
  uint32_t cpus = 1;
  bool has_disk = false;
  bool has_boot_files = false;   // in an archive besides the test's own
  bool has_kernel_word = false;  // FirstKernelWord found one
};

enum class WhyBoot : uint8_t {
  kResumes,
  kTurnedOff,
  kKvm,
  kMemory,
  kCpus,
  kDisk,
  kBootFiles,
  kKernelWord,
};

constexpr WhyBoot WhyItBoots(const SnapshotFacts &facts) {
  if (facts.turned_off) return WhyBoot::kTurnedOff;
  if (facts.kvm) return WhyBoot::kKvm;
  if (facts.sets_memory) return WhyBoot::kMemory;
  if (facts.cpus != 1) return WhyBoot::kCpus;
  if (facts.has_disk) return WhyBoot::kDisk;
  if (facts.has_boot_files) return WhyBoot::kBootFiles;
  if (facts.has_kernel_word) return WhyBoot::kKernelWord;
  return WhyBoot::kResumes;
}

// The words that guest/init and its programs read, which a guest that resumes
// is given too.
inline constexpr std::string_view kOurWords = "dcfs_";

// The first word of the kernel command line `line` that is not one of ours, so
// that only a kernel that boots reads it; empty if there is none.
constexpr std::string_view FirstKernelWord(std::string_view line) {
  size_t start = 0;
  while (start < line.size()) {
    size_t end = start;
    while (end < line.size() && line[end] != ' ') ++end;
    std::string_view word = line.substr(start, end - start);
    if (!word.empty() && !word.starts_with(kOurWords)) return word;
    start = end + 1;
  }
  return {};
}

}  // namespace dcfs

#endif  // TEST_QEMU_SNAPSHOT_CHOICE_SNAPSHOT_CHOICE_H_
