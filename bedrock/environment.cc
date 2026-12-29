// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/environment.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "bedrock/environment_entries.h"

namespace bedrock {

absl::flat_hash_map<std::string, std::string> ReadEnvironment() {
  absl::flat_hash_map<std::string, std::string> environment;
  std::vector<std::string> entries = EnvironmentEntries();
  for (std::string_view entry : entries) {
    size_t equals = entry.find('=');
    if (equals == std::string_view::npos) continue;
    environment.emplace(entry.substr(0, equals), entry.substr(equals + 1));
  }
  return environment;
}

}  // namespace bedrock
