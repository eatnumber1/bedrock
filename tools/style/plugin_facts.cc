// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/style/plugin_facts.h"

#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"

namespace bedrock {

void AddPluginFacts(std::string_view text, PluginFacts &facts) {
  absl::btree_set<std::string> *absl_nullable last = nullptr;
  for (std::string_view line : absl::StrSplit(text, '\n', absl::SkipEmpty())) {
    bool is_fact = line.starts_with(' ');
    if (absl::ConsumePrefix(&line, "read ")) {
      facts.read.emplace(line);
    } else if (is_fact && last != nullptr) {
      last->emplace(absl::StripPrefix(line, "  "));
    } else if (is_fact || line.starts_with("refused")) {
      facts.refused.emplace_back(line);
    } else {
      last = &facts.records[line];
    }
  }
}

}  // namespace bedrock
