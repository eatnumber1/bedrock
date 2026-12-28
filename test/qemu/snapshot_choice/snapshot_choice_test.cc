// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which guests resume from a snapshot (snapshot_choice.h). Proved:
// - for all facts, a guest resumes only if none of them differs from the saved
//   guest's, and then always;
// - for every command line of kLine bytes, the word that is found is a whole
//   one and not ours, and if none is found then each word is ours.
//
// Not covered: a longer command line. That run_qemu gathers the facts from its
// environment and files is run_qemu_snapshot_test's.
#include "test/qemu/snapshot_choice/snapshot_choice.h"

#include <array>
#include <cstddef>
#include <string_view>

#include "bedrock/proof/proved_test.h"
#include "bedrock/syscalls_proof/any_bytes.h"

namespace dcfs {
namespace {

PROVED_TEST(SnapshotChoiceTest, OnlyTheSavedMachineResumes) {
  SnapshotFacts facts = {
      .turned_off = Either("turned_off"),
      .kvm = Either("kvm"),
      .sets_memory = Either("sets_memory"),
      .cpus = Any32("cpus"),
      .has_disk = Either("has_disk"),
      .has_boot_files = Either("has_boot_files"),
      .has_kernel_word = Either("has_kernel_word"),
  };
  bool differs = facts.kvm || facts.sets_memory || facts.cpus != 1 ||
                 facts.has_disk || facts.has_boot_files ||
                 facts.has_kernel_word;
  bool resumes = WhyItBoots(facts) == WhyBoot::kResumes;
  EXPECT_EQ(resumes, !facts.turned_off && !differs);
  SOMETIMES(resumes);
  SOMETIMES(!resumes);
}

// chosen: 8, a word of ours, a space and a word of the kernel's; 13 took crux
// nine minutes.
constexpr size_t kLine = 8;
constexpr std::string_view kOurs = "dcfs_";

bool IsOurs(std::string_view word) {
  if (word.size() < kOurs.size()) return false;
  for (size_t i = 0; i < kOurs.size(); ++i) {
    if (word[i] != kOurs[i]) return false;
  }
  return true;
}

PROOF(SnapshotChoiceTest, FindsAWordOfTheKernel) {
  std::array<char, kLine> bytes = {};
  FillWithAnyBytes(bytes);
  std::string_view line(bytes.data(), bytes.size());
  std::string_view found = FirstKernelWord(line);

  bool all_ours = true;
  bool found_one = false;  // a word of the kernel's where `found` is
  for (size_t at = 0; at < kLine; ++at) {
    if (bytes[at] == ' ' || (at > 0 && bytes[at - 1] != ' ')) continue;
    size_t end = at;
    while (end < kLine && bytes[end] != ' ') ++end;
    std::string_view word = line.substr(at, end - at);
    if (IsOurs(word)) continue;
    if (all_ours) {
      found_one = found.data() == word.data() && found.size() == word.size();
    }
    all_ours = false;
  }
  EXPECT_EQ(found.empty(), all_ours);
  EXPECT_TRUE(all_ours || found_one);
  bool begins_with_a_word = bytes[0] != ' ';
  bool found_later = !all_ours && found.data() != bytes.data();
  SOMETIMES(all_ours && begins_with_a_word);
  SOMETIMES(found_later && begins_with_a_word);
}

}  // namespace
}  // namespace dcfs
