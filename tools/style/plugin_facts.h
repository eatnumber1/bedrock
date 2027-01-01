// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a check of the plugin (tools/tidy_plugin) writes of the sources that
// clang read, apart from the findings of the lint. Each line is one of
//
//   read FILE          clang read it
//   KIND NAME          what the next lines are about, such as a function
//     FACT             after two spaces
//   refused ...        what the check could not say
#ifndef BEDROCK_TOOLS_STYLE_PLUGIN_FACTS_H_
#define BEDROCK_TOOLS_STYLE_PLUGIN_FACTS_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"

namespace bedrock {

struct PluginFacts {
  // The facts of each `KIND NAME`, whichever source they are from.
  absl::btree_map<std::string, absl::btree_set<std::string>> records = {};
  absl::btree_set<std::string> read = {};
  // The whole lines, and those that are none of the above.
  std::vector<std::string> refused = {};
};

// Adds `text`, which the plugin wrote of one source.
void AddPluginFacts(std::string_view text, PluginFacts &facts);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_STYLE_PLUGIN_FACTS_H_
