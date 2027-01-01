// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/crux_proofs.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "absl/container/btree_set.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"

namespace bedrock {
namespace {

constexpr std::string_view kLine = "\n; by crux: ";
constexpr std::string_view kOver = " over ";

void Add(std::string_view line, CruxProofs &proofs) {
  std::pair<std::string, std::string> sides =
      absl::StrSplit(line, absl::MaxSplits(kOver, 1));
  proofs[sides.first].insert(sides.second);
}

}  // namespace

std::string CruxProofLines(const CruxProofs &proofs) {
  std::string lines;
  for (const auto &[what, overs] : proofs) {
    for (const std::string &over : overs) {
      absl::StrAppend(&lines, kLine, what, kOver, over);
    }
  }
  return lines.empty() ? "" : absl::StrCat(lines, "\n");
}

CruxProofs CruxProofsIn(std::string_view program) {
  CruxProofs proofs;
  for (size_t at = program.find(kLine); at != std::string_view::npos;
       at = program.find(kLine, at + 1)) {
    std::string_view line = program.substr(at + kLine.size());
    Add(line.substr(0, line.find('\n')), proofs);
  }
  return proofs;
}

CruxProofs CruxProofsOf(std::string_view file) {
  CruxProofs proofs;
  for (std::string_view line : absl::StrSplit(file, '\n', absl::SkipEmpty())) {
    Add(line, proofs);
  }
  return proofs;
}

absl::btree_set<std::string> RestsOn(const CruxProofs &proofs,
                                     std::string_view what) {
  auto found = proofs.find(what);
  if (found != proofs.end()) return found->second;
  return {std::string(what)};
}

}  // namespace bedrock
