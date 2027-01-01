// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The rule files of a project, read for the questions of rule_logic.h.
#ifndef GROUNDRULES_RULE_LOAD_H_
#define GROUNDRULES_RULE_LOAD_H_

#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/types/span.h"
#include "groundrules/rule_language.h"
#include "groundrules/rule_logic.h"

namespace groundrules {

struct LoadedRules {
  WordList words;
  std::vector<LogicRule> rules{};
  // Each sentence that was not read, with its rule and the reason.
  std::vector<std::string> not_read{};
};

// Reads the word lists `word_lists` and the rule files `files`, each
// docs/rules/<topic>/<name>.md. A file with a `source:` is not read. A sentence
// that cannot be read is listed, not an error.
absl::StatusOr<LoadedRules> LoadRules(absl::Span<const std::string> word_lists,
                                      absl::Span<const std::string> files);

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_LOAD_H_
