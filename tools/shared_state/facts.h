// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The facts that tools/tidy_plugin's bedrock-shared-state writes of each file
// of a program: what they are, and those of all files together. A fact is a
// line, its kind and then its operands, with tabs between.
#ifndef BEDROCK_TOOLS_SHARED_STATE_FACTS_H_
#define BEDROCK_TOOLS_SHARED_STATE_FACTS_H_

#include <cstdint>
#include <string>
#include <string_view>

#include "absl/container/btree_set.h"
#include "absl/status/status.h"

namespace bedrock {

using FactLines = absl::btree_set<std::string>;

// Where a field is in its record, in bits, as some are no whole bytes.
struct Layout {
  std::string record;  // of a variable its mangled name, as in the object file
  int64_t offset = 0;
  int64_t size = 0;
  int64_t record_size = 0;
};

// Adds to `facts` those of `text`, what the plugin wrote to the file `path`. An
// error if it does not have all of them.
absl::Status AddFacts(std::string_view path, std::string_view text,
                      FactLines &facts);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SHARED_STATE_FACTS_H_
