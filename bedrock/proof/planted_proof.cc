// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/planted_proof.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {

absl::btree_set<int> MistakesIn(std::string_view module) {
  static const absl::NoDestructor<RE2> kSwitch(
      R"(call [^\n]*@PlantedInProof_\([^\n)]*?(\d+)\))");
  absl::btree_set<int> numbers;
  int number = 0;
  while (RE2::FindAndConsume(&module, *kSwitch, &number)) {
    numbers.insert(number);
  }
  return numbers;
}

std::string WithMistakeOn(std::string_view module, int number) {
  // What PlantedInProof_ compares with, a number that no mistake has.
  return absl::StrReplaceAll(
      module, {{", 1234567890\n", absl::StrCat(", ", number, "\n")}});
}

absl::StatusOr<int> MistakeOfRun(
    std::optional<std::string_view> run_number,
    std::optional<std::string_view> planted_numbers) {
  if (!run_number.has_value()) return 0;
  int number = 0;
  if (!absl::SimpleAtoi(*run_number, &number) || number < 1) {
    return InvalidArgumentErrorBuilder()
           << "TEST_RUN_NUMBER is '" << *run_number << "'";
  }
  if (!planted_numbers.has_value()) return number;
  std::vector<std::string_view> list =
      absl::StrSplit(*planted_numbers, ',', absl::SkipEmpty());
  auto at = static_cast<size_t>(number) - 1;
  if (at >= list.size()) return 0;
  if (!absl::SimpleAtoi(list[at], &number)) {
    return InvalidArgumentErrorBuilder()
           << "--planted_numbers is '" << *planted_numbers << "'";
  }
  return number;
}

}  // namespace bedrock
