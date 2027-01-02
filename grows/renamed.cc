// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "grows/renamed.h"

#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_set.h"
#include "absl/strings/ascii.h"

namespace groundrules {
namespace {

// Of `functions`, those whose place in `others` nobody has.
std::vector<ListedFunction> Without(
    const std::vector<ListedFunction> &functions,
    const std::vector<ListedFunction> &others) {
  absl::btree_set<std::pair<std::string_view, std::string_view>> places;
  for (const ListedFunction &other : others) {
    places.emplace(other.list, other.name);
  }
  std::vector<ListedFunction> rest;
  absl::c_copy_if(functions, std::back_inserter(rest),
                  [&](const ListedFunction &function) {
                    return !places.contains({function.list, function.name});
                  });
  return rest;
}

}  // namespace

std::optional<ListedFunction> ReadListedFunction(std::string_view list,
                                                 std::string_view row) {
  constexpr std::string_view kBody = " body=";
  // source: tools/tidy_plugin/body_words.cc, HashOfWords.
  constexpr std::size_t kDigits = 16;
  std::size_t at = row.rfind(kBody);
  if (at == std::string_view::npos || at == 0) return std::nullopt;
  std::string_view body = row.substr(at + kBody.size());
  if (body.size() != kDigits || !absl::c_all_of(body, [](char digit) {
        return absl::ascii_isdigit(static_cast<unsigned char>(digit)) ||
               (digit >= 'a' && digit <= 'f');
      })) {
    return std::nullopt;
  }
  return ListedFunction{.list = std::string(list),
                        .name = std::string(row.substr(0, at)),
                        .body = std::string(body)};
}

std::vector<ListedFunction> OnlyRenamed(
    const std::vector<ListedFunction> &before,
    const std::vector<ListedFunction> &after) {
  std::vector<ListedFunction> gone = Without(before, after);
  std::vector<ListedFunction> come = Without(after, before);
  std::vector<ListedFunction> renamed;
  std::vector<ListedFunction> others;
  // One that only went to another list is that one, also if it was changed, and
  // none of another name.
  for (const ListedFunction &function : come) {
    auto same = absl::c_find_if(gone, [&](const ListedFunction &old) {
      return old.name == function.name;
    });
    if (same == gone.end()) {
      others.push_back(function);
      continue;
    }
    if (same->body == function.body) renamed.push_back(function);
    gone.erase(same);
  }
  for (const ListedFunction &function : others) {
    auto same = absl::c_find_if(gone, [&](const ListedFunction &old) {
      return old.body == function.body;
    });
    if (same == gone.end()) continue;
    renamed.push_back(function);
    gone.erase(same);
  }
  return renamed;
}

}  // namespace groundrules
