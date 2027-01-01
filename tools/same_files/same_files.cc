// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// same_files ORIGINAL... -- COPY...
//
// Fails unless each ORIGINAL has a COPY of its name, in any directory, with the
// same bytes, and there is no other COPY. Prints a line for each that is wrong.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"

namespace {

std::string_view NameOf(std::string_view path) {
  return path.substr(path.rfind('/') + 1);
}

// Whether the files are the same. Prints why they are not.
absl::StatusOr<bool> AreSame(std::span<const std::string> originals,
                             std::span<const std::string> copies) {
  absl::btree_map<std::string_view, std::string_view> uncompared;
  for (std::string_view copy : copies) uncompared[NameOf(copy)] = copy;
  bool same = true;
  for (std::string_view original : originals) {
    auto copy = uncompared.extract(NameOf(original));
    if (copy.empty()) {
      absl::FPrintF(stderr, "%s has no copy; fix: add one\n", original);
      same = false;
      continue;
    }
    ASSIGN_OR_RETURN(std::string wanted, bedrock::ReadFileToString(original));
    ASSIGN_OR_RETURN(std::string found,
                     bedrock::ReadFileToString(copy.mapped()));
    if (wanted == found) continue;
    absl::FPrintF(stderr, "%s is not %s; fix: copy it again\n", copy.mapped(),
                  original);
    same = false;
  }
  for (const auto &[name, copy] : uncompared) {
    absl::FPrintF(stderr, "%s is a copy of nothing; fix: delete it\n", copy);
    same = false;
  }
  return same;
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::vector<std::string> arguments;
  for (std::string_view argument :
       bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1)) {
    arguments.emplace_back(argument);
  }
  std::span<const std::string> files = arguments;
  auto separator =
      static_cast<size_t>(absl::c_find(arguments, "--") - arguments.begin());
  if (separator == 0 || separator == files.size()) {
    absl::FPrintF(stderr, "usage: same_files ORIGINAL... -- COPY...\n");
    return 2;
  }
  absl::StatusOr<bool> same =
      AreSame(files.first(separator), files.subspan(separator + 1));
  if (same.ok()) return *same ? 0 : 1;
  absl::FPrintF(stderr, "same_files: %s\n", same.status().ToString());
  return 1;
}
