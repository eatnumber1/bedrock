// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/promise_list.h"

#include <string>
#include <string_view>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_set.h"
#include "absl/strings/str_cat.h"
#include "re2/re2.h"

namespace bedrock {

absl::btree_set<std::string> FunctionsDefinedIn(std::string_view module) {
  // What comes before the name is how it is linked, what it returns and
  // attributes. A name with other characters is in quotes.
  static const absl::NoDestructor<RE2> kDefinition(
      R"re((?m)^define ([^@\n]*)@("[^"]+"|[\w.$-]+)\()re");
  static const absl::NoDestructor<RE2> kNotAlone(
      R"re(^(private|internal|available_externally|linkonce|weak)(_odr)? )re");
  absl::btree_set<std::string> functions;
  std::string_view before;
  std::string_view name;
  while (RE2::FindAndConsume(&module, *kDefinition, &before, &name)) {
    if (!RE2::PartialMatch(before, *kNotAlone)) functions.emplace(name);
  }
  return functions;
}

std::string PromiseList(const absl::btree_set<std::string> &defined,
                        const absl::btree_set<std::string> &promised) {
  std::string list;
  for (const std::string &function : promised) {
    absl::StrAppend(&list, "proved ", function, "\n");
  }
  for (const std::string &function : defined) {
    if (promised.contains(function)) continue;
    absl::StrAppend(&list, "no promise ", function, "\n");
  }
  return list;
}

}  // namespace bedrock
