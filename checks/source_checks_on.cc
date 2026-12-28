// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/source_checks_on.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {

std::vector<TreeRefusal> SourceChecksOn(const SourceTree &tree) {
  constexpr std::string_view kBazelrc = ".bazelrc";
  // `test` and `run` take the options of `build`.
  static const absl::NoDestructor<RE2> kLine(
      R"(\s*(?:build|common)\s(?:[^#]*\s)?--aspects=(?:[^\s#]*,)?)"
      R"(@bedrock//checks:defs\.bzl%source_checks(?:[,\s].*)?)");
  for (std::string_view line : TextLines(tree.Text(kBazelrc).value_or(""))) {
    if (RE2::FullMatch(line, *kLine)) return {};
  }
  return {{.path = std::string(kBazelrc),
           .refusal = Refusal(
               Phrase::About(kBazelrc, "does not turn the shared checks on"),
               Phrase("add the line `build "
                      "--aspects=@bedrock//checks:defs.bzl%source_checks`"),
               Rule("docs/rules/style/mechanize-rules.md"))}};
}

}  // namespace groundrules
