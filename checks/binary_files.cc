// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/binary_files.h"

#include <string>
#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"

namespace groundrules {

std::vector<TreeRefusal> BinaryFiles(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  for (const std::string &path : tree.binaries()) {
    refusals.push_back(
        {.path = path,
         .refusal = Refusal(
             Phrase::About(path, "is a binary file, which nobody can review"),
             Phrase("have a pinned Bazel external bring it in, or make it in "
                    "the build, or ask russ to approve it and quote the "
                    "answer in a row for it"),
             Rule("docs/rules/style/no-binary-blobs.md"))});
  }
  return refusals;
}

}  // namespace groundrules
