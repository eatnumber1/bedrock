// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/test_similarity/variants.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// What each target is made of, by label.
using Parts =
    absl::flat_hash_map<std::string_view, std::vector<std::string_view>>;

absl::btree_set<std::string> TestSourcesOf(std::string_view test,
                                           const Parts &parts) {
  absl::btree_set<std::string> sources;
  absl::flat_hash_set<std::string_view> seen = {test};
  std::vector<std::string_view> left = {test};
  while (!left.empty()) {
    auto of = parts.find(left.back());
    left.pop_back();
    if (of == parts.end()) continue;
    for (std::string_view part : of->second) {
      if (!seen.insert(part).second) continue;
      if (absl::EndsWith(part, "_test.cc")) sources.emplace(part);
      left.push_back(part);
    }
  }
  return sources;
}

}  // namespace

absl::StatusOr<TestOrigins> ParseOrigins(std::string_view queries) {
  TestOrigins origins;
  Parts parts;
  for (std::string_view line : absl::StrSplit(queries, '\n')) {
    // `  "LABEL" -> "LABEL"`
    if (std::vector<std::string_view> edge = absl::StrSplit(line, "\" -> \"");
        edge.size() == 2) {
      parts[absl::StripPrefix(edge[0], "  \"")].push_back(
          absl::StripSuffix(edge[1], "\""));
      continue;
    }
    // `FILE:LINE:COLUMN: KIND rule LABEL`
    std::vector<std::string_view> place =
        absl::StrSplit(line, absl::MaxSplits(": ", 1));
    if (place.size() != 2) continue;
    std::vector<std::string_view> target =
        absl::StrSplit(place[1], absl::MaxSplits(" rule ", 1));
    if (target.size() != 2) continue;
    origins[target[1]].declared = place[0];
  }
  if (origins.empty()) {
    return InvalidArgumentErrorBuilder()
           << "the queries have no location of a test";
  }
  for (auto &[test, origin] : origins) {
    origin.sources = TestSourcesOf(test, parts);
  }
  if (absl::c_all_of(origins, [](const auto &origin) {
        return origin.second.sources.empty();
      })) {
    return InvalidArgumentErrorBuilder()
           << "the queries have no *_test.cc file of a test";
  }
  return origins;
}

bool AreVariants(const TestOrigins &origins, std::string_view test,
                 std::string_view other) {
  auto one = origins.find(test);
  auto two = origins.find(other);
  if (one == origins.end() || two == origins.end()) return false;
  const absl::btree_set<std::string> &sources = one->second.sources;
  const absl::btree_set<std::string> &others = two->second.sources;
  if (sources.empty() || others.empty()) {
    return one->second.declared == two->second.declared;
  }
  return absl::c_includes(sources, others) || absl::c_includes(others, sources);
}

}  // namespace bedrock
