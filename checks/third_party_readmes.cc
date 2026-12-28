// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/third_party_readmes.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"

namespace groundrules {

std::vector<TreeRefusal> ThirdPartyReadmes(const SourceTree &tree) {
  // The first file of each directory.
  absl::btree_map<std::string, std::string> directories;
  for (const auto &[path, unused] : tree.files()) {
    std::string_view rest = path;
    if (!absl::ConsumePrefix(&rest, "third_party/")) continue;
    std::size_t slash = rest.find('/');
    if (slash == std::string_view::npos) continue;
    directories.try_emplace(
        absl::StrCat("third_party/", rest.substr(0, slash), "/"), path);
  }
  std::vector<TreeRefusal> refusals;
  for (const auto &[directory, first] : directories) {
    if (tree.IsFile(absl::StrCat(directory, "README.md"))) continue;
    refusals.push_back(
        {.path = first,
         .refusal = Refusal(
             Phrase::About(first, "is in ", directory,
                           ", which has no README.md (a pin's README says what "
                           "it is and how to update it)"),
             Phrase("add one with a Pin section (version, URL, sha256, "
                    "how obtained, date) and an 'Updating the pin' procedure"),
             Rule("docs/rules/style/third-party-by-bazel.md"))});
  }
  return refusals;
}

}  // namespace groundrules
