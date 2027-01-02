// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/source_checks_on.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr std::string_view kBazelrc = ".bazelrc";

bool TurnsTheChecksOn(std::string_view line) {
  // `test` and `run` take the options of `build`.
  static const absl::NoDestructor<RE2> kLine(
      R"(\s*(?:build|common)\s(?:[^#]*\s)?--aspects=(?:[^\s#]*,)?)"
      R"(@bedrock//checks:defs\.bzl%source_checks(?:[,\s].*)?)");
  return RE2::FullMatch(line, *kLine);
}

// The .bazelrc and the files that it imports, each once. What a `try-import`
// names may not be there.
std::vector<std::string> FilesOfFlags(const SourceTree &tree) {
  static const absl::NoDestructor<RE2> kImport(
      R"(\s*import\s+%workspace%/([^\s#]+)(?:\s.*)?)");
  std::vector<std::string> files = {std::string(kBazelrc)};
  for (size_t i = 0; i < files.size(); ++i) {
    for (std::string_view line : TextLines(tree.Text(files[i]).value_or(""))) {
      std::string imported;
      if (RE2::FullMatch(line, *kImport, &imported) &&
          !absl::c_linear_search(files, imported)) {
        files.push_back(std::move(imported));
      }
    }
  }
  return files;
}

}  // namespace

std::vector<TreeRefusal> SourceChecksOn(const SourceTree &tree) {
  for (const std::string &file : FilesOfFlags(tree)) {
    if (absl::c_any_of(TextLines(tree.Text(file).value_or("")),
                       TurnsTheChecksOn)) {
      return {};
    }
  }
  return {{.path = std::string(kBazelrc),
           .refusal = Refusal(
               Phrase::About(kBazelrc, "does not turn the shared checks on"),
               Phrase("add the line `build "
                      "--aspects=@bedrock//checks:defs.bzl%source_checks`"),
               Rule("docs/rules/style/mechanize-rules.md"))}};
}

}  // namespace groundrules
