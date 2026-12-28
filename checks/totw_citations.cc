// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/totw_citations.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/types/span.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

// The numbers in index.tsv of //third_party/abseil_tips.
constexpr std::array kPublished = {
    1,   3,   5,   10,  11,  18,  24,  36,  42,  45,  49,  55,  59,  61,
    64,  65,  74,  76,  77,  86,  88,  90,  93,  94,  99,  101, 103, 107,
    108, 109, 112, 116, 117, 119, 120, 122, 123, 124, 126, 130, 131, 134,
    135, 136, 140, 141, 142, 143, 144, 146, 147, 148, 149, 152, 153, 158,
    161, 163, 165, 166, 168, 171, 172, 173, 175, 176, 177, 180, 181, 182,
    186, 187, 188, 197, 198, 215, 218, 224, 227, 229, 231, 232, 234};

// The refusals of `file`, one for each citation of a tip that is not
// published.
std::vector<TreeRefusal> RefusalsOf(const SourceFile &file) {
  static const absl::NoDestructor<RE2> kCitation(
      R"((?i)((?:\btotw\s*[#/]?\s*|\btips?\s+of\s+the\s+week\s*#?\s*|)"
      R"(\babseil\.io/tips/)(\d+))\b)");
  static const absl::NoDestructor<RE2> kMoreOfTheNumber(R"([.-]\d)");
  std::vector<TreeRefusal> refusals;
  std::string_view rest = file.text;
  std::string_view citation;
  std::string_view digits;
  while (RE2::FindAndConsume(&rest, *kCitation, &citation, &digits)) {
    // A version or a date, not a tip.
    if (RE2::Consume(&rest, *kMoreOfTheNumber)) continue;
    int number = 0;
    if (absl::SimpleAtoi(digits, &number) &&
        absl::c_binary_search(PublishedTips(), number)) {
      continue;
    }
    std::string_view before = file.text.substr(
        0, static_cast<size_t>(citation.data() - file.text.data()));
    refusals.push_back(
        {.path = file.path,
         .refusal = Refusal(
             Phrase::About(absl::StrCat(file.path, ":",
                                        std::ranges::count(before, '\n') + 1),
                           "cites TotW #", digits,
                           ", which is not a published tip"),
             Phrase("cite one that `bazel build "
                    "@bedrock//third_party/abseil_tips:tips` lists"),
             Rule("docs/rules/style/precedence-abseil-tips.md"))});
  }
  return refusals;
}

}  // namespace

absl::Span<const int> PublishedTips() { return kPublished; }

std::vector<TreeRefusal> TotwCitations(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  for (const SourceFile &file : FilesOf(tree, [](std::string_view path) {
         return (IsCxxFile(path) || path.ends_with(".c") ||
                 path.ends_with(".md")) &&
                !path.starts_with("docs/plan/");
       })) {
    absl::c_move(RefusalsOf(file), std::back_inserter(refusals));
  }
  return refusals;
}

}  // namespace groundrules
