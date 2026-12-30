// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest_trial.h"

#include <optional>
#include <string>
#include <string_view>

#include "absl/container/btree_set.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "test/qemu/skip_check.h"

namespace dcfs {
namespace {

std::string_view ShellCase(std::string_view line) {
  if (!absl::ConsumePrefix(&line, "TEST ")) return {};
  auto space = line.find(' ');
  if (space == std::string_view::npos) return {};
  std::string_view result = line.substr(space + 1);
  result = result.substr(0, result.find(' '));
  if (result == "PASS" || result == "FAIL" || result == "SKIP") {
    return line.substr(0, space);
  }
  return {};
}

std::optional<double> RealSeconds(std::string_view line) {
  if (!absl::ConsumePrefix(&line, "uml_runner: guest wall ") &&
      !absl::ConsumePrefix(&line, "run-qemu.sh: time: guest wall ")) {
    return std::nullopt;
  }
  double seconds = 0;
  if (!absl::SimpleAtod(line.substr(0, line.find(' ')), &seconds)) {
    return std::nullopt;
  }
  return seconds;
}

}  // namespace

GuestTrialStats ReadGuestTrialStats(std::string_view output) {
  absl::btree_set<std::string> cases;
  absl::btree_set<std::string> skips;
  std::optional<double> real_seconds;
  for (std::string_view raw : absl::StrSplit(output, '\n')) {
    std::string line = PlainLine(raw);
    std::string_view name = RanCase(line);
    if (name.empty()) name = ShellCase(line);
    if (!name.empty()) cases.emplace(name);
    if (auto skipped = SkippedCheck(line)) {
      skips.insert(skipped->first);
    }
    if (auto seconds = RealSeconds(line)) {
      real_seconds = real_seconds ? *real_seconds + *seconds : *seconds;
    }
  }
  return {
      .cases = cases.size(),
      .skips = skips.size(),
      .real_seconds = real_seconds,
  };
}

}  // namespace dcfs
