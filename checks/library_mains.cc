// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/library_mains.h"

#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr Rule kMainRule("docs/rules/style/flags-in-main-only.md");

}  // namespace

std::vector<Refusal> LibraryDefinesMain(std::string_view path,
                                        std::string_view text,
                                        std::string_view label) {
  static const absl::NoDestructor<RE2> kMain(
      R"((?m)^int\s+main\s*\([^;{]*\)\s*\{)");
  static const absl::NoDestructor<RE2> kFlag(
      R"(\bABSL_(?:RETIRED_|DECLARE_)?FLAG\s*\(|\babsl::(?:Get|Set)Flag\b)");
  if (!path.ends_with(".cc") || !RE2::PartialMatch(text, *kMain) ||
      !RE2::PartialMatch(text, *kFlag)) {
    return {};
  }
  return {Refusal(
      Phrase::About(path,
                    "defines main and names a flag, and is a source of the "
                    "cc_library ",
                    label),
      Phrase("make that target a cc_binary or a cc_test, or take the flag or "
             "main out of the file"),
      kMainRule)};
}

}  // namespace groundrules
