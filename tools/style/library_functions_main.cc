// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Prints the functions that the files of a library define, each once
// (library_functions.md), of what the plugin of clang-tidy
// (tools/tidy_plugin/definitions.cc) wrote of each file that the lint reads:
//
//   library_functions DEFINITIONS... -- FILE...
//
// No testonly: every C++ target depends on it through the lint.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/strip.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "tools/style/plugin_facts.h"

namespace {

absl::StatusOr<std::string> Functions(std::span<const std::string> definitions,
                                      std::span<const std::string> files) {
  bedrock::PluginFacts facts;
  for (const std::string &path : definitions) {
    ASSIGN_OR_RETURN(std::string text, bedrock::ReadFileToString(path));
    bedrock::AddPluginFacts(text, facts);
  }
  std::vector<std::string> refused = std::move(facts.refused);
  for (const std::string &file : files) {
    if (!facts.read.contains(file)) {
      refused.push_back(absl::StrCat(
          file, ": the lint reads no source of the library that includes it"));
    }
  }
  std::string all;
  for (const auto &[name, known] : facts.records) {
    std::string lines =
        absl::StrCat(name, "\n  ", absl::StrJoin(known, "\n  "), "\n");
    if (absl::c_count_if(known, [](std::string_view fact) {
          return fact.starts_with("at ");
        }) != 1) {
      refused.push_back(absl::StrCat("not one definition has the name of ",
                                     absl::StripSuffix(lines, "\n")));
    }
    absl::StrAppend(&all, lines);
  }
  if (refused.empty()) return all;
  return bedrock::FailedPreconditionErrorBuilder()
         << "not all functions can be listed:\n"
         << absl::StrJoin(refused, "\n");
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> args(given.begin(), given.end());
  auto files = absl::c_find(args, "--");
  if (files == args.end()) {
    absl::FPrintF(stderr,
                  "usage: library_functions DEFINITIONS... -- FILE...\n");
    return 1;
  }
  std::span<const std::string> all = args;
  auto count = static_cast<size_t>(files - args.begin());
  absl::StatusOr<std::string> functions =
      Functions(all.first(count), all.subspan(count + 1));
  if (!functions.ok()) {
    absl::FPrintF(stderr, "library_functions: %s\n",
                  functions.status().ToString());
    return 1;
  }
  absl::PrintF("%s", *functions);
  return 0;
}
