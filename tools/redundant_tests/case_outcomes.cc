// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/redundant_tests/case_outcomes.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "re2/re2.h"

namespace bedrock {

std::string AddCaseResults(std::string_view log, CaseResults &results) {
  // `[ RUN      ] Points/Suite.Case/3`, with colours or without. A line that
  // sums up at the end names a failed case again.
  static const absl::NoDestructor<RE2> kLine(
      R"((?m)^(?:\x1b\[[\d;]*m)?\[\s*(RUN|OK|FAILED|SKIPPED)\s*\])"
      R"((?:\x1b\[[\d;]*m|\s)+(?:\w+/)?([A-Za-z_]\w*)(?:/\w+)?\.(\w+))");
  std::string running;
  std::string_view what;
  std::string_view suite;
  std::string_view name;
  while (RE2::FindAndConsume(&log, *kLine, &what, &suite, &name)) {
    std::string test = std::string(suite) + "." + std::string(name);
    if (what == "RUN") {
      running = test;
      continue;
    }
    running.clear();
    if (what == "SKIPPED") continue;
    results[test].failed |= what == "FAILED";
  }
  if (!running.empty()) results[running].failed = true;
  return running;
}

void AddResults(int mistake, const CaseResults &results, CaseRecords &records) {
  for (const auto &[test, result] : results) {
    CaseRecord &record = records[test];
    (result.failed ? record.caught : record.missed).insert(mistake);
  }
}

std::vector<std::string> MayRepeat(const CaseRecords &records,
                                   std::string_view name) {
  auto own = records.find(name);
  std::vector<std::string> others;
  for (const auto &[other, record] : records) {
    if (other == name) continue;
    bool misses_one = own != records.end() &&
                      absl::c_any_of(own->second.caught, [&](int mistake) {
                        return record.missed.contains(mistake);
                      });
    if (!misses_one) others.push_back(other);
  }
  return others;
}

}  // namespace bedrock
