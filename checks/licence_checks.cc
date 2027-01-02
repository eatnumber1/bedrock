// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/licence_checks.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "checks/source_tree.h"
#include "checks/table_rows.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr Rule kSpdxRule("docs/rules/licenses/spdx-licenses.md");

// What we own is under this one.
constexpr std::string_view kOurLicence = "PolyForm-Noncommercial-1.0.0";

// Whether `path` is of a kind that has a header. The inputs of the checks, some
// of them bad on purpose, have none.
bool HasLicenceHeader(std::string_view path) {
  static const absl::NoDestructor<RE2> kFixture(
      R"((?:^|/)[^/]*(?:testdata|fixtures)[^/]*/|^tools/style_matchers/)"
      R"(|^tools/mutation/fixture)");
  static const absl::NoDestructor<RE2> kSource(
      R"(.*\.(?:cc|h|c|py|sh|bzl|bazel|tla|java|tpl|sql|yml|yaml))"
      R"(|(?:.*/)?(?:BUILD|[^/]*\.bazelrc|\.clang-format|\.clang-tidy))"
      R"(|(?:.*/)?init)");
  return RE2::FullMatch(path, *kSource) && !RE2::PartialMatch(path, *kFixture);
}

// The whole expression of the header, `MIT OR GPL-2.0`, or empty.
std::string LicenceOf(std::string_view text) {
  static const absl::NoDestructor<RE2> kHeader(
      R"(^(?:#!.*\n)?.*SPDX-License-Identifier:[ \t]*)"
      R"((\S+(?:[ \t]+(?:AND|OR|WITH)[ \t]+\S+)*))");
  std::string licence;
  RE2::PartialMatch(text, *kHeader, &licence);
  return licence;
}

// Whether a part of the expression is a GPL or an LGPL.
bool IsCopyleft(std::string_view licence) {
  static const absl::NoDestructor<RE2> kCopyleft(R"((?:^|\s)\(*L?GPL-)");
  return RE2::PartialMatch(licence, *kCopyleft);
}

// A row of tools/third_party_files.txt: a path, its licence and its role.
struct ThirdPartyFile {
  std::string licence;
  std::string role;
};

using ThirdPartyFiles = absl::btree_map<std::string, ThirdPartyFile>;

ThirdPartyFiles ReadThirdPartyFiles(const SourceTree &tree) {
  // PATH | LICENCE | ROLE, as the header of the list says.
  constexpr size_t kFields = 3;
  ThirdPartyFiles files;
  for (std::vector<std::string> &row :
       TableRows(tree, "tools/third_party_files.txt")) {
    row.resize(std::max(row.size(), kFields));
    files[row[0]] = {.licence = row[1], .role = row[2]};
  }
  return files;
}

std::optional<Refusal> LicenceProblem(
    std::string_view path, std::string_view licence,
    const absl::btree_set<std::string> &allowed,
    const ThirdPartyFiles &third_party) {
  if (licence.empty()) {
    return Refusal(
        Phrase::About(path,
                      "has no SPDX-License-Identifier on line 1 (line 2 after "
                      "a shebang)"),
        Phrase("add the header: ours is ", kOurLicence,
               ", and code imported from elsewhere keeps its original "
               "licence, with a row in tools/third_party_files.txt"),
        kSpdxRule);
  }
  if (!allowed.contains(licence)) {
    return Refusal(
        Phrase::About(path, "is under ", licence,
                      ", which tools/licenses_allowed.txt does not allow"),
        Phrase("list the licence in tools/licenses_allowed.txt, or change the "
               "header"),
        kSpdxRule);
  }
  if (licence == kOurLicence) return std::nullopt;
  auto listed = third_party.find(path);
  if (listed == third_party.end()) {
    return Refusal(
        Phrase::About(path, "is ", licence,
                      " but is not listed in tools/third_party_files.txt"),
        Phrase("add a row for it to tools/third_party_files.txt"), kSpdxRule);
  }
  if (listed->second.licence != licence) {
    return Refusal(
        Phrase::About(path, "is ", licence, ", listed as ",
                      listed->second.licence,
                      " in tools/third_party_files.txt"),
        Phrase("make its row in tools/third_party_files.txt say ", licence),
        kSpdxRule);
  }
  if (IsCopyleft(licence) && listed->second.role != "test-only") {
    return Refusal(
        Phrase::About(path, "is ", licence,
                      " and must have role test-only in "
                      "tools/third_party_files.txt"),
        Phrase("set its role to test-only in tools/third_party_files.txt"),
        kSpdxRule);
  }
  return std::nullopt;
}

}  // namespace

std::vector<TreeRefusal> SpdxLicenses(const SourceTree &tree) {
  absl::btree_set<std::string> allowed = {std::string(kOurLicence)};
  for (const std::vector<std::string> &row :
       TableRows(tree, "tools/licenses_allowed.txt")) {
    allowed.insert(row[0]);
  }
  ThirdPartyFiles third_party = ReadThirdPartyFiles(tree);
  std::vector<TreeRefusal> refusals;
  for (const SourceFile &file : FilesOf(tree, HasLicenceHeader)) {
    std::optional<Refusal> problem =
        LicenceProblem(file.path, LicenceOf(file.text), allowed, third_party);
    if (!problem.has_value()) continue;
    refusals.push_back({.path = file.path, .refusal = *std::move(problem)});
  }
  return refusals;
}

}  // namespace groundrules
